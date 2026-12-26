// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Imperivm Liga Steam contributors
// Part of Imperivm Liga Steam. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#include "ui/clancrest.h"

#include <algorithm>
#include <array>
#include <cstdint>

#include "ui/leagueemblem.h"
#include "ui/uikit.h"

namespace ui {

int ClanCrestId(uint64_t leader, int crest)
{
	if (crest >= 0 && crest < 64) return crest;
	// Keep the default stable across renames and different clients.
	return static_cast<int>((leader ^ (leader >> 6) ^ (leader >> 12) ^ (leader >> 18) ^ (leader >> 24)) & 63);
}

void PaintClanCrest(Painter &p, int x, int y, int size, int crest)
{
	const int side = p.S(size);
	if (side <= 0 || crest < 0 || crest >= 64) return;
	// Keep small and full-size variants separate. A resize replaces each bitmap when next shown.
	struct Tile {
		HBITMAP bitmap = nullptr;
		int side = 0;
		~Tile() { if (bitmap) DeleteObject(bitmap); }
	};
	static thread_local std::array<Tile, 128> tiles;
	Tile &tile = tiles[crest + (size > 56 ? 64 : 0)];
	const int pixels = std::clamp(side, 8, 256);
	if (tile.side != pixels) {
		const LeagueImage image = ClanCrestImage(crest, pixels);
		BITMAPINFO bi = {};
		bi.bmiHeader.biSize = sizeof(bi.bmiHeader);
		bi.bmiHeader.biWidth = pixels;
		bi.bmiHeader.biHeight = -pixels;
		bi.bmiHeader.biPlanes = 1;
		bi.bmiHeader.biBitCount = 32;
		void *bits = nullptr;
		HBITMAP next = CreateDIBSection(nullptr, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
		if (!next) return;
		std::copy(image.px.begin(), image.px.end(), static_cast<uint32_t *>(bits));
		if (tile.bitmap) DeleteObject(tile.bitmap);
		tile.bitmap = next;
		tile.side = pixels;
	}
	HDC src = CreateCompatibleDC(p.dc);
	if (!src) return;
	HGDIOBJ old = SelectObject(src, tile.bitmap);
	const BLENDFUNCTION blend = {AC_SRC_OVER, 0, 255, AC_SRC_ALPHA};
	GdiAlphaBlend(p.dc, p.S(x), p.S(y), side, side, src, 0, 0, pixels, pixels, blend);
	SelectObject(src, old);
	DeleteDC(src);
}
}
