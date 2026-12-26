// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Imperivm Liga Steam contributors
// Part of Imperivm Liga Steam. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#pragma once
#include <array>
#include <atomic>
#include <cstdint>
#include <string>
#include <vector>

#include "core/syncdiag.h"

namespace telemetry {
enum Flag : unsigned {
	StartFailed = 1, Disconnected = 2, Timeout = 4, Desync = 8, Isolated = 16, Lag = 32, Hang = 64,
	Exception = 128, Replay = 256, PausedRejoin = 512, Pending = 1024, Unclean = 2048, Cancelled = 4096,
	NetworkLost = 8192, QuitConfirmed = 16384, ReturnDenied = 32768, WindowClosing = 65536, PeerLost = 131072, TurnStop = 262144
};
enum class Mode : unsigned { Lobby, Casual, Ranked, Tournament, War, Saved, Live, Recording, System, Score };
enum class Role : unsigned { Unknown, Host, Guest, Viewer };

enum class Step : unsigned {
	Countdown = 1, Begin, Load, Loaded, Network, Denied, Reload, Cancel, Restored, RestoreFailed, Timeout,
	Delayed, Split, Defeated, Playback, Fault, Stalled, Progress, End, Paused, Rewind, StartFailed, Stop
};
struct Location {
	unsigned module = 0, offset = 0;
};
struct Incident {
	unsigned code = 0, op = 0, area = 0, thread = 0, phase = 0;
	unsigned ms = 0, tick = 0, resumed = 0;
	Location site, frames[5] = {};
	unsigned depth = 0;
};
struct Motion {
	unsigned tick = 0, searches = 0, changes = 0, ties = 0, modes = 0;
};
struct Transport {
	unsigned reason = 0, tick = 0, generation = 0, origin = 0, sender = 0, owner = 0, coordinator = 0, mask = 0, queued = 0, checked = 0;
};
struct Diagnostics {
	Transport stop;
	std::array<SyncSnapshot, 2> compared = {};
	bool hasPair = false;
	unsigned origin = 0, elapsed = 0, tick = 0, generation = 0, clock = 0, mask = 0, turn = 0, speed = 0, delay = 0;
	unsigned faultCount = 0, hangCount = 0;
	Incident first, last, stall;
	struct Event { unsigned kind, ms, tick, detail; };
	Event steps[16] = {};
	unsigned count = 0, skipped = 0;
	Motion paths[8] = {};
	unsigned pathCount = 0;
	unsigned bucket = 0, buckets = 0, lastGood = 0, options = 0, mismatches = 0;
	unsigned expected[8] = {}, actual[8] = {};
	void Mark(Step kind, unsigned detail = 0) noexcept;
};

struct Report {
	Diagnostics diag;
	char attempt[33] = {}, player[97] = {};
	uint64_t started = 0;
	unsigned seat = 0, refusal = 0, target = 0, state = 0, retries = 0, clock = 0;
	Role role = Role::Unknown;
	Mode mode = Mode::Lobby;
	unsigned flags = 0, load = 0, gap = 0, ping = 0, fps = 0, pauses = 0;
	unsigned tick = 0, generation = 0, difference = 0, code = 0, module = 0, offset = 0;
	std::array<SyncSnapshot, 64> trail = {};
	unsigned samples = 0;

	void Freeze(unsigned turn, unsigned reload, const std::vector<SyncSnapshot> &history) noexcept;
	std::string Encode(const std::string &id, const std::string &version, const std::string &build) const;
};
bool ValidKey(const char *text, size_t length) noexcept;

inline std::atomic<bool> enabled{false}, shareName{false};
inline std::atomic<bool> playing{true};
inline std::atomic<void (*)(const char *)> guarded{nullptr};
void Configure(bool consent, bool previousUnclean = false, uint64_t previousStart = 0) noexcept;
void ChangeSharing(bool consent) noexcept;
void Stop() noexcept;
void Clear() noexcept;
bool Connected() noexcept;
unsigned Queued() noexcept;
void Countdown(unsigned sequence, bool host, char *tag) noexcept;
void Cancel(unsigned sequence) noexcept;
void Begin(Mode mode, Role role, uint64_t started = 0, unsigned seat = 0, const char *player = "", const char *fallback = "") noexcept;
void Departure(Flag evidence) noexcept;
enum class Denial : unsigned { None, Slot, Inactive, NotReturnable, Expired, Paused, Quit };
void Rejected(Denial why, int slot, int state, unsigned clock) noexcept;
std::string MatchRef(uint64_t room, uint64_t started, int64_t rankedId);
void RankedMenu(const std::string &ref, Role role, Flag event, Denial why = Denial::None) noexcept;
void End(unsigned flags = 0) noexcept;
void Signal(unsigned flag) noexcept;
void LatePeer(unsigned tick, unsigned generation) noexcept;
void Timing(unsigned load, unsigned gap, unsigned ping, unsigned fps) noexcept;
void Failure(unsigned tick, unsigned generation, const std::vector<SyncSnapshot> &history, bool isolated) noexcept;
std::string BroadcastRef(uint64_t room, unsigned first, unsigned slots, unsigned threads);
std::string RecordingRef(unsigned count, unsigned first, unsigned last, unsigned slots, unsigned threads);
void ReplayError(unsigned tick, unsigned mask, bool live) noexcept;
Location Identify(const char *where) noexcept;
void Crash(unsigned code, const char *where) noexcept;
void Capture(const Incident &incident) noexcept;
void Milestone(Step step, unsigned detail = 0) noexcept;
void Progress() noexcept;
void Snapshot(const SyncSnapshot &s) noexcept;
void Generation(unsigned generation) noexcept;
void Stopped(const Transport &stop, const SyncSnapshot *pair) noexcept;
void Routes(const Motion *path, unsigned n, unsigned tick) noexcept;
void Playback(unsigned tick, unsigned bucket, unsigned buckets, unsigned options, unsigned mask,
	const unsigned *expected, const unsigned *actual) noexcept;
void Score(bool pending) noexcept;
#ifdef IMPERIVM_TELEMETRY_TEST
bool TakeForTest(Report &out);
bool QueueForTest(const std::wstring &directory, const std::string &body);
#endif
}
