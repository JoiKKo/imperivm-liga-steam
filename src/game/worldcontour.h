// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 THIONG
// Part of Imperivm Resurrected. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#pragma once
#include <cstdint>
#include <vector>

#include "game/worldsilhouette.h"

// Six pixels of padding on each side. RG8 stores the neutral and owned line widths so a capture can reuse the same texture.
struct WorldContour {
	int w = 0, h = 0;
	std::vector<uint8_t> pixels;
};

WorldContour MakeWorldContour(const WorldSilhouette *shape, int w, int h);
