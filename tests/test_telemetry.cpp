// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Imperivm Liga Steam contributors
// Part of Imperivm Liga Steam. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#define NOMINMAX
#include "check.h"
#include "core/json.h"
#include "core/crashlog.h"
#include "core/playmetrics.h"
#include "core/telemetry.h"

#include <chrono>
#include <cstring>

static void HandledAccess(unsigned op, uintptr_t target)
{
	ULONG_PTR args[2] = {op, target};
	__try {
		RaiseException(EXCEPTION_ACCESS_VIOLATION, 0, 2, args);
	} __except (EXCEPTION_EXECUTE_HANDLER) {}
}

int main()
{
	using namespace telemetry;
	Report out;
	char tag[33] = {};
	CHECK(!enabled);
	CHECK(BroadcastRef(5555, 280, 1, 2).empty());
	CHECK(RecordingRef(400, 280, 100000, 1, 2).empty());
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
	CHECK_EQ(out.gap, 0u);
	CHECK_EQ(out.fps, 0u);
	CHECK_EQ(out.ping, 25u);
	PacketSilence silence;
	CHECK_EQ(silence.Observe(400000, 345900), 0u);
	CHECK_EQ(silence.Observe(400100, 0), 0u);
	CHECK_EQ(silence.Observe(403100, 3000), 3000u);
	CHECK(silence.silent);
	CHECK_EQ(silence.Observe(404100, 4000), 0u);
	CHECK_EQ(silence.Observe(409200, 0), 9100u);
	CHECK(!silence.silent);
	CHECK_EQ(silence.Observe(414200, 5000), 5000u);
	silence = {};
	CHECK_EQ(silence.Observe(1014200, 12), 0u);
	FrameSample sample;
	CHECK_EQ(sample.Present(0, 1), 0u);
	CHECK_EQ(sample.Present(600000, 0), 0u);
	CHECK_EQ(sample.Present(601000, 2), 0u);
	CHECK_EQ(sample.Present(601900, 0), 0u);
	CHECK_EQ(sample.Present(602000, 2), 0u);
	CHECK_EQ(sample.Present(602999, 3), 0u);
	for (unsigned n = 1; n < 50; ++n) CHECK_EQ(sample.Present(602999 + n * 20, 3), 0u);
	CHECK_EQ(sample.Present(603999, 3), 50u);
	CHECK_EQ(sample.Present(604999, 3), 1u);
	CHECK_EQ(sample.Present(0xfffffff0, 4), 0u);
	CHECK_EQ(sample.Present(984, 4), 1u);
	CHECK_EQ(sample.Present(1984, 4, false), 0u);
	CHECK_EQ(sample.Present(2984, 4), 1u);
	Begin(Mode::Casual, Role::Guest);
	Timing(0, 9100, 8, 50);
	LatePeer(12082, 2);
	End();
	CHECK(TakeForTest(out));
	CHECK(out.flags == Lag && out.tick == 12082 && out.generation == 2);
	CHECK(out.gap == 9100 && out.fps == 50);
	for (auto name : {"WINMM.dll+18", "WinMM.DLL+00000018", "winmm.dll+18"}) {
		Begin(Mode::Casual, Role::Host);
		Crash(0xc0000005, name);
		End();
		CHECK(TakeForTest(out));
		CHECK(out.module == 2 && out.offset == 24);
	}
	Begin(Mode::Casual, Role::Host);
	Crash(0xc0000005, "GbR.EXE+FfAa");
	End();
	CHECK(TakeForTest(out));
	CHECK(out.module == 1 && out.offset == 0xffaa);
	for (const char *name : {"WINMM.DLL+0x1", "winmm.dll+100000000", "gbr.exe+1x", "gbr.exe+", "X.dll+55", "C:/winmm.dll+11", "", static_cast<const char *>(nullptr)}) {
		Begin(Mode::Casual, Role::Host);
		Crash(0xc0000005, name);
		End();
		CHECK(TakeForTest(out));
		CHECK(!out.module && !out.offset);
	}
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
	const auto live = BroadcastRef(5555, 280, 1, 2);
	CHECK(ValidKey(live.c_str(), 32));
	CHECK(live == BroadcastRef(5555, 280, 1, 2));
	CHECK(live != BroadcastRef(5556, 280, 1, 2));
	CHECK(live != BroadcastRef(5555, 280, 2, 1));
	CHECK(BroadcastRef(0, 280, 1, 2).empty());
	const auto recording = RecordingRef(400, 280, 100000, 1, 2);
	CHECK(ValidKey(recording.c_str(), 32));
	CHECK(recording == RecordingRef(400, 280, 100000, 1, 2));
	CHECK(recording != RecordingRef(400, 280, 100000, 1, 3));
	Begin(Mode::Recording, Role::Viewer, 0, 0, "", recording.c_str());
	ReplayError(280, 3, false);
	ReplayError(840, 67, false);
	End();
	CHECK(TakeForTest(out));
	CHECK(out.attempt == recording && out.tick == 280 && out.difference == 3 && out.flags == Replay);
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
	LatePeer(8010, 1);
	Failure(8069, 2, history, false);
	LatePeer(8071, 3);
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
	InstallCrashLog();
	Begin(Mode::Ranked, Role::Guest);
	HandledAccess(0, 0);
	HandledAccess(8, 0x71234456);
	End();
	CHECK(TakeForTest(out));
	CHECK(out.flags == Exception && out.diag.faultCount == 2 && out.diag.first.thread == 1);
	CHECK(out.diag.first.op == 1 && out.diag.first.area == 1);
	CHECK(out.diag.last.op == 3 && out.diag.last.area == 3);
	CHECK(out.Encode(tag, "1.3.4", "123456abcdef").find(std::to_string(0x71234456)) == std::string::npos);
	// First chance exceptions can be handled. Preserve the first site even
	// when another fault and the watchdog fire in the same attempt.
	Begin(Mode::Ranked, Role::Guest, 1798220734560ull, 2, "hidden", match);
	Generation(3);
	SyncSnapshot here{781};
	here.clock = 400;
	here.mask = 3;
	Snapshot(here);
	Incident av;
	av.code = 0xc0000005;
	av.site = Identify("KERNELBASE.dll+FF88");
	av.thread = 1;
	av.op = 2;
	av.area = 1;
	av.frames[0] = Identify("winmm.dll+18");
	av.depth = 1;
	Capture(av);
	Sleep(265);
	Progress();
	Crash(0xc0000005, "winmm.dll+325");
	Crash(0xc0000005, "gbr.exe+987");
	Incident hang;
	hang.site = Identify("USER32.dll+28");
	hang.thread = 1;
	Capture(hang);
	for (int i = 0; i < 32; ++i) Milestone(Step::Reload, 4);
	End();
	CHECK(TakeForTest(out));
	CHECK(out.flags == (Exception | Hang) && out.module == 4 && out.offset == 0xff88);
	CHECK(out.diag.first.resumed >= 250 && !out.diag.last.resumed && out.diag.first.tick == 781);
	CHECK(out.diag.faultCount == 3 && out.diag.last.site.offset == 0x987 && out.diag.last.site.module == 1);
	CHECK(out.diag.hangCount == 1 && out.diag.stall.site.module == 6);
	CHECK(out.diag.generation == 3 && out.diag.count == 16 && out.diag.skipped >= 20);
	CHECK(out.diag.steps[0].kind == static_cast<unsigned>(Step::Begin));
	const auto detail = out.Encode(tag, "1.3.4", "123456abcdef");
	CHECK(detail.find("\"schema\":3") != std::string::npos && detail.find("hidden") == std::string::npos);
	CHECK(detail.find("\"frames\":[[2,24]]") != std::string::npos);
	CHECK(detail.find("KERNELBASE") == std::string::npos);
	CHECK(guarded.load() != nullptr);
	guarded.load()("trade routes");
	Sleep(260);
	Progress();
	CHECK(TakeForTest(out) && out.mode == Mode::System && out.diag.first.phase == 20 && out.code == 0xe06d7363);
	Begin(Mode::Casual, Role::Host);
	End();
	CHECK(TakeForTest(out) && !out.flags && !out.diag.faultCount && !out.diag.hangCount);
	for (auto mode : {Mode::Live, Mode::Recording}) {
		Begin(mode, Role::Viewer);
		const unsigned a[8] = {321, 55}, b[8] = {22, 111};
		Playback(774000, 30, 50, 0, 0, a, a);
		Playback(774401, 31, 50, 33, 3, a, b);
		Playback(774888, 32, 50, 0, 3, b, a);
		Playback(774000, 30, 50, 0, 0, a, a);
		End();
		CHECK(TakeForTest(out) && out.mode == mode && out.flags == Replay);
		CHECK(out.tick == 774401 && out.diag.lastGood == 774000 && out.diag.bucket == 31 && out.diag.mismatches == 2);
		CHECK(out.diag.expected[1] == 55 && out.diag.actual[1] == 111 && out.diag.options == 33);
		CHECK(out.Encode(tag, "1.3.4", "123456abcdef").find("[0,321,22]") != std::string::npos);
	}
	Begin(Mode::Ranked, Role::Host);
	Failure(8069, 0, history, false);
	Motion motion[64] = {};
	for (unsigned i = 0; i < 64; ++i) motion[i] = {8010 + i, 17 + i, 2, 1, 0x400};
	Routes(motion, 64, 8069);
	End();
	CHECK(TakeForTest(out) && out.flags == Desync && out.diag.pathCount == 8);
	CHECK(out.diag.paths[0].tick == 8062 && out.diag.paths[7].tick == 8069);
	CHECK(out.samples == 64 && out.diag.paths[7].modes == 0x400);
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
