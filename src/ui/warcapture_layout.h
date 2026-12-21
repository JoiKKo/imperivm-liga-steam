// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 THIONG
// Part of Imperivm Resurrected. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#pragma once
#include <algorithm>
#include <cmath>

#include "game/waroverview.h"

namespace gamemenuui {

// Preserve the entire terrain. Even a noisy RGB map fits under the 8 MiB PNG limit.
struct WarMapLayout {
	int w, h;
	int x = 0, y = 0, panelW = 0, panelH = 0;
	float scale = 1.0f;

	int X(const WarForum &f, const WarOverview &map) const { return (2 * f.x + 1) * w / (2 * map.w); }
	int Y(const WarForum &f, const WarOverview &map) const { return (2 * f.y + 1) * h / (2 * map.h); }
};

inline WarMapLayout FitWarMap(const WarOverview &map, int statsW, int statsH)
{
	if (map.w <= 0 || map.h <= 0) return {};
	const double ratio = std::min(1920.0 / map.w, 1350.0 / map.h);
	WarMapLayout best{static_cast<int>(std::lround(map.w * ratio)), static_cast<int>(std::lround(map.h * ratio))};
	if (statsH <= 0 || statsW <= 0 || best.w < 120 || best.h < 120) return best;
	const int margin = 18, gap = 48;
	const float fit = std::min({1.24f, (best.w - margin * 2) / static_cast<float>(statsW), (best.h - margin * 2) / static_cast<float>(statsH)});
	// Prefer a clear panel on an edge, then a smaller one. A forum is more important than the panel's preferred position.
	int fewest = static_cast<int>(map.forums.size()) + 1;
	for (int step = 0; step <= 5; ++step) {
		const float scale = fit * (1.0f - step * 0.08f);
		const int w = static_cast<int>(std::lround(statsW * scale)), h = static_cast<int>(std::lround(statsH * scale));
		for (int iy : {0, 8, 4, 2, 6, 1, 7, 3, 5}) {
			for (int ix : {4, 0, 8, 2, 6, 1, 7, 3, 5}) {
				const int x = margin + ix * (best.w - 2 * margin - w) / 8, y = margin + iy * (best.h - 2 * margin - h) / 8;
				int covered = 0;
				for (const WarForum &f : map.forums) {
					const int fx = best.X(f, map), fy = best.Y(f, map);
					if (fx >= x - gap && fx < x + w + gap && fy >= y - gap && fy < y + h + gap) ++covered;
				}
				if (covered >= fewest) continue;
				best = {best.w, best.h, x, y, w, h, scale};
				if (!covered) return best;
				fewest = covered;
			}
		}
	}
	return best;
}
}
