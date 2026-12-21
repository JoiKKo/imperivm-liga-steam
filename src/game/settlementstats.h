// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 THIONG
// Part of Imperivm Resurrected. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#pragma once

#include <climits>
#include <cstdint>

#include "game/gamelayout.h"

// Game thread only. Counts transfers, including recaptures and scripted handovers.
// Returns -1 when the entire game has not been observed on this computer.
int GameSettlementsTaken(int player);

class SettlementStats {
public:
	void Start(const void *game, const void *map)
	{
		*this = {};
		game_ = game;
		map_ = map;
	}

	bool Current(const void *game, const void *map, uint32_t clock) const
	{
		return game && map && game == game_ && map == map_ && clock >= lastClock_;
	}

	void Transfer(int previous, int player, uint32_t clock, bool confirmed)
	{
		if (!game_ || !map_ || !clock || previous == player || player < 0 || player >= layout::kFirstIndependent) return;
		if (clock < lastClock_) {
			*this = {};
			return;
		}
		lastClock_ = clock;
		int &n = taken_[player];
		if (!confirmed || n == INT_MAX) n = -1;
		else if (n >= 0) ++n;
	}

	int Taken(int player) const
	{
		return game_ && map_ && player >= 0 && player < layout::kFirstIndependent ? taken_[player] : -1;
	}

private:
	const void *game_ = nullptr;
	const void *map_ = nullptr;
	uint32_t lastClock_ = 0;
	int taken_[layout::kFirstIndependent] = {};
};
