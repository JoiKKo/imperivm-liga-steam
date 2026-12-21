// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 THIONG
// Part of Imperivm Resurrected. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#define NOMINMAX
#include <windows.h>
#include <shellapi.h>


#include <cstring>
#include <mutex>
#include <vector>
#include <algorithm>

#include "mods/downloads.h"
#include "core/json.h"
#include "core/guard.h"
#include "core/versioncmp.h"
#include "mods/mods.h"
#include "mods/updater.h"
#include "mods/steamupdate.h"
#include "mods/steamvisuals.h"
#include "i18n/tr.h"
#include "core/uiport.h"
#include "core/version.h"
#include "mods/modpaths.h"

namespace {

#ifdef IMPERIVM_STEAM_LEAGUE
constexpr auto kVersionUrl = steamupdate::kManifest;
constexpr char kUpdateSection[] = "SteamLeagueUpdates";
const char *ChannelVersion() { return steamupdate::kVersion; }
#else
constexpr char kUpdateSection[] = "Updates";
const char *ChannelVersion() { return ModVersionText(); }
const char kVersionUrl[] = "https://github.com/THIONG/imperivm-resurrected/releases/latest/download/version.json";

const unsigned char kPubKey[64] = {
	0xc5, 0x91, 0x7e, 0x06, 0x9b, 0xac, 0x32, 0x99, 0xe9, 0x7c, 0xe6, 0x9d, 0x31, 0xcc, 0xa7, 0x06,
	0x62, 0x4b, 0xa9, 0xcf, 0xde, 0x54, 0xaa, 0x24, 0x74, 0x1c, 0xa1, 0xec, 0x1a, 0xb0, 0xbf, 0xa6,
	0xfc, 0x90, 0xbd, 0x47, 0x44, 0xfa, 0x09, 0x31, 0xf0, 0xf1, 0xaa, 0xf6, 0x9b, 0x5f, 0xd9, 0x7a,
	0xc1, 0x55, 0x4d, 0x91, 0xa8, 0xc4, 0x29, 0x7c, 0x20, 0x60, 0x58, 0xa9, 0xac, 0x7f, 0x58, 0x2b};
#endif

const int kMaxBadStarts = 3;

enum State { kNone, kChecking, kAvailable, kDownloading, kReady, kFailed };

std::mutex g_mx;
State g_state = kNone;
std::string g_newVersion, g_notes, g_zipUrl, g_zipSha, g_error;
unsigned long long g_zipBytes = 0;
bool g_visuals = false;
std::string g_zipPath;
bool g_menuSeen = false;
std::string g_rolledBack;
UpdaterInfo::Check g_check = UpdaterInfo::kNotChecked;
unsigned g_manualCheck = 0;

using modpaths::GameDir;
using modpaths::IsFile;
using modpaths::MakeDirs;

std::string IniPath() { return GameDir() + "\\imperivm-mod.ini"; }

std::string IniGet(const char *key, const char *def = "")
{
	char buf[512] = {};
	GetPrivateProfileStringA(kUpdateSection, key, def, buf, sizeof(buf), IniPath().c_str());
	return buf;
}

void IniSet(const char *key, const std::string &value)
{
	WritePrivateProfileStringA(kUpdateSection, key, value.empty() ? nullptr : value.c_str(), IniPath().c_str());
}

bool HexToBytes(const std::string &hex, std::vector<unsigned char> &out)
{
	if (hex.size() % 2) return false;
	out.clear();
	for (size_t i = 0; i < hex.size(); i += 2) {
		auto nib = [](char c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1; };
		const int hi = nib(hex[i]), lo = nib(hex[i + 1]);
		if (hi < 0 || lo < 0) return false;
		out.push_back(static_cast<unsigned char>(hi * 16 + lo));
	}
	return true;
}

bool VerifySignature(const std::string &message, const std::string &signatureHex)
{
#ifdef IMPERIVM_STEAM_LEAGUE
	std::vector<unsigned char> channelKey;
	if (!HexToBytes(steamupdate::kPublicKeyHex, channelKey) || channelKey.size() != 64) return false;
#endif
	std::vector<unsigned char> sig;
	if (!HexToBytes(signatureHex, sig) || sig.size() != 64) return false;
	unsigned char hash[32] = {};
	BCRYPT_ALG_HANDLE sha = nullptr;
	BCRYPT_HASH_HANDLE h = nullptr;
	bool hashed = false;
	if (BCryptOpenAlgorithmProvider(&sha, BCRYPT_SHA256_ALGORITHM, nullptr, 0) == 0) {
		if (BCryptCreateHash(sha, &h, nullptr, 0, nullptr, 0, 0) == 0) {
			hashed = BCryptHashData(h, reinterpret_cast<PUCHAR>(const_cast<char *>(message.data())), static_cast<ULONG>(message.size()), 0) == 0 &&
				BCryptFinishHash(h, hash, sizeof(hash), 0) == 0;
			BCryptDestroyHash(h);
		}
		BCryptCloseAlgorithmProvider(sha, 0);
	}
	if (!hashed) return false;
	bool ok = false;
	BCRYPT_ALG_HANDLE ecdsa = nullptr;
	if (BCryptOpenAlgorithmProvider(&ecdsa, BCRYPT_ECDSA_P256_ALGORITHM, nullptr, 0) == 0) {
		struct {
			BCRYPT_ECCKEY_BLOB header;
			unsigned char xy[64];
		} blob = {};
		blob.header.dwMagic = BCRYPT_ECDSA_PUBLIC_P256_MAGIC;
		blob.header.cbKey = 32;
#ifdef IMPERIVM_STEAM_LEAGUE
		memcpy(blob.xy, channelKey.data(), sizeof(blob.xy));
#else
		memcpy(blob.xy, kPubKey, sizeof(kPubKey));
#endif
		BCRYPT_KEY_HANDLE key = nullptr;
		if (BCryptImportKeyPair(ecdsa, nullptr, BCRYPT_ECCPUBLIC_BLOB, &key, reinterpret_cast<PUCHAR>(&blob), sizeof(blob), 0) == 0) {
			ok = BCryptVerifySignature(key, nullptr, hash, sizeof(hash), sig.data(), static_cast<ULONG>(sig.size()), 0) == 0;
			BCryptDestroyKey(key);
		}
		BCryptCloseAlgorithmProvider(ecdsa, 0);
	}
	return ok;
}

void SetState(State s, const std::string &error = "")
{
	std::lock_guard<std::mutex> lock(g_mx);
	g_state = s;
	g_error = error;
}

void Fail(const std::string &why)
{
	LogW("update", "%s", TrSource(why).c_str());
	SetState(kFailed, why);
}

void DeleteTree(const std::string &dir)
{
	WIN32_FIND_DATAA fd;
	HANDLE f = FindFirstFileA((dir + "\\*").c_str(), &fd);
	if (f != INVALID_HANDLE_VALUE) {
		do {
			const std::string n = fd.cFileName;
			if (n == "." || n == "..") continue;
			const std::string p = dir + "\\" + n;
			if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) DeleteTree(p);
			else {
				SetFileAttributesA(p.c_str(), FILE_ATTRIBUTE_NORMAL);
				DeleteFileA(p.c_str());
			}
		} while (FindNextFileA(f, &fd));
		FindClose(f);
	}
	RemoveDirectoryA(dir.c_str());
}

bool CollectFiles(const std::string &base, const std::string &rel, std::vector<std::string> &out, std::string &bad)
{
	WIN32_FIND_DATAA fd;
	HANDLE f = FindFirstFileA((base + (rel.empty() ? "" : "\\" + rel) + "\\*").c_str(), &fd);
	if (f == INVALID_HANDLE_VALUE) return true;
	do {
		const std::string n = fd.cFileName;
		if (n == "." || n == "..") continue;
		const std::string r = rel.empty() ? n : rel + "\\" + n;
		if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
			if (!CollectFiles(base, r, out, bad)) {
				FindClose(f);
				return false;
			}
			continue;
		}
#ifdef IMPERIVM_STEAM_LEAGUE
		if (r != "winmm.dll" || !out.empty()) {
#else
		if (_stricmp(r.c_str(), "winmm.dll") != 0 && _stricmp(r.c_str(), "steam_api.dll") != 0 && _strnicmp(r.c_str(), "imperivm-resurrected\\", 21) != 0) {
#endif
			bad = r;
			FindClose(f);
			return false;
		}
		out.push_back(r);
	} while (FindNextFileA(f, &fd));
	FindClose(f);
	return true;
}

// The files of the version being replaced (all but winmm.dll, which keeps its own winmm.dll.previous), so a version that does not start
// goes back whole. Not named update-*: DlCleanLeftovers removes those at every start.
std::string BackupDir()
{
	return GameDir() + "\\mods\\_downloads\\previous-version";
}

std::string ManifestPath()
{
	return BackupDir() + "\\files.txt";
}

// Whether two files hold the same bytes: one the update brings that is already installed as it is needs no copy.
bool SameContent(const std::string &a, const std::string &b)
{
	const DWORD share = FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE;
	HANDLE ha = CreateFileA(a.c_str(), GENERIC_READ, share, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
	if (ha == INVALID_HANDLE_VALUE) return false;
	HANDLE hb = CreateFileA(b.c_str(), GENERIC_READ, share, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
	if (hb == INVALID_HANDLE_VALUE) {
		CloseHandle(ha);
		return false;
	}
	LARGE_INTEGER sa = {}, sb = {};
	bool same = GetFileSizeEx(ha, &sa) && GetFileSizeEx(hb, &sb) && sa.QuadPart == sb.QuadPart;
	static char ba[65536], bb[65536];
	while (same) {
		DWORD ga = 0, gb = 0;
		if (!ReadFile(ha, ba, sizeof(ba), &ga, nullptr) || !ReadFile(hb, bb, sizeof(bb), &gb, nullptr) || ga != gb) same = false;
		else if (!ga) break;
		else same = memcmp(ba, bb, ga) == 0;
	}
	CloseHandle(ha);
	CloseHandle(hb);
	return same;
}

bool IsFont(const std::string &f)
{
	const size_t dot = f.find_last_of('.');
	return dot != std::string::npos && (_stricmp(f.c_str() + dot, ".ttf") == 0 || _stricmp(f.c_str() + dot, ".otf") == 0);
}

// The manifest is written last: without it nothing is restored but winmm.dll. "=" a file copied into the backup, "+" one the update adds;
// one the update brings as it is installed is neither.
bool BackupFiles(const std::string &version, const std::string &work, const std::vector<std::string> &files, std::string &failed)
{
	const std::string game = GameDir(), dir = BackupDir();
	DeleteTree(dir);
	MakeDirs(dir);
	std::string manifest = "version=" + version + "\n";
	for (const std::string &f : files) {
		if (_stricmp(f.c_str(), "winmm.dll") == 0) continue;
		const std::string src = game + "\\" + f;
		if (!IsFile(src)) {
			manifest += "+" + f + "\n";
			continue;
		}
		if (SameContent(work + "\\" + f, src)) continue;
		const std::string dst = dir + "\\" + f;
		MakeDirs(dst.substr(0, dst.find_last_of('\\')));
		if (!CopyFileA(src.c_str(), dst.c_str(), FALSE)) {
			failed = f;
			return false;
		}
		manifest += "=" + f + "\n";
	}
	HANDLE h = CreateFileA(ManifestPath().c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
	if (h == INVALID_HANDLE_VALUE) {
		failed = "files.txt";
		return false;
	}
	DWORD written = 0;
	const bool ok = WriteFile(h, manifest.data(), static_cast<DWORD>(manifest.size()), &written, nullptr) && written == manifest.size();
	CloseHandle(h);
	if (!ok) failed = "files.txt";
	return ok;
}

// A file in use (steam_api.dll is loaded) cannot be overwritten or deleted, but it can be renamed.
bool PutBackFile(const std::string &from, const std::string &dest)
{
	SetFileAttributesA(dest.c_str(), FILE_ATTRIBUTE_NORMAL);
	if (CopyFileA(from.c_str(), dest.c_str(), FALSE)) return true;
	const std::string aside = dest + ".failed";
	SetFileAttributesA(aside.c_str(), FILE_ATTRIBUTE_NORMAL);
	DeleteFileA(aside.c_str());
	return MoveFileExA(dest.c_str(), aside.c_str(), MOVEFILE_REPLACE_EXISTING) && CopyFileA(from.c_str(), dest.c_str(), FALSE);
}

bool DropAddedFile(const std::string &dest)
{
	SetFileAttributesA(dest.c_str(), FILE_ATTRIBUTE_NORMAL);
	if (DeleteFileA(dest.c_str()) || GetFileAttributesA(dest.c_str()) == INVALID_FILE_ATTRIBUTES) return true;
	const std::string aside = dest + ".failed";
	DeleteFileA(aside.c_str());
	return MoveFileExA(dest.c_str(), aside.c_str(), MOVEFILE_REPLACE_EXISTING) != 0;
}

// Puts back the files of the backup of `version` (the one being replaced or rolled back from); false when there is none of it.
bool RestoreFiles(const std::string &version)
{
	std::string text;
	HANDLE h = CreateFileA(ManifestPath().c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
	if (h == INVALID_HANDLE_VALUE) return false;
	char buf[4096];
	DWORD got = 0;
	while (ReadFile(h, buf, sizeof(buf), &got, nullptr) && got) text.append(buf, got);
	CloseHandle(h);
	size_t at = 0;
	const std::string game = GameDir(), dir = BackupDir();
	int restored = 0, failed = 0;
	bool first = true;
	while (at < text.size()) {
		size_t end = text.find('\n', at);
		if (end == std::string::npos) end = text.size();
		const std::string line = text.substr(at, end - at);
		at = end + 1;
		if (first) {
			first = false;
			if (line != "version=" + version) {
				LogW("update", "the backup of the previous files is not of %s (%s): not used", version.c_str(), line.c_str());
				return false;
			}
			continue;
		}
		if (line.size() < 2) continue;
		const std::string rel = line.substr(1);
		// The manifest is ours, but a path that leaves the game's folder is never followed.
		if (rel.find("..") != std::string::npos || rel.find(':') != std::string::npos || rel[0] == '\\' || rel[0] == '/') continue;
		const bool ok = line[0] == '=' ? PutBackFile(dir + "\\" + rel, game + "\\" + rel) : line[0] == '+' ? DropAddedFile(game + "\\" + rel) : true;
		if (ok) restored++;
		else {
			failed++;
			LogW("update", "could not put back %s (error %lu)", rel.c_str(), GetLastError());
		}
	}
	LogI("update", "previous files put back: %d%s", restored, failed ? (" (" + std::to_string(failed) + " failed)").c_str() : "");
	return true;
}

void DownloadAndInstall()
{
	std::string version, url, sha;
	unsigned long long bytes;
	{
		std::lock_guard<std::mutex> lock(g_mx);
		version = g_newVersion;
		url = g_zipUrl;
		sha = g_zipSha;
		bytes = g_zipBytes;
	}
	SetState(kDownloading);
	const std::string work = GameDir() + "\\mods\\_downloads\\update-" + version;
	DeleteTree(work);
	MakeDirs(work);
	const std::string zip = work + ".zip";
	{
		std::lock_guard<std::mutex> lock(g_mx);
		g_zipPath = zip;
	}
	DeleteFileA(zip.c_str());
	LogI("update", "downloading %s (%.1f MB)", version.c_str(), bytes / 1048576.0);
	std::string err = DlHttpGet(url, nullptr, zip, bytes);
	if (!err.empty()) return Fail(TrFmt("could not download: %s", {Tr(err)}));
	if (DlFileSha256(zip) != sha) {
		DeleteFileA(zip.c_str());
		return Fail(Tr("the downloaded file is not the published one (different hash)"));
	}
	err = DlExtract(zip, work);
	DeleteFileA(zip.c_str());
	if (!err.empty()) return Fail(Tr(err));
	std::vector<std::string> files;
	std::string bad;
	if (!CollectFiles(work, "", files, bad)) {
		DeleteTree(work);
		return Fail(TrFmt("the update brings a file that does not belong to it (%s)", {bad}));
	}
	if (std::find_if(files.begin(), files.end(), [](const std::string &f) { return _stricmp(f.c_str(), "winmm.dll") == 0; }) == files.end()) {
		DeleteTree(work);
		return Fail(Tr("the update does not include winmm.dll"));
	}
	const std::string game = GameDir();
	const std::string dll = game + "\\winmm.dll", previous = dll + ".previous";
	auto sizeOf = [](const std::string &path) {
		WIN32_FILE_ATTRIBUTE_DATA data = {};
		if (!GetFileAttributesExA(path.c_str(), GetFileExInfoStandard, &data)) return static_cast<unsigned long long>(-1);
		return (static_cast<unsigned long long>(data.nFileSizeHigh) << 32) | data.nFileSizeLow;
	};
	// Staged first, so a disk that cannot take it fails before anything of the installed version is touched.
	const std::string staged = dll + ".new", source = work + "\\winmm.dll";
	SetFileAttributesA(staged.c_str(), FILE_ATTRIBUTE_NORMAL);
	DeleteFileA(staged.c_str());
	if (!CopyFileA(source.c_str(), staged.c_str(), FALSE) || sizeOf(staged) != sizeOf(source)) {
		const DWORD e = GetLastError();
		DeleteFileA(staged.c_str());
		DeleteTree(work);
		return Fail(TrFmt("could not prepare the new winmm.dll (error %s)", {std::to_string(e)}));
	}
	std::string notSaved;
	if (!BackupFiles(version, work, files, notSaved)) {
		const DWORD e = GetLastError();
		DeleteFileA(staged.c_str());
		DeleteTree(BackupDir());
		DeleteTree(work);
		return Fail(TrFmt("could not copy %s (error %s)", {notSaved, std::to_string(e)}));
	}
	auto undo = [&] {
		DeleteFileA(staged.c_str());
		RestoreFiles(version);
		DeleteTree(BackupDir());
		DeleteTree(work);
	};
	int copied = 1;
	for (const std::string &f : files) {
		if (_stricmp(f.c_str(), "winmm.dll") == 0) continue;
		const std::string dest = game + "\\" + f;
		// Already as the update has it: nothing to copy (a font the game has loaded could not be overwritten anyway).
		if (SameContent(work + "\\" + f, dest)) continue;
		MakeDirs(dest.substr(0, dest.find_last_of('\\')));
		const bool loaded = _stricmp(f.c_str(), "steam_api.dll") == 0 && GetFileAttributesA(dest.c_str()) != INVALID_FILE_ATTRIBUTES;
		const std::string aside = dest + ".previous";
		if (loaded) {
			SetFileAttributesA(aside.c_str(), FILE_ATTRIBUTE_NORMAL);
			DeleteFileA(aside.c_str());
			MoveFileExA(dest.c_str(), aside.c_str(), MOVEFILE_REPLACE_EXISTING);
		}
		// A font the game has loaded is held by Windows until the game lets it go: let go of it for the copy, and load the new one.
		const bool font = IsFont(f) && RemoveFontResourceExA(dest.c_str(), FR_PRIVATE, nullptr);
		const bool done = CopyFileA((work + "\\" + f).c_str(), dest.c_str(), FALSE) != 0;
		const DWORD copyError = GetLastError();
		if (font) AddFontResourceExA(dest.c_str(), FR_PRIVATE, nullptr);
		if (!done) {
			const DWORD e = copyError;
			if (loaded) MoveFileExA(aside.c_str(), dest.c_str(), MOVEFILE_REPLACE_EXISTING);
			undo();
			return Fail(TrFmt("could not copy %s (error %s)", {f, std::to_string(e)}));
		}
		copied++;
	}
	SetFileAttributesA(previous.c_str(), FILE_ATTRIBUTE_NORMAL);
	DeleteFileA(previous.c_str());
	if (!MoveFileExA(dll.c_str(), previous.c_str(), MOVEFILE_REPLACE_EXISTING)) {
		const DWORD e = GetLastError();
		undo();
		return Fail(TrFmt("could not move winmm.dll aside (error %s)", {std::to_string(e)}));
	}
	if (!MoveFileExA(staged.c_str(), dll.c_str(), 0)) {
		const DWORD e = GetLastError();
		MoveFileExA(previous.c_str(), dll.c_str(), MOVEFILE_REPLACE_EXISTING);
		undo();
		return Fail(TrFmt("could not install the new winmm.dll (error %s)", {std::to_string(e)}));
	}
	DeleteTree(work);
	IniSet("Testing", version);
	IniSet("Starts", "0");
	IniSet("Previous", ChannelVersion());
	LogI("update", "%s installed (%d files); it will be used when the game restarts", version.c_str(), copied);
	SetState(kReady);
}

bool BeginCheck(State &before, bool manual = false)
{
	std::lock_guard<std::mutex> lock(g_mx);
	if (g_state == kChecking || g_state == kDownloading || g_state == kReady) return false;
	// A failed manual check must not offer the previous download as its result.
	before = manual ? kNone : g_state;
	if (manual) ++g_manualCheck;
	g_state = kChecking;
	g_check = UpdaterInfo::kChecking;
	return true;
}

void EndCheck(State state, UpdaterInfo::Check result, const std::string &currentNotes = {})
{
	std::lock_guard<std::mutex> lock(g_mx);
	if (state == kNone) {
		g_newVersion.clear();
		g_notes = currentNotes;
		g_error.clear();
		g_visuals = false;
	}
	g_state = state;
	g_check = result;
}

#ifdef IMPERIVM_STEAM_LEAGUE
void RestoreVisuals()
{
	const auto result = steamvisuals::Restore(GameDir(), [](const std::string &url, const std::string &file,
		unsigned long long bytes) {
		{
			std::lock_guard<std::mutex> lock(g_mx);
			g_zipPath = file;
			g_zipBytes = bytes;
		}
		const auto error = DlHttpGet(url, nullptr, file, bytes);
		if (!error.empty()) LogW("update", "visual pack download failed: %s", error.c_str());
		return error.empty();
	});
	switch (result) {
	case steamvisuals::Result::DownloadFailed: return Fail(Tr("Could not download the missing artwork. Check your connection and retry."));
	case steamvisuals::Result::InvalidPack: return Fail(Tr("The artwork package could not be verified."));
	case steamvisuals::Result::WriteFailed: return Fail(Tr("Could not save artwork in the game folder. Close other installers and retry."));
	case steamvisuals::Result::Complete:
		LogI("update", "missing visuals restored");
		SetState(kReady);
	}
}

bool StartVisuals(State expected)
{
	if (!steamvisuals::Missing(GameDir())) return false;
	{
		std::lock_guard<std::mutex> lock(g_mx);
		if (g_state != expected) return false;
		g_state = kDownloading;
		g_check = UpdaterInfo::kUpToDate;
		g_visuals = true;
		g_newVersion = ChannelVersion();
		g_zipPath.clear();
		g_zipBytes = 0;
		g_error.clear();
	}
	LogI("update", "restoring missing visuals");
	SafeThread(RestoreVisuals).detach();
	return true;
}
#endif

void CheckNow(State before)
{
	Json j;
	unsigned status = 0;
	const std::string err = DlHttpGetJson(kVersionUrl, j, &status);
	if (!err.empty()) {
#ifdef IMPERIVM_STEAM_LEAGUE
		// Private releases are visible to signed-in collaborators in their browser.
		if (status == 404 || status == 403) {
			EndCheck(kNone, UpdaterInfo::kPrivate);
			return;
		}
#endif
		LogW("update", "could not check (%s)", err.c_str());
		EndCheck(before, UpdaterInfo::kCheckFailed);
		return;
	}
	const std::string version = j.GetString("version");
	const Json *zip = j.Get("zip");
	const std::string url = zip ? zip->GetString("url") : "", sha = zip ? zip->GetString("sha256") : "";
	const double size = zip ? zip->GetNumber("bytes") : 0;
#ifdef IMPERIVM_STEAM_LEAGUE
	const std::string notes = j.GetString("notes");
	if (!steamupdate::Valid(version, sha, size, url, notes)) {
		LogW("update", "invalid Steam League manifest");
		EndCheck(kNone, UpdaterInfo::kCheckFailed);
		return;
	}
	const auto bytes = static_cast<unsigned long long>(size);
	const std::string message = steamupdate::Message(version, sha, bytes, url, notes);
#else
	const auto bytes = static_cast<unsigned long long>(size);
	if (version.empty() || url.compare(0, 8, "https://") != 0 || sha.size() != 64 || !bytes) {
		LogW("update", "incomplete version.json");
		EndCheck(before, UpdaterInfo::kCheckFailed);
		return;
	}
	const std::string message = "imperivm-resurrected\n" + version + "\n" + sha + "\n" + std::to_string(bytes);
#endif
	if (!VerifySignature(message, j.GetString("signature"))) {
		LogE("update", "the published version %s does NOT carry a valid signature: not offered", version.c_str());
		EndCheck(before, UpdaterInfo::kCheckFailed);
		return;
	}
	if (CompareReleaseVersions(version, ChannelVersion()) <= 0) {
#ifdef IMPERIVM_STEAM_LEAGUE
		if (StartVisuals(kChecking)) return;
#endif
		LogI("update", "up to date (%s)", ChannelVersion());
#ifdef IMPERIVM_STEAM_LEAGUE
		EndCheck(kNone, UpdaterInfo::kUpToDate, version == ChannelVersion() ? notes : std::string());
#else
		EndCheck(kNone, UpdaterInfo::kUpToDate);
#endif
		return;
	}
	// Not on its own while the installed build is still on trial: installing would replace the backup of the last one known to start.
	const bool autoInstall = UpdaterModeGet() == 1 && IniGet("Testing").empty();
	{
		std::lock_guard<std::mutex> lock(g_mx);
		g_newVersion = version;
		g_visuals = false;
		g_zipPath.clear();
		g_notes = j.GetString("notes");
		g_zipUrl = url;
		g_zipSha = sha;
		g_zipBytes = bytes;
		// Taken in the same lock, so UpdaterStartInstall cannot start a second install of it on the same folder.
		g_state = autoInstall ? kDownloading : kAvailable;
		g_check = UpdaterInfo::kNewer;
	}
	LogI("update", "there is a new version, %s (you have %s)", version.c_str(), ChannelVersion());
	if (autoInstall) DownloadAndInstall();
}

}

int UpdaterModeGet()
{
	if (UpdaterManualOnly()) return 2;
	const std::string mode = IniGet("Mode", "notify");
	return _stricmp(mode.c_str(), "auto") == 0 ? 1 : _stricmp(mode.c_str(), "off") == 0 ? 2 : 0;
}

void UpdaterModeSet(int mode)
{
	if (UpdaterManualOnly()) return;
	IniSet("Mode", mode == 1 ? "auto" : mode == 2 ? "off" : "notify");
}

void InstallUpdater()
{
	const std::string testing = IniGet("Testing");
	if (!testing.empty() && testing == ChannelVersion()) {
		const int starts = atoi(IniGet("Starts", "0").c_str()) + 1;
		IniSet("Starts", std::to_string(starts));
		const std::string dll = GameDir() + "\\winmm.dll", previous = dll + ".previous", failed = dll + ".failed";
		if (starts >= kMaxBadStarts && IsFile(previous)) {
			DeleteFileA(failed.c_str());
			bool swapped = false;
			if (MoveFileExA(dll.c_str(), failed.c_str(), MOVEFILE_REPLACE_EXISTING)) {
				swapped = MoveFileExA(previous.c_str(), dll.c_str(), MOVEFILE_REPLACE_EXISTING) != 0;
				// Never left without a winmm.dll: the failing one is better than none.
				if (!swapped && !MoveFileExA(failed.c_str(), dll.c_str(), MOVEFILE_REPLACE_EXISTING)) {
					LogE("update", "could not put winmm.dll back (error %lu)", GetLastError());
				}
			}
			if (swapped) {
				if (!RestoreFiles(testing)) LogW("update", "no backup of the previous version's other files: only winmm.dll goes back");
				DeleteTree(BackupDir());
				g_rolledBack = testing;
				IniSet("Testing", "");
				IniSet("Starts", "");
				IniSet("Removed", testing);
				LogW("update", "%s did not reach the menu in %d starts: going back to the previous one (%s) on restart", testing.c_str(),
					starts, IniGet("Previous").c_str());
			}
		}
	}
	if (g_rolledBack.empty()) g_rolledBack = IniGet("Removed");
	if (UpdaterModeGet() == 2) {
#ifdef IMPERIVM_STEAM_LEAGUE
		LogI("update", "manual channel: %s", steamupdate::kReleaseTag);
#else
		LogI("update", "automatic update checks disabled");
#endif
		return;
	}
	SafeThread([] {
		Sleep(8000);
		State before = kNone;
		if (BeginCheck(before)) CheckNow(before);
	}).detach();
}

void UpdaterMenuReached()
{
	if (g_menuSeen) return;
	g_menuSeen = true;
	if (!IniGet("Testing").empty() && IniGet("Testing") == ChannelVersion()) {
		IniSet("Testing", "");
		IniSet("Starts", "");
		LogI("update", "%s started fine", ChannelVersion());
#ifdef IMPERIVM_STEAM_LEAGUE
		// 1.0.0 and 1.0.1 only accept a one-file patch. Finish that requested update here.
		StartVisuals(kNone);
#endif
		SafeThread([] {
			// Renamed under the lock, so an install started meanwhile keeps the backup it is making.
			const std::string done = BackupDir() + "-done-" + std::to_string(GetTickCount());
			{
				std::lock_guard<std::mutex> lock(g_mx);
				if ((g_state == kDownloading && !g_visuals) || !MoveFileExA(BackupDir().c_str(), done.c_str(), 0)) return;
			}
			DeleteTree(done);
		}).detach();
	}
	if (!g_rolledBack.empty()) {
		UiToast(TrFmt("Version %s of Imperivm Liga Steam failed to start: the previous one has been restored. Restart the game.", {g_rolledBack}), true);
		IniSet("Removed", "");
		g_rolledBack.clear();
	}
}

UpdaterInfo UpdaterGetInfo()
{
	UpdaterInfo i;
	std::string zip;
	unsigned long long bytes;
	{
		std::lock_guard<std::mutex> lock(g_mx);
		i.state = g_state == kAvailable ? UpdaterInfo::kAvailable : g_state == kDownloading ? UpdaterInfo::kDownloading
				: g_state == kReady ? UpdaterInfo::kReady : g_state == kFailed ? UpdaterInfo::kFailed : UpdaterInfo::kNone;
		i.current = ChannelVersion();
		i.newVersion = g_newVersion;
		i.notes = g_notes;
		i.error = g_error;
		i.visuals = g_visuals;
		i.check = g_check;
		i.manualCheck = g_manualCheck;
		zip = g_zipPath;
		bytes = g_zipBytes;
	}
	if (i.state == UpdaterInfo::kDownloading && bytes && !zip.empty()) {
		WIN32_FILE_ATTRIBUTE_DATA fa;
		if (GetFileAttributesExA(zip.c_str(), GetFileExInfoStandard, &fa)) {
			const unsigned long long got = (static_cast<unsigned long long>(fa.nFileSizeHigh) << 32) | fa.nFileSizeLow;
			i.percent = static_cast<int>(std::min<unsigned long long>(99, got * 100 / bytes));
		}
	}
	return i;
}

void UpdaterStartInstall()
{
	{
		std::lock_guard<std::mutex> lock(g_mx);
		if (g_state != kAvailable && g_state != kFailed) return;
		g_state = kDownloading;
#ifdef IMPERIVM_STEAM_LEAGUE
		if (g_visuals) {
			SafeThread(RestoreVisuals).detach();
			return;
		}
#endif
	}
	SafeThread(DownloadAndInstall).detach();
}

bool UpdaterCheckNow()
{
	State before = kNone;
	if (!BeginCheck(before, UpdaterManualOnly())) return false;
	LogI("update", "checking for a new version (asked from the options)");
	SafeThread(CheckNow, before).detach();
	return true;
}

void UpdaterOpenPrivateRelease()
{
#ifdef IMPERIVM_STEAM_LEAGUE
	{
		std::lock_guard<std::mutex> lock(g_mx);
		if (g_check != UpdaterInfo::kPrivate) return;
		g_check = UpdaterInfo::kNotChecked;
	}
	if (reinterpret_cast<INT_PTR>(ShellExecuteA(nullptr, "open", steamupdate::kRelease, nullptr, nullptr, SW_SHOWNORMAL)) <= 32)
		LogW("update", "could not open the private Steam League release");
#endif
}

void UpdaterRestartNow()
{
	LogI("update", "restarting the game to use %s", g_newVersion.c_str());
	ModsRestartGame();
}
