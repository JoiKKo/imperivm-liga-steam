// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 THIONG
// Part of Imperivm Resurrected. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#pragma once
#include <algorithm>
#include <cstdint>
#include <vector>

#include "game/worldfog.h"

// The classic bitmap is RGB555. Use the same two masks as the animated
// overview, but do the 1.2.6 interpolation and ordered dithering on the CPU.
class ClassicFog {
public:
	void Prepare(const WorldFogGrid &grid)
	{
		cols = grid.cols;
		WorldFogSoften(grid.explored, cols, grid.rows, true, explored);
		WorldFogSoften(grid.seen, cols, grid.rows, false, seen);
	}

	void Row(uint16_t *dst, const uint16_t *src, int w, int y, uint16_t fog) const
	{
		static constexpr int bayer[4][4] = {{0, 8, 2, 10}, {12, 4, 14, 6}, {3, 11, 1, 9}, {15, 7, 13, 5}};
		for (int x = 0; x < w; x += 8) {
			const size_t i = static_cast<size_t>(y / 8) * cols + x / 8;
			const auto *a = &explored[i], *s = &seen[i];
			const int end = (std::min)(w, x + 8);
			if (!(a[0] | a[1] | a[cols] | a[cols + 1])) {
				std::fill(dst + x, dst + end, fog);
				continue;
			}
			const bool known = (a[0] & a[1] & a[cols] & a[cols + 1]) == 255;
			const bool visible = (s[0] & s[1] & s[cols] & s[cols + 1]) == 255;
			if (known && visible) {
				std::copy(src + x, src + end, dst + x);
				continue;
			}
			const bool dark = !(s[0] | s[1] | s[cols] | s[cols + 1]);
			for (int px = x; px < end; ++px) {
				const int t = known ? 256 : Smooth(a, px - x, y & 7);
				const int v = dark ? 0 : Smooth(s, px - x, y & 7);
				const int light = 256 - (((256 - v) * 115) >> 8);
				const int dither = bayer[y & 3][px & 3] * 4096 + 2048;
				unsigned pixel = 0;
				for (int shift = 0; shift <= 10; shift += 5) {
					const int base = (fog >> shift) & 31, terrain = (src[px] >> shift) & 31;
					pixel |= ((base * (256 - t) * 256 + terrain * light * t + dither) >> 16) << shift;
				}
				dst[px] = static_cast<uint16_t>(pixel);
			}
		}
	}

private:
	int cols = 0;
	std::vector<uint8_t> explored, seen;

	int Smooth(const uint8_t *p, int x, int y) const
	{
		// Recover the 17 exact filter levels (0, 16, ... 256) from R8.
		const auto level = [](int v) { return (v + 8) & ~15; };
		const int top = level(p[0]) * (8 - x) + level(p[1]) * x;
		const int bottom = level(p[cols]) * (8 - x) + level(p[cols + 1]) * x;
		const int a = (top * (8 - y) + bottom * y) >> 6;
		return (a * a * (768 - 2 * a)) >> 16;
	}
};
