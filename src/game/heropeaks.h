// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Imperivm Liga Steam contributors
// Part of Imperivm Liga Steam. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#pragma once
#include <cstdint>

#include "game/gamelayout.h"

// CPlayerStats records the highest level of any unit. Keep the hero's class, which outlives the hero until the map closes.
class HeroPeaks {
public:
	struct Entry {
		const char *type = nullptr;
		int level = 0, experience = 0;
	};

	void Clear() { *this = HeroPeaks(); }

	Entry Best(int player) const
	{
		return player >= 0 && player < layout::kPlayerCount ? peak_[player] : Entry();
	}

	void Observe(const char *game, const char *map, uint32_t clock, bool final)
	{
		if (!game || !map) return;
		if (game != game_ || map != map_ || clock < last_) Clear();
		if (game_ && (clock == last_ || (!final && clock - last_ < 500))) return;
		game_ = game;
		map_ = map;
		last_ = clock;

		// The same CVXMap grid and cell flags as simlists.cpp. The handle table can still contain stale objects from another match.
		const char *cells = Field<const char *>(map, 0x24);
		const int bottom = Field<int>(map, 0xb4 + 3 * sizeof(int));
		if (!cells || bottom < 255 || bottom >= 256 * 128) return;
		const int count = 128 * ((bottom + 1) / 256);
		for (int i = 0; i < count; ++i) {
			const char *cell = cells + i * 0x1c;
			if (!(Field<unsigned>(cell, 0x10) & kHero)) continue;
			int guard = 0;
			for (const char *unit = Field<const char *>(cell, 8); unit && guard++ < 4096; unit = Field<const char *>(unit, 0x34)) {
				if ((Field<unsigned>(unit, 0x2c) & (kHero | kTemplate)) != kHero) continue;
				const char *owner = Field<const char *>(unit, 0x70);
				if (!owner) continue;
				const int player = Field<int>(owner, layout::kPlayerId);
				if (player < 0 || player >= layout::kFirstIndependent || owner != layout::PlayerAt(game, player)) continue;
				const char *type = Field<const char *>(unit, 0x3c);
				// CVXUnit experience and level, as in the hero bar (quickicons.cpp).
				const int level = Field<int>(unit, 0x184), experience = Field<int>(unit, 0x180);
				Entry &best = peak_[player];
				if (type && level > 0 && (level > best.level || (level == best.level && experience > best.experience))) {
					best = {type, level, experience};
				}
			}
		}
	}

private:
	static constexpr unsigned kHero = 0x1000000, kTemplate = 0x8000000;
	const char *game_ = nullptr, *map_ = nullptr;
	uint32_t last_ = 0;
	Entry peak_[layout::kPlayerCount];
};
