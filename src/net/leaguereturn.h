// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Imperivm Liga Steam contributors
// Part of Imperivm Liga Steam. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#pragma once
#include <cstdint>

#include "core/leagueteam.h"

namespace leaguereturn {
enum class Result { Allow, Wait, WrongSeat, Ended, Inactive, Quit, Expired };

struct Seat {
	uint64_t lobby = 0, peer = 0;
	bool human = false, local = false, playing = false, quit = false, gone = false, ended = false;
};

// Only the original human can reclaim this army. The start of the window
// belongs to the split command, never to the latest attempt or a UI poll.
inline Result Check(const Seat &s, uint64_t lobby, uint64_t peer, bool playing, bool connected,
	bool reserved, uint32_t droppedAt, uint32_t clock)
{
	if (!lobby || lobby != s.lobby || !peer || peer != s.peer || !s.human || s.local) return Result::WrongSeat;
	if (s.ended) return Result::Ended;
	if (s.quit) return Result::Quit;
	if (!playing || !s.playing) return Result::Inactive;
	if (s.gone || (reserved && (clock < droppedAt || clock - droppedAt >= kLeagueTeamDropWaitMs))) return Result::Expired;
	if (connected || !reserved) return Result::Wait;
	return Result::Allow;
}

constexpr bool SharedReload(bool coordinated, bool league, bool configured)
{
	return coordinated || league || configured;
}
}
