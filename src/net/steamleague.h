// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 THIONG
// Part of Imperivm Liga Steam. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>

constexpr int64_t kSteamAcceptMs = 30000;
constexpr int64_t kSteamRoomMs = 90000;
constexpr int64_t kSteamReadyMs = 60000;
constexpr int kSteamInitialGlory = 1000;
constexpr int kSteamEloFactor = 32;

inline int SteamGloryAfter(int before, double opponentAdvantage, bool won)
{
	const double expected = 1.0 / (1.0 + std::pow(10.0, std::clamp(opponentAdvantage / 400.0, -10.0, 10.0)));
	const int change = static_cast<int>(std::lround(kSteamEloFactor * ((won ? 1.0 : 0.0) - expected)));
	return std::clamp(before + change, 0, 1000000);
}

inline constexpr bool SteamDuelExcluded(uint64_t steamId)
{
	return steamId == 76561198245648540ULL;
}

// Selected when building the DLL. A missing Steam service must never switch a player to a different league.
inline constexpr bool SteamLeagueEnabled()
{
#ifdef IMPERIVM_STEAM_LEAGUE
	return true;
#else
	return false;
#endif
}
