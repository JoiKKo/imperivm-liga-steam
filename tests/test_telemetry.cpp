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
	// Reproduce a ranked guest losing the game window and the host rejecting eleven retries.
	const char *match = "94c85c346696405ebc9e732ccc4e307e";
	Begin(Mode::Ranked, Role::Host, 1798220734560ull, 1, "private", match);
	for (int i = 0; i < 11; ++i) Rejected(Denial::Inactive, 1, 2, 96000);
	End();
	CHECK(TakeForTest(out));
	CHECK_EQ(out.flags, static_cast<unsigned>(ReturnDenied));
	CHECK_EQ(out.retries, 11u);
	CHECK_EQ(out.target, 2u);
	CHECK_EQ(out.state, 2u);
	CHECK_EQ(out.refusal, 2u);
	CHECK(!*out.player && !std::strcmp(out.attempt, match));
	const auto ref = MatchRef(33, 1798220734560ull, 97);
	CHECK(ValidKey(ref.c_str(), 32));
	CHECK(ref == MatchRef(33, 0, 97));
	CHECK(ref != MatchRef(33, 0, 98) && ref != MatchRef(34, 0, 97));
	CHECK(MatchRef(33, 0, 0).empty() && MatchRef(0, 0, 97).empty());
	CHECK(MatchRef(33, 1798220734560ull, 0) != ref);
	RankedMenu("", Role::Guest, ReturnDenied, Denial::Inactive);
	RankedMenu(ref, Role::Guest, ReturnDenied);
	CHECK(!TakeForTest(out));
	for (int i = 0; i < 11; ++i) {
		RankedMenu(ref, Role::Guest, ReturnDenied, Denial::Inactive);
		CHECK(TakeForTest(out));
		CHECK(out.flags == ReturnDenied && out.retries == 1 && out.refusal == 2 && !out.state && !out.clock);
		CHECK(out.mode == Mode::Ranked && out.role == Role::Guest && ref == out.attempt);
	}
	shareName = true;
	Begin(Mode::Ranked, Role::Guest, 1798220734560ull, 2, "Prueba \"A\" \\ B", match);
	Rejected(Denial::Expired, 0, 1, 310000);
	Departure(WindowClosing);
	End(Disconnected);
	CHECK(TakeForTest(out));
	CHECK_EQ(out.flags, static_cast<unsigned>(WindowClosing | Disconnected));
	CHECK_EQ(out.retries, 0u);
	Json named;
	CHECK(Json::Parse(out.Encode(match, "1.3.3", "123456abcdef"), named));
	CHECK_EQ(named.GetString("player"), std::string("Prueba \"A\" \\ B"));
	CHECK_EQ(named.GetString("attempt"), std::string(match));
	shareName = false;
	CHECK(out.Encode(match, "1.3.3", "123456abcdef").find("Prueba") == std::string::npos);
	for (Flag event : {NetworkLost, QuitConfirmed, PeerLost, Timeout, Exception, Unclean}) {
		Begin(Mode::Ranked, Role::Guest);
		if (event == Timeout) Signal(Timeout);
		else if (event == Exception) Crash(0xc0000005, "winmm.dll+18");
		else if (event == Unclean) Signal(Unclean);
		else Departure(event);
		End();
		CHECK(TakeForTest(out));
		CHECK_EQ(out.flags, static_cast<unsigned>(event));
	}
	Begin(Mode::Live, Role::Viewer);
	Departure(QuitConfirmed);
	Departure(NetworkLost);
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
