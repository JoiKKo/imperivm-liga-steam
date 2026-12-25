// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Imperivm Liga Steam contributors
// Part of Imperivm Liga Steam. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#define NOMINMAX
#include "check.h"
#include "core/json.h"
#include "core/telemetry.h"

#include <chrono>
#include <cstring>

int main()
{
	using namespace telemetry;
	Report out;
	char tag[33] = {};
	CHECK(!enabled);
	Countdown(1, true, tag);
	CHECK(!*tag);
	Begin(Mode::Ranked, Role::Host);
	End(StartFailed);
	CHECK(!TakeForTest(out));
	Configure(true);
	Countdown(1, true, tag);
	CHECK(ValidKey(tag, 32));
	Timing(10110, 0, 0, 0);
	Begin(Mode::Casual, Role::Host);
	Signal(Hang);
	for (int i = 0; i < 3; ++i) Signal(PausedRejoin);
	End(StartFailed | Disconnected);
	CHECK(TakeForTest(out));
	CHECK_EQ(out.pauses, 3u);
	CHECK_EQ(out.load, 10110u);
	CHECK(!(out.flags & Desync));
	Countdown(2, false, tag);
	Timing(0, 9100, 25, 50);
	Signal(Timeout);
	End(StartFailed);
	CHECK(TakeForTest(out));
	CHECK_EQ(std::strcmp(tag, out.attempt), 0);
	CHECK_EQ(out.gap, 9100u);
	CHECK(!(out.flags & Desync));
	Begin(Mode::Live, Role::Viewer);
	ReplayError(71201, 67, true);
	ReplayError(99999, 3, true);
	End();
	CHECK(TakeForTest(out));
	CHECK_EQ(out.tick, 71201u);
	CHECK_EQ(out.difference, 67u);
	CHECK_EQ(out.flags, static_cast<unsigned>(Replay));
	std::vector<SyncSnapshot> history;
	for (int t = 7990; t <= 8071; ++t) {
		SyncSnapshot state{t};
		for (auto &counter : state.counters) counter = 0xffffffffu;
		state.delay = 12345678;
		history.push_back(state);
	}
	Begin(Mode::Ranked, Role::Guest);
	Failure(8069, 2, history, false);
	Failure(8070, 3, history, false);
	Crash(0xc0000005, "winmm.dll+ab3");
	End();
	CHECK(TakeForTest(out));
	CHECK_EQ(out.samples, 64u);
	CHECK_EQ(out.tick, 8069u);
	CHECK_EQ(out.generation, 2u);
	CHECK_EQ(out.module, 2u);
	CHECK_EQ(out.offset, 0xab3u);
	CHECK_EQ(out.trail[63].tick, 8006);
	CHECK_EQ(history[79].tick, 8069);
	const auto body = out.Encode(tag, "1.3.2", "123456abcdef");
	Json parsed;
	CHECK(Json::Parse(body, parsed));
	CHECK(body.size() < 16384);
	CHECK(body.find("12345678") == std::string::npos || std::strstr(tag, "12345678"));
	CHECK(body.find("winmm") == std::string::npos);
	CHECK(out.Encode("private", "1.3.2", "123456abcdef").empty());
	CHECK(out.Encode(tag, "1.3.2", "private").empty());
	if (parsed.Get("trail")) CHECK_EQ(parsed.Get("trail")->arr.size(), 64u);
	else CHECK(false);
	const auto dir = L"queue-" + std::to_wstring(GetCurrentProcessId()) + L"-" + std::to_wstring(GetTickCount64());
	if (CreateDirectoryW(dir.c_str(), nullptr)) {
		CHECK(QueueForTest(dir, body));
		CHECK(RemoveDirectoryW(dir.c_str()));
	} else CHECK(false);
	for (unsigned i = 0; i < 100; ++i) Score(true);
	unsigned count = 0;
	while (TakeForTest(out)) ++count;
	CHECK_EQ(count, 8u);
	Score(false);
	Configure(false);
	CHECK(!TakeForTest(out));
	for (bool on : {false, true}) {
		Configure(on);
		Begin(Mode::Casual, Role::Host);
		auto start = std::chrono::steady_clock::now();
		for (unsigned i = 1; i <= 1000000; ++i) Timing(0, 0, i % 200, 60);
		const auto ns = std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - start).count();
		std::printf("Timing per call (ns), enabled=%d: %.2f\n", on, ns / 1e6);
		End();
	}
	Configure(false);
	return test::Summary("telemetry");
}
