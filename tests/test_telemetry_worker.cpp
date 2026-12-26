// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Imperivm Liga Steam contributors
// Part of Imperivm Liga Steam. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#define NOMINMAX
#include "check.h"
#include "core/telemetry.h"
#include "core/telemetry_prefs.h"
#include "core/telemetry_target.h"
#include "core/winpath.h"

#include <atomic>
#include <cstdio>
#include <string>
#include <vector>

const std::string &BuildSha256()
{
	static const std::string build(64, 'e');
	return build;
}

std::string BuildShortId(const std::string &s) { return s.substr(0, 12); }

namespace telemetry {
std::atomic<unsigned> uploads{0};
std::atomic<bool> retryIdentical{false};
std::string captured;
bool recovering = false;
bool WorkerBusy() noexcept;
bool MockUpload(const std::string &body)
{
	if (!uploads.load()) captured = body;
	else retryIdentical = captured == body;
	return ++uploads > 1 || recovering;
}
}

template<class Predicate>
bool Wait(Predicate predicate, unsigned ms = 5000)
{
	const ULONGLONG until = GetTickCount64() + ms;
	do {
		if (predicate()) return true;
		Sleep(30);
	} while (GetTickCount64() < until);
	return false;
}

namespace {
constexpr char kMatch[] = "94c85c346696405ebc9e732ccc4e307e";

uint64_t Child(const std::string &args)
{
	char exe[MAX_PATH] = {};
	if (!GetModuleFileNameA(nullptr, exe, MAX_PATH)) return 0;
	auto command = "\"" + std::string(exe) + "\" " + args;
	STARTUPINFOA startup = {};
	startup.cb = sizeof(startup);
	PROCESS_INFORMATION process = {};
	if (!CreateProcessA(exe, command.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &startup, &process)) return 0;
	FILETIME start, end, kernel, user;
	DWORD exitCode = 1;
	const bool ok = WaitForSingleObject(process.hProcess, 12000) == WAIT_OBJECT_0 &&
		GetExitCodeProcess(process.hProcess, &exitCode) && exitCode == 0 &&
		GetProcessTimes(process.hProcess, &start, &end, &kernel, &user);
	CloseHandle(process.hThread);
	CloseHandle(process.hProcess);
	return ok ? (static_cast<uint64_t>(start.dwHighDateTime) << 32) | start.dwLowDateTime : 0;
}
}

int main(int argc, char **argv)
{
	using namespace telemetry;
	const auto dir = winpath::Widen(winpath::GameDir(), CP_ACP) + L"\\liga-telemetry-" + winpath::Widen(kConsent, CP_UTF8);
	if (argc == 2 && std::string(argv[1]) == "--interrupted") {
		shareName = true;
		ChangeSharing(true);
		Begin(Mode::Ranked, Role::Guest, 1798220734560ull, 2, "Test Guest", kMatch);
		Snapshot(SyncSnapshot{4567});
		Crash(0xc0000005, "winmm.dll+18");
		if (!Wait([&] { return GetFileAttributesW((dir + L"\\active-v2.bin").c_str()) != INVALID_FILE_ATTRIBUTES; })) return 1;
		Sleep(750);
		Stop();
		return Wait([] { return !WorkerBusy(); }) && uploads == 0 ? 0 : 1;
	}
	if (argc == 3 && std::string(argv[1]) == "--recover") {
		recovering = true;
		shareName = true;
		Configure(true, true, std::stoull(argv[2]));
		playing = false;
		if (!Wait([] { return uploads == 1 && Queued() == 0; })) return 1;
		Stop();
		if (!Wait([] { return !WorkerBusy(); })) return 1;
		return captured.find(kMatch) != std::string::npos && captured.find("Test Guest") != std::string::npos &&
			captured.find("\"flags\":2176,") != std::string::npos &&
			captured.find("\"site\":[3221225477,2,24,") != std::string::npos && captured.find(",4567,0]") != std::string::npos && RemoveDirectoryW(dir.c_str()) ? 0 : 1;
	}
	// The executable has its own directory in the isolated build tree.
	if (GetFileAttributesW(dir.c_str()) != INVALID_FILE_ATTRIBUTES) {
		CHECK(false);
		return test::Summary("unexpected existing queue");
	}
	const auto previous = Child("--interrupted");
	CHECK(previous != 0);
	CHECK(Child("--recover " + std::to_string(previous)) != 0);
	const auto path = winpath::GameDir() + "\\test-sharing.ini";
	if (GetFileAttributesA(path.c_str()) != INVALID_FILE_ATTRIBUTES) {
		CHECK(false);
		return test::Summary("unexpected existing preferences");
	}
	const char *project = "testproject000000001";
	CHECK(ReadSharing(path, "") == Sharing::Off);
	CHECK(ReadSharing(path, project) == Sharing::DefaultOn);
	CHECK(WritePrivateProfileStringA("Display", "Resolution", "1024x768", path.c_str()));
	CHECK(ReadSharing(path, project) == Sharing::DefaultOn);
	Configure(ReadSharing(path, project) == Sharing::On, true);
	Begin(Mode::Ranked, Role::Guest);
	End(StartFailed);
	CHECK(!enabled && !WorkerBusy());
	CHECK_EQ(uploads.load(), 0u);
	CHECK(ReadSharing(path, project) == Sharing::DefaultOn);
	for (const char *old : {"", "off", "?", "other", "local-v1", "testproject000000002"}) {
		CHECK(WritePrivateProfileStringA("Telemetry", "ConsentFor", old, path.c_str()));
		CHECK(ReadSharing(path, project) == Sharing::Off);
	}
	CHECK(ReadSharing(path, "testproject000000002") == Sharing::On);
	CHECK(WriteSharing(path, "", true));
	CHECK(ReadSharing(path, "") == Sharing::On);
	CHECK(ReadSharing(path, project) == Sharing::Off);
	CHECK(WriteSharing(path, project, true));
	CHECK(ReadSharing(path, project) == Sharing::On);
	CHECK(ReadSharing(path, "") == Sharing::Off);
	CHECK(ReadSharing(path, "testproject000000002") == Sharing::Off);
	CHECK(ReadNameScope(path, project).empty());
	CHECK(WriteSharing(path, project, true, NameScope(4321)));
	const auto scope = ReadNameScope(path, project);
	CHECK(NameAllowed(scope, 4321));
	CHECK(!NameAllowed(scope, 1234));
	CHECK(!NameAllowed(scope, 0));
	CHECK(!NameAllowed("", 4321));
	CHECK(ReadSharing(path, project) == Sharing::On);
	CHECK(ReadNameScope(path, "testproject000000002").empty());
	CHECK(WriteSharing(path, project, false));
	CHECK(ReadNameScope(path, project).empty());
	CHECK(WritePrivateProfileStringA("Display", "Resolution", "1280x720", path.c_str()));
	CHECK(ReadSharing(path, project) == Sharing::Off);
	CHECK(DeleteFileA(path.c_str()));
	ChangeSharing(true);
	CHECK(playing);
	shareName = true;
	Begin(Mode::Ranked, Role::Guest, 1798220734560ull, 2, "Demo Guest", kMatch);
	std::vector<SyncSnapshot> history;
	for (int n = 8006; n <= 8069; ++n) {
		SyncSnapshot row{n};
		row.counters[0] = 0xff012345;
		history.push_back(row);
	}
	Snapshot(history.back());
	Incident av;
	av.site = Identify("KERNELBASE.DLL+6abc");
	av.code = 0xc0000005;
	av.thread = 1;
	av.op = 1;
	av.area = 2;
	av.frames[0] = Identify("Winmm.dll+1250");
	av.depth = 1;
	Capture(av);
	Failure(8069, 0, history, false);
	const Motion routes[] = {{8068, 456, 0, 21, 256}, {8069, 459, 0, 22, 256}};
	Routes(routes, 2, 8069);
	SyncSnapshot pair[] = {history.back(), history.back()};
	pair[1].counters[0] = 1234;
	pair[1].counters[2] = 333;
	pair[1].delay = 9;
	Stopped({1, 8069, 0, 1, 2, 1, 1, 3, 5, 8000}, pair);
	End();
	Sleep(800);
	CHECK_EQ(Queued(), 0u);
	CHECK_EQ(uploads.load(), 0u);
	playing = false;
	CHECK(Wait([] { return uploads == 1 && Queued() == 1; }));
	playing = true;
	Sleep(10500);
	CHECK_EQ(uploads.load(), 1u);
	playing = false;
	CHECK(Wait([] { return uploads == 2 && Queued() == 0; }));
	CHECK(retryIdentical);
	CHECK(captured.find("\"tick\":8069") != std::string::npos);
	CHECK(captured.find("Demo Guest") != std::string::npos);
	playing = true;
	Begin(Mode::Casual, Role::Host);
	End(StartFailed);
	Configure(false);
	CHECK(Wait([] { return !WorkerBusy(); }));
	CHECK_EQ(Queued(), 0u);
	CHECK_EQ(uploads.load(), 2u);
	ChangeSharing(false);
	CHECK(Wait([] { return !WorkerBusy(); }));
	CHECK(!enabled);
	CHECK_EQ(uploads.load(), 2u);
	CHECK(RemoveDirectoryW(dir.c_str()));
	if (argc == 2 && std::string(argv[1]) == "--fixture") std::puts(captured.c_str());
	return test::Summary("telemetry_worker");
}
