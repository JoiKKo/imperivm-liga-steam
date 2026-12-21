// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 THIONG
// Part of Imperivm Resurrected. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#pragma once
#include <cstdint>
#include <vector>

struct WarForum {
	int x = 0, y = 0;
	uint32_t rgb = 0;
	int owner = -1;
};

struct WarOverview {
	int w = 0, h = 0;
	std::vector<uint32_t> pixels;
	std::vector<WarForum> forums;
};

// Only at the end of a WAR, on the game thread. Top-down 0xRRGGBB and forum centres in that bitmap.
bool ReadWarOverview(WarOverview &out);
