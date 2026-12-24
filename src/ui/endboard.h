// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Imperivm Liga Steam contributors
// Part of Imperivm Liga Steam. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#pragma once

#include <algorithm>

namespace ui { struct PanelRender; struct Painter; }

namespace gamemenuui {

constexpr int kBoardWidth = 1672, kBoardHeight = 941;

struct EndBoardLayout {
	float scale;
	int x, y;
};

inline EndBoardLayout EndBoardLayoutFor(int width, int height, int players)
{
	const float fit = std::min(width / static_cast<float>(kBoardWidth), height / static_cast<float>(kBoardHeight));
	// Keep the numbers at about 14 px on laptops. Narrower windows still need all eight columns.
	const float scale = std::min(0.94f * fit, std::max(0.65f, 0.74f * fit));
	const auto px = [scale](int units) { return static_cast<int>(scale * units + 0.5f); };
	int x = (width - px(kBoardWidth)) / 2;
	const int freeY = height - px(kBoardHeight);
	const int top = std::min(78, freeY);
	int y = std::max(top, freeY / 2);

	// The art ends before the transparent padding. Prefer clearing the native scores above
	// the command bar without moving the board far off centre on a small display.
	const int right = width - 368 - px(1624);
	const int bottom = height - 65 - 19 * (std::clamp(players, 1, 8) + 1) - px(905);
	if (x > right && y > bottom) {
		if (bottom >= top) y = bottom;
		else if (right >= 0 && x - right <= width / 20) x = right;
	}
	return {scale, x, y};
}

struct View;
bool BeginEndBoard(ui::PanelRender &r, int players = 8);
void PaintEndBoard(ui::Painter &p, const View &v);

}
