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
	NetworkLost = 8192, QuitConfirmed = 16384, ReturnDenied = 32768, WindowClosing = 65536, PeerLost = 131072
};
enum class Mode : unsigned { Lobby, Casual, Ranked, Tournament, War, Saved, Live, Recording, System, Score };
enum class Role : unsigned { Unknown, Host, Guest, Viewer };

struct Report {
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
inline std::atomic<unsigned> exceptions{0};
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
std::string RecordingRef(unsigned count, unsigned first, unsigned last, unsigned slots, unsigned threads);
void ReplayError(unsigned tick, unsigned mask, bool live) noexcept;
void Crash(unsigned code, const char *where) noexcept;
void Score(bool pending) noexcept;
#ifdef IMPERIVM_TELEMETRY_TEST
bool TakeForTest(Report &out);
bool QueueForTest(const std::wstring &directory, const std::string &body);
#endif
}
