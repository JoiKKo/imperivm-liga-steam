// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Imperivm Resurrected contributors
// Part of Imperivm Liga Steam. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#pragma once
#include "game/gamelayout.h"

namespace turns {
// A defeated player can stay to watch, and an end screen can outlive
// every other connection. Neither should change the existing result.
inline bool CanWinByDeparture(const char *game, const char *settings, unsigned local)
{
	if (!game || !settings || local >= layout::kSettingsEntryCount) return false;
	const auto player = layout::PlayerAt(game, local);
	if (player != layout::LocalPlayer(game) || Field<unsigned>(player, layout::kPlayerId) != local ||
		Field<int>(player, layout::kPlayerState) != layout::kStatePlaying || Field<unsigned>(player, layout::kPlayerControl) >= layout::kControlNeutral ||
		Field<void *>(player, layout::kPlayerAi) || Field<int>(layout::SettingsEntry(settings, local), layout::kEntryType) != 0)
		return false;
	for (int seat = 0; seat < layout::kSettingsEntryCount; ++seat) {
		if (Field<int>(layout::PlayerAt(game, seat), layout::kPlayerState) == 3) return false;
	}
	return true;
}
}
