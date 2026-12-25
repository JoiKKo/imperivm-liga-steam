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
	else if (limit && it != views.begin()) {
		// Keep following a long match. Drop old history in batches to amortize the shift.
		const size_t index = static_cast<size_t>(it - views.begin());
		const size_t drop = (std::min)(index, 1 + limit / 16);
		views.erase(views.begin(), views.begin() + drop);
		views.insert(views.begin() + (index - drop), sample);
	}
}

// A jump to a distant army must not show the intervening terrain. Older
// senders have no explicit jump bit, so use a screen-sized displacement.
inline bool CameraJump(int x, int y, int zoom, int nextX, int nextY, int nextZoom)
{
	if (zoom == kWorldCamOverviewZoom || nextZoom == kWorldCamOverviewZoom) return zoom != nextZoom;
	const int64_t scale = (std::min)(zoom ? zoom : 1000, nextZoom ? nextZoom : 1000);
	return std::abs(int64_t(x) - nextX) * scale > 1024000 || std::abs(int64_t(y) - nextY) * scale > 768000;
}

inline bool CameraDue(uint32_t elapsed, int x, int y, int zoom, int nextX, int nextY, int nextZoom)
{
	if (elapsed < 65) return false;
	if (zoom != nextZoom || CameraJump(x, y, zoom, nextX, nextY, nextZoom)) return true;
	return elapsed >= 3000 || (elapsed >= 250 && (x != nextX || y != nextY));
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
	if (next == views.end() || next->clock - a.clock > 2000 || a.zoom == kWorldCamOverviewZoom ||
		CameraJump(a.x, a.y, zoom, next->x, next->y, static_cast<int>(next->zoom))) return true;
	const double f = static_cast<double>(clock - a.clock) / (next->clock - a.clock);
	x = static_cast<int>(a.x + (static_cast<double>(next->x) - a.x) * f);
	y = static_cast<int>(a.y + (static_cast<double>(next->y) - a.y) * f);
	if (a.zoom && next->zoom) zoom = static_cast<int>(std::lround(a.zoom * std::pow(static_cast<double>(next->zoom) / a.zoom, f)));
	return true;
}
}
