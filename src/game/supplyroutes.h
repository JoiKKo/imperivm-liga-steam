// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 THIONG
// Part of Imperivm Resurrected. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#pragma once
#include <cmath>
#include <cstdint>
#include <vector>

#include "game/worldcam.h"

// Projected endpoints and colour (0xRRGGBB). Mules go from A to B. Connected caves have two arrowheads and stationary dots.
struct SupplyRoute {
	int ax = 0, ay = 0, bx = 0, by = 0;
	uint32_t rgb = 0;
	bool twoWay = false;
};

// The routes the local player may see. Game thread; a fault in the game's memory is the caller's to catch.
void ReadSupplyRoutes(std::vector<SupplyRoute> &routes);

struct CaveMouth {
	int x = 0, y = 0;
	unsigned traversed = 0;
	bool selected = false;
	float halfW = 16, halfH = 12;
};

struct CaveView {
	unsigned mask = 0;
	float x = 0, y = 0, zx = 0, zy = 0;

	bool Active(const CaveMouth &m) const
	{
		return m.selected || (zx > 0 && zy > 0 && std::fabs((x - m.x) * zx) <= m.halfW && std::fabs((y - m.y) * zy) <= m.halfH);
	}

	void Add(std::vector<SupplyRoute> &routes, const CaveMouth &a, const CaveMouth &b) const
	{
		if (!(mask & (a.traversed | b.traversed)) || (!Active(a) && !Active(b))) return;
		for (const SupplyRoute &r : routes) {
			if (r.twoWay && r.ax == b.x && r.ay == b.y && r.bx == a.x && r.by == a.y) return;
		}
		routes.push_back({a.x, a.y, b.x, b.y, 0xe8dcc0, true});
	}
};

// The game's big-map icons no longer exist while the continuous zoom is drawing the overview.
void AppendCaveRoutes(std::vector<SupplyRoute> &routes, const WorldCamSample &cam, bool overMap, int mouseX, int mouseY);

// A map object's position in the world. False when the object is not one of the game's own classes.
bool MapObjectPosition(char *object, int &x, int &y);
// A world point in the projected space: y squashed to 0xb5/256, minus the land's height there.
void MapProject(void *map, int wx, int wy, int &x, int &y);
