// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 THIONG
// Part of Imperivm Liga Steam. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#pragma once
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <vector>

#include "game/worldcam.h"

namespace spectatorpov {
struct CamSample {
	uint32_t clock = 0;
	int32_t x = 0, y = 0;
	uint32_t player = 0;
	uint32_t zoom = 0;
};

inline void StoreCamera(std::vector<CamSample> &views, CamSample sample, size_t limit)
{
	// Older players sent their own map scale. Only the overview can be below the 0.5x ground limit.
	if (sample.zoom && sample.zoom < 500) sample.zoom = kWorldCamOverviewZoom;
	// More than one camera can arrive for the same instant while the game is paused.
	auto it = std::lower_bound(views.begin(), views.end(), sample.clock, [](const CamSample &s, uint32_t t) { return s.clock < t; });
	if (it != views.end() && it->clock == sample.clock) *it = sample;
	else if (views.size() < limit) views.insert(it, sample);
}

inline bool CameraAt(const std::vector<CamSample> &views, uint32_t clock, int &x, int &y, int &zoom)
{
	const auto next = std::upper_bound(views.begin(), views.end(), clock, [](uint32_t t, const CamSample &s) { return t < s.clock; });
	if (next == views.begin()) return false;
	const CamSample &a = *(next - 1);
	x = a.x;
	y = a.y;
	zoom = static_cast<int>(a.zoom);
	// Opening or closing the map is an instant cut. Even the centre must stay put until the new sample is due.
	if (next == views.end() || next->clock - a.clock > 2000 || a.zoom == kWorldCamOverviewZoom || next->zoom == kWorldCamOverviewZoom) return true;
	const double f = static_cast<double>(clock - a.clock) / (next->clock - a.clock);
	x = static_cast<int>(a.x + (static_cast<double>(next->x) - a.x) * f);
	y = static_cast<int>(a.y + (static_cast<double>(next->y) - a.y) * f);
	if (a.zoom && next->zoom) zoom = static_cast<int>(std::lround(a.zoom * std::pow(static_cast<double>(next->zoom) / a.zoom, f)));
	return true;
}
}
