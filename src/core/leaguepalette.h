// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Imperivm Liga Steam contributors
// Part of Imperivm Resurrected. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#pragma once

#include <cstdint>

namespace leaguepalette {

// Keep 0 (classic), 1 (colour blindness) and 2 (custom) compatible with existing settings.
inline constexpr int kChoice = 3;
inline constexpr uint32_t kSelf = 0x1868ff;
inline constexpr unsigned kShades = 7;
inline constexpr uint32_t kAllies[kShades] = {0x20ff38, 0x00d8a0, 0xb0ff38, 0x08b018, 0x88ff98, 0x48ffdc, 0x80c820};
inline constexpr uint32_t kEnemies[kShades] = {0xff1820, 0xb848ff, 0xff6058, 0xf0189c, 0xd998ff, 0xb00028, 0xff9c8c};

inline bool UpgradeDefault(bool migrated, bool enabled, int choice, const uint32_t (&colors)[3], const uint32_t (&classic)[3])
{
	return !migrated && !enabled && choice == 0 && colors[0] == classic[0] && colors[1] == classic[1] && colors[2] == classic[2];
}

// One pass through the seats in player order. Neutral players and empty seats never consume a shade.
struct Shades {
	unsigned allies = 0, enemies = 0;

	uint32_t Next(bool allied)
	{
		return allied ? kAllies[allies++ % kShades] : kEnemies[enemies++ % kShades];
	}
};

}
