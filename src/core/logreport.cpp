// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 THIONG
// Part of Imperivm Liga Steam. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#include "core/logreport.h"

#include <windows.h>

#include <algorithm>
#include <cstdio>
#include <string>
#include <vector>

#include "core/log.h"
#include "core/logredact.h"
#include "core/reportdiag.h"
#include "core/winpath.h"
#include "core/zipfile.h"
#include "miniz.h"

namespace {

const size_t kLogCap = 24u << 20;
const size_t kSideFileCap = 2u << 20;
const size_t kTraceCap = 64u << 20;
const size_t kDesyncCap = 16u << 20;
const size_t kCompilerOutputCap = 128u << 10;
const size_t kSettingsCap = 256u << 10;
const unsigned long long kDay = 86400ull * 10000000ull;
const unsigned long long kCrashMaxAge = 7 * kDay;
const unsigned long long kDesyncMaxAge = 7 * kDay;
const size_t kRejoinFiles = 4;
const char kReportPrefix[] = "imperivm-report-";
const char kPrivacyNote[] =
	"\r\nPrivacy\r\n"
	"This report was made on this PC and was not sent anywhere. Steam IDs, IP addresses, the Windows user name and the\r\n"
	"player names the game knows were replaced with labels such as <steamid1>, <ip1> and <you>. Names of players from\r\n"
	"earlier sessions can still appear: read the files before sharing them.\r\n";

struct Entry {
	std::string name;
	unsigned long long time = 0;
	bool directory = false;
	bool link = false;
};

unsigned long long FileTimeValue(const FILETIME &t)
{
	return (static_cast<unsigned long long>(t.dwHighDateTime) << 32) | t.dwLowDateTime;
}

unsigned long long NowFileTime()
{
	FILETIME t;
	GetSystemTimeAsFileTime(&t);
	return FileTimeValue(t);
}

std::vector<Entry> ListFolder(const std::string &dir)
{
	std::vector<Entry> out;
	WIN32_FIND_DATAA fd;
	HANDLE h = FindFirstFileA((dir + "\\*").c_str(), &fd);
	if (h == INVALID_HANDLE_VALUE) return out;
	do {
		Entry e;
		e.name = fd.cFileName;
		if (e.name == "." || e.name == "..") continue;
		e.time = FileTimeValue(fd.ftLastWriteTime);
		e.link = (fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0;
		e.directory = (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0 && !e.link;
		out.push_back(e);
	} while (FindNextFileA(h, &fd));
	FindClose(h);
	return out;
}

bool PlainDirectory(const std::string &path)
{
	const DWORD a = GetFileAttributesA(path.c_str());
	return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY) && !(a & FILE_ATTRIBUTE_REPARSE_POINT);
}

void EnsureFolder(const std::string &dir)
{
	for (size_t i = dir.find('\\', 3); i != std::string::npos; i = dir.find('\\', i + 1)) CreateDirectoryA(dir.substr(0, i).c_str(), nullptr);
	CreateDirectoryA(dir.c_str(), nullptr);
}

bool WriteAll(const std::string &path, const std::string &data)
{
	const size_t slash = path.find_last_of('\\');
	if (slash != std::string::npos) EnsureFolder(path.substr(0, slash));
	HANDLE f = CreateFileA(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
	if (f == INVALID_HANDLE_VALUE) return false;
	size_t done = 0;
	bool ok = true;
	while (ok && done < data.size()) {
		DWORD wrote = 0;
		const DWORD chunk = static_cast<DWORD>(std::min<size_t>(data.size() - done, 1u << 20));
		ok = WriteFile(f, data.data() + done, chunk, &wrote, nullptr) && wrote > 0;
		done += wrote;
	}
	if (!CloseHandle(f)) ok = false;
	if (!ok) DeleteFileA(path.c_str());
	return ok;
}

bool ReadCapped(const std::string &path, size_t cap, bool keepTail, std::string &out, unsigned long long &modified)
{
	out.clear();
	HANDLE f = CreateFileA(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
	if (f == INVALID_HANDLE_VALUE) return false;
	BY_HANDLE_FILE_INFORMATION info = {};
	if (!GetFileInformationByHandle(f, &info) || (info.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT))) {
		CloseHandle(f);
		return false;
	}
	modified = FileTimeValue(info.ftLastWriteTime);
	const unsigned long long total = (static_cast<unsigned long long>(info.nFileSizeHigh) << 32) | info.nFileSizeLow;
	unsigned long long left = 0;
	if (keepTail && total > cap) {
		LARGE_INTEGER at;
		at.QuadPart = static_cast<LONGLONG>(total - cap);
		if (!SetFilePointerEx(f, at, nullptr, FILE_BEGIN)) {
			CloseHandle(f);
			return false;
		}
		left = total - cap;
	}
	char buffer[65536];
	DWORD got = 0;
	const size_t expected = total > cap ? cap : static_cast<size_t>(total);
	while (out.size() < expected && ReadFile(f, buffer, static_cast<DWORD>(std::min<size_t>(sizeof(buffer), expected - out.size())), &got, nullptr) && got) out.append(buffer, got);
	CloseHandle(f);
	if (out.size() != expected) return false;
	if (left) out = "[the first " + std::to_string(left) + " bytes of this file were left out]\r\n" + out;
	else if (!keepTail && total > cap) out += "\r\n[the rest of this file was left out: " + std::to_string(total - cap) + " bytes]\r\n";
	return true;
}

std::string BaseName(const std::string &path)
{
	const size_t slash = path.find_last_of("\\/");
	return slash == std::string::npos ? path : path.substr(slash + 1);
}

std::string Stamp()
{
	SYSTEMTIME s;
	GetLocalTime(&s);
	char buffer[32];
	sprintf_s(buffer, "%04d%02d%02d-%02d%02d%02d", s.wYear, s.wMonth, s.wDay, s.wHour, s.wMinute, s.wSecond);
	return buffer;
}

std::string LocalTime(unsigned long long fileTime)
{
	FILETIME utc, local;
	utc.dwLowDateTime = static_cast<DWORD>(fileTime);
	utc.dwHighDateTime = static_cast<DWORD>(fileTime >> 32);
	SYSTEMTIME s;
	if (!FileTimeToLocalFileTime(&utc, &local) || !FileTimeToSystemTime(&local, &s)) return std::string();
	char buffer[32];
	sprintf_s(buffer, "%04d-%02d-%02d %02d:%02d:%02d", s.wYear, s.wMonth, s.wDay, s.wHour, s.wMinute, s.wSecond);
	return buffer;
}

struct Found {
	std::string path;
	unsigned long long time = 0;
};

Found NewestUnderLogs(const std::string &logsDir, const char *file, unsigned long long maxAge)
{
	Found best;
	const unsigned long long now = NowFileTime();
	for (const Entry &e : ListFolder(logsDir)) {
		if (!e.directory || e.name == "imperivm") continue;
		const std::string path = logsDir + "\\" + e.name + "\\" + file;
		WIN32_FILE_ATTRIBUTE_DATA a;
		if (!GetFileAttributesExA(path.c_str(), GetFileExInfoStandard, &a)) continue;
		if (a.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) continue;
		const unsigned long long t = FileTimeValue(a.ftLastWriteTime);
		if (t + maxAge < now || t <= best.time) continue;
		best.path = path;
		best.time = t;
	}
	return best;
}

std::string ReserveFolder(const std::string &reports)
{
	const std::string base = reports + "\\" + kReportPrefix + Stamp();
	for (unsigned i = 0; i < 1000; ++i) {
		char suffix[8] = {};
		if (i) sprintf_s(suffix, "-%03u", i);
		const std::string path = base + suffix;
		if (!CreateDirectoryA(path.c_str(), nullptr)) {
			if (GetLastError() == ERROR_ALREADY_EXISTS) continue;
			break;
		}
		if (GetFileAttributesA((path + ".zip").c_str()) == INVALID_FILE_ATTRIBUTES && GetLastError() == ERROR_FILE_NOT_FOUND) return path;
		RemoveDirectoryA(path.c_str());
	}
	return {};
}

void ClearStaging(const std::string &folder, const ReportResult &result)
{
	for (const ReportFile &f : result.files) {
		const size_t slash = f.name.find_last_of('\\');
		const std::string dir = slash == std::string::npos ? folder : folder + "\\" + f.name.substr(0, slash);
		if (!PlainDirectory(dir)) continue;
		DeleteFileA((folder + "\\" + f.name).c_str());
		if (slash != std::string::npos) RemoveDirectoryA(dir.c_str());
	}
	DeleteFileA((folder + "\\report-info.txt").c_str());
	RemoveDirectoryA(folder.c_str());
}

bool ZipFolder(const std::string &folder, const std::string &zip, const ReportResult &result)
{
	std::vector<std::string> names = {"report-info.txt"};
	for (const ReportFile &f : result.files) names.push_back(f.name);
	// Publish only a complete archive. A collision or a failed CRC check leaves the readable folder intact.
	const std::string temp = folder + "\\report.tmp";
	if (!ZipCreate(temp, folder, names)) return false;
	mz_zip_archive reader = {};
	const std::string utf8 = winpath::Utf8(winpath::Widen(temp, CP_ACP));
	bool ok = mz_zip_reader_init_file(&reader, utf8.c_str(), 0) != MZ_FALSE;
	if (ok) {
		ok = mz_zip_reader_get_num_files(&reader) == names.size() && mz_zip_validate_archive(&reader, 0);
		mz_zip_reader_end(&reader);
	}
	if (ok && MoveFileExA(temp.c_str(), zip.c_str(), MOVEFILE_WRITE_THROUGH)) return true;
	DeleteFileA(temp.c_str());
	return false;
}

bool ReportZip(const Entry &e)
{
	const size_t start = sizeof(kReportPrefix) - 1;
	if (e.link || e.directory || e.name.compare(0, start, kReportPrefix) != 0) return false;
	const size_t n = e.name.size() - start;
	if ((n != 19 && n != 23) || e.name.compare(e.name.size() - 4, 4, ".zip") != 0) return false;
	for (size_t i = 0; i < n - 4; ++i) {
		const char c = e.name[start + i];
		const bool separator = i == 8 || i == 15;
		if (separator ? c != '-' : c < '0' || c > '9') return false;
	}
	return true;
}

void PruneReports(const std::string &reports, const std::string &current)
{
	std::vector<Entry> mine;
	for (const Entry &e : ListFolder(reports)) {
		if (e.name != current && ReportZip(e)) mine.push_back(e);
	}
	// Compare stems so the unsuffixed first report sorts before the -001 one.
	std::sort(mine.begin(), mine.end(), [](const Entry &a, const Entry &b) {
		return a.name.compare(0, a.name.size() - 4, b.name, 0, b.name.size() - 4) > 0;
	});
	for (size_t i = kReportsKept - 1; i < mine.size(); i++) DeleteFileA((reports + "\\" + mine[i].name).c_str());
}

class Staging {
public:
	Staging(const std::string &folder, LogRedactor &redactor, ReportResult &result) : folder_(folder), redactor_(redactor), result_(result) {}

	bool AddText(const std::string &name, const std::string &text, const std::string &note = std::string(), unsigned long long modified = 0)
	{
		if (!result_.error.empty()) return false;
		const size_t before = redactor_.Replacements();
		const std::string clean = redactor_.Apply(text);
		diagnosis_.Add(name, clean, modified);
		return Store(name, clean, note, modified, redactor_.Replacements() - before);
	}

	void AddDiagnosis()
	{
		// Redacting the generated JSON a second time could replace keys matching a player's name.
		const auto index = diagnosis_.Index();
		Store("00-summary.txt", ReportDiagnosis::Summary(index), "incident summary", 0, 0);
		Store("diagnosis.json", index.Dump(2), "structured incident index", 0, 0);
	}

	bool Store(const std::string &name, const std::string &clean, const std::string &note, unsigned long long modified, size_t replaced)
	{
		if (!result_.error.empty()) return false;
		if (!WriteAll(folder_ + "\\" + name, clean)) {
			const size_t slash = name.find_last_of('\\');
			if (slash != std::string::npos) RemoveDirectoryA((folder_ + "\\" + name.substr(0, slash)).c_str());
			result_.error = "could not write " + name;
			return false;
		}
		ReportFile file;
		file.name = name;
		file.bytes = clean.size();
		file.replaced = replaced;
		file.note = note;
		file.modified = modified;
		result_.files.push_back(file);
		return true;
	}

	bool AddFile(const std::string &name, const std::string &source, size_t cap, bool keepTail, const std::string &note = std::string())
	{
		std::string text;
		unsigned long long modified = 0;
		if (!ReadCapped(source, cap, keepTail, text, modified)) return false;
		return AddText(name, text, note, modified);
	}

private:
	ReportDiagnosis diagnosis_;
	std::string folder_;
	LogRedactor &redactor_;
	ReportResult &result_;
};

std::string FileList(const ReportResult &result)
{
	std::string text;
	for (const ReportFile &f : result.files) {
		text += "  " + f.name + "  " + std::to_string(f.bytes) + " bytes, " + std::to_string(f.replaced) + " replaced";
		if (!f.note.empty()) text += ", " + f.note;
		if (f.modified) text += ", modified " + LocalTime(f.modified) + " (local)";
		text += "\r\n";
	}
	return text;
}

}

std::string ReportFolder(const LogPaths &paths)
{
	return paths.modDir + "\\reports";
}

ReportResult ReportCreate(const LogPaths &paths, const ReportInput &input)
{
	ReportResult result;
	const std::string reports = ReportFolder(paths);
	EnsureFolder(reports);
	const bool ready = PlainDirectory(paths.logsDir) && PlainDirectory(paths.modDir) && PlainDirectory(reports);
	const std::string staging = ready ? ReserveFolder(reports) : std::string();
	if (staging.empty()) {
		result.error = "could not create the report folder";
		return result;
	}

	LogRedactor redactor;
	if (!input.ownName.empty()) redactor.AddName(input.ownName, "you");
	for (const std::string &name : input.otherNames) redactor.AddName(name);
	char user[256] = {};
	DWORD userSize = sizeof(user);
	if (GetUserNameA(user, &userSize)) redactor.AddUserName(user);
	int profile = 0;
	for (const Entry &e : ListFolder(paths.gameDir + "\\Profiles")) {
		if (e.directory) redactor.AddName(e.name, "profile" + std::to_string(++profile));
	}

	Staging out(staging, redactor, result);
	std::vector<std::string> logs;
	for (const std::string &log : {input.currentLog, paths.crashed, paths.Numbered(1), paths.Numbered(2), paths.previousCrash}) {
		if (!log.empty() && std::find(logs.begin(), logs.end(), log) == logs.end()) logs.push_back(log);
	}
	for (const std::string &log : logs) {
		const char *role = log == input.currentLog ? "current session" : log == paths.crashed ? "last unclean session" :
			log == paths.previousCrash ? "prior unclean session" : "previous session";
		out.AddFile("logs\\" + BaseName(log), log, kLogCap, true, role);
	}

	std::string settings;
	unsigned long long modified = 0;
	if (ReadCapped(paths.gameDir + "\\imperivm-mod.ini", kSettingsCap, false, settings, modified) && settings.find('\0') == std::string::npos) {
		out.AddText("settings\\imperivm-mod.ini", RedactIniSecrets(settings), "current settings", modified);
	}

	std::vector<Entry> traces;
	const std::string rejoin = paths.modDir + "\\rejoin";
	if (PlainDirectory(rejoin)) {
		out.AddFile("rejoin\\turns.txt", rejoin + "\\turns.txt", kSideFileCap, false, "last cancellation");
		out.AddFile("rejoin\\desync.txt", rejoin + "\\desync.txt", kTraceCap, true, "last sync comparison");
		for (const Entry &e : ListFolder(rejoin)) {
			if (e.directory || e.link) continue;
			if (e.name == "threads.txt" || e.name == "ai-history.txt" || e.name == "host.txt" ||
				e.name == "return-before.txt" || e.name == "return.txt" || e.name == "moves.txt") traces.push_back(e);
		}
	}
	std::sort(traces.begin(), traces.end(), [](const Entry &a, const Entry &b) { return a.time != b.time ? a.time > b.time : a.name > b.name; });
	if (traces.size() > kRejoinFiles) traces.resize(kRejoinFiles);
	for (const Entry &e : traces) out.AddFile("rejoin\\" + e.name, rejoin + "\\" + e.name, kTraceCap, true, "rejoin trace");

	const Found crash = NewestUnderLogs(paths.logsDir, "vx.log", kCrashMaxAge);
	if (!crash.path.empty()) out.AddFile("game\\vx.log", crash.path, kSideFileCap, false, "the game's own crash report");
	const Found desync = NewestUnderLogs(paths.logsDir, "desync.txt", kDesyncMaxAge);
	if (!desync.path.empty()) out.AddFile("game\\desync.txt", desync.path, kDesyncCap, false, "the game's desync dump");
	out.AddFile("game\\comp_out.txt", paths.logsDir + "\\comp_out.txt", kCompilerOutputCap, true);

	out.AddDiagnosis();
	std::string info = "Imperivm Liga Steam - problem report\r\n";
	info += "Created: " + LocalTime(NowFileTime()) + " (local time)\r\n";
	info += input.info;
	if (info.back() != '\n') info += "\r\n";
	info = redactor.Apply(info) + kPrivacyNote + "\r\nFiles\r\nCrash reports, cancellations and traces may come from different matches. Check the source dates.\r\n" + FileList(result);
	if (!result.error.empty() || !WriteAll(staging + "\\report-info.txt", info)) {
		if (result.error.empty()) result.error = "could not write report-info.txt";
		ClearStaging(staging, result);
		return result;
	}

	const std::string zip = staging + ".zip";
	if (ZipFolder(staging, zip, result)) {
		ClearStaging(staging, result);
		result.zipped = true;
		result.path = zip;
		PruneReports(reports, BaseName(zip));
	}
	else {
		result.path = staging;
	}
	result.ok = true;
	LogI("report", "created %s with %u files%s", BaseName(result.path).c_str(), static_cast<unsigned>(result.files.size()), result.zipped ? "" : " (could not compress, left as a folder)");
	return result;
}
