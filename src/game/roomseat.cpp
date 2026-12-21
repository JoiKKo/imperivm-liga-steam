// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 THIONG
// Part of Imperivm Resurrected. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#include "game/roomseat.h"

#define NOMINMAX
#include <windows.h>

#include <cstdint>

#include "addr/state.h"
#include "addr/world.h"
#include "hooks/gamestate.h"
#include "game/gamelayout.h"

// TVXGameMultiSettings keeps each slot's address at +0xdc8.
int SeatNumberAt(int player)
{
	if (player < 0 || player >= layout::kSettingsEntryCount) return 0;
	__try {
		const char *gs = *reinterpret_cast<const char *const *>(addr::kGameSettings);
		return gs ? RoomNumberOfAddress(Field<uint32_t>(gs, 0xdc8 + player * 4)) : 0;
	}
	__except (EXCEPTION_EXECUTE_HANDLER) {
		return 0;
	}
}

MatchSeatNumbers GameMatchSeatNumbers()
{
	__try {
		if (!GameIsMultiplayer() || reinterpret_cast<int(__cdecl *)()>(addr::kIsDemoPlayback)()) return {};
		const char *game = *reinterpret_cast<const char *const *>(addr::kGame);
		const char *gs = *reinterpret_cast<const char *const *>(addr::kGameSettings);
		if (!game || !gs) return {};
		const char *local = layout::LocalPlayer(game);
		MatchSeatNumbers seats;
		for (int i = 0; i < layout::kSettingsEntryCount; ++i) {
			if (Field<int>(layout::SettingsEntry(gs, i), layout::kEntryType) != 0) continue;
			const char *player = layout::PlayerAt(game, i);
			if (Field<void *>(player, layout::kPlayerAi)) continue;
			if (player == local) seats.local = i;
			seats.number[i] = SeatNumberAt(i);
		}
		return seats;
	}
	__except (EXCEPTION_EXECUTE_HANDLER) {
		return {};
	}
}
