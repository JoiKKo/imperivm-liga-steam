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
bool WorkerBusy() noexcept;
bool MockUpload(const std::string &body)
{
	if (!uploads.load()) captured = body;
	else retryIdentical = captured == body;
	return ++uploads > 1;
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

int main(int argc, char **argv)
{
	using namespace telemetry;
	const auto dir = winpath::Widen(winpath::GameDir(), CP_ACP) + L"\\liga-telemetry-" + winpath::Widen(kConsent, CP_UTF8);
	// The executable has its own directory in the isolated build tree.
	if (GetFileAttributesW(dir.c_str()) != INVALID_FILE_ATTRIBUTES) {
		CHECK(false);
		return test::Summary("unexpected existing queue");
	}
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
	CHECK(WriteSharing(path, project, false));
	CHECK(WritePrivateProfileStringA("Display", "Resolution", "1280x720", path.c_str()));
	CHECK(ReadSharing(path, project) == Sharing::Off);
	CHECK(DeleteFileA(path.c_str()));
	ChangeSharing(true);
	CHECK(playing);
	Begin(Mode::Ranked, Role::Guest);
	std::vector<SyncSnapshot> history;
	for (int n = 8006; n <= 8069; ++n) {
		SyncSnapshot row{n};
		row.counters[0] = 0xff012345;
		history.push_back(row);
	}
	Failure(8069, 0, history, false);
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
