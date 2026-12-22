// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 THIONG
// Part of Imperivm Liga Steam. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#pragma once
#include <array>
#include <cstdint>
#include <string>

// Always from the ranked player's side. Opponent civilizations follow lastOpponents in the same row.
struct LeagueLastMatch {
	bool known = false, won = false;
	uint32_t durationMs = 0;
	uint64_t partnerId = 0;
	std::string myCiv, partnerCiv, map, endedBy;
	std::array<std::string, 2> opponentCivs{};
};

struct LeagueMatchEntry {
	int64_t matchId = 0;
	std::array<uint64_t, 2> opponents{};
	LeagueLastMatch game;
};
