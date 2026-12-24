// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Imperivm Liga Steam contributors
// Part of Imperivm Liga Steam. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#pragma once

#include "game/gamelayout.h"

namespace rejoinscores {

// CVXScoreVisible checks this entry flag both when updating the scores and when
// drawing the player's live name and RGB555 swatch. A reloaded room can omit it.
constexpr size_t kListed = 0x0c;
static_assert(layout::kSettingsEntries + kListed == 0xb0);

// The scoreboard passes the player's actual string. Equal nicknames can
// belong to different seats, so match the address and never the spelling.
inline bool DepartedName(const char *game, const char *name, unsigned absent)
{
	if (!game || !name || !absent) return false;
	for (int i = 0; i < layout::kSettingsEntryCount; ++i) {
		if ((absent & (1u << i)) && layout::PlayerName(layout::PlayerAt(game, i)) == name) return true;
	}
	return false;
}

inline int Count(const char *settings)
{
	int n = 0;
	for (int i = 0; i < layout::kSettingsEntryCount; ++i)
		if (Field<int>(layout::SettingsEntry(settings, i), kListed)) ++n;
	return n;
}

inline unsigned Reveal(char *settings, const char *game)
{
	unsigned added = 0;
	for (int i = 0; i < layout::kSettingsEntryCount; ++i) {
		int &listed = At<int>(layout::SettingsEntry(settings, i), kListed);
		if (listed) continue;
		const char *player = layout::PlayerAt(game, i);
		if (Field<unsigned>(player, layout::kPlayerControl) >= layout::kControlNeutral) continue;
		// Match the occupied slots written by SaveLibPlayerStates, including defeated players.
		const int state = Field<int>(player, layout::kPlayerState);
		if (state < 1 || state > 3) continue;
		listed = 1;
		added |= 1u << i;
	}
	return added;
}

inline void Restore(char *settings, unsigned added)
{
	for (int i = 0; i < layout::kSettingsEntryCount; ++i)
		if (added & (1u << i)) At<int>(layout::SettingsEntry(settings, i), kListed) = 0;
}

}
