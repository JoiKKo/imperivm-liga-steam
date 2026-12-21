// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 THIONG
// Part of Imperivm Resurrected. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#pragma once
#include <memory>
#include <vector>

struct WorldSilhouette {
	int w = 0, h = 0;
	std::vector<float> alpha;
};

// Game thread. Original alpha (0 to 1) of a settlement's big map bitmap at zoom 8, 16 or 32, or null if unavailable.
std::shared_ptr<const WorldSilhouette> WorldSilhouetteOf(const char *cls, int zoom);
// Game thread. Class pointers can be reused by the next match.
void WorldSilhouettesForget();
