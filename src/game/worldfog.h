// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 THIONG
// Part of Imperivm Liga Steam. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <memory>
#include <vector>

#include "game/worldcam.h"

struct WorldFogLayout {
	int cols = 0, rows = 0;
	float x0 = 0, y0 = 0, cellX = 1, cellY = 1;
	bool overview = false;

	bool operator==(const WorldFogLayout &b) const
	{
		return cols == b.cols && rows == b.rows && x0 == b.x0 && y0 == b.y0 && cellX == b.cellX && cellY == b.cellY && overview == b.overview;
	}
};

// The map samples pixel 0 and every eighth pixel, including a final sample clamped to the last pixel.
// At ground level keep the lattice fixed to the terrain while panning and leave room for the next camera move.
inline WorldFogLayout WorldFogArea(const WorldCamSample &cam, bool overview, float z, const WorldFogLayout &previous)
{
	WorldFogLayout area;
	area.overview = overview;
	// Don't allocate and repopulate two new textures for every animation frame of a Ctrl + wheel step.
	const float scale = z >= 1.5f ? 1.5f : z >= 1 ? 1.0f : z >= 0.75f ? 0.75f : (std::min)(z, 0.5f);
	const auto axis = [&](float lo, float hi, float centre, float pixels, float oldStart, int oldSize, float oldStep,
		float projection, float &start, int &size, float &step) {
		if (overview) {
			step = 8 * (hi - lo) / pixels;
			size = static_cast<int>(std::ceil(pixels / 8)) + 1;
			start = lo - step * 0.5f;
			return;
		}
		step = (std::max)(16.0f, 8.0f / scale) * projection;
		const float half = pixels / (2 * scale);
		const int count = static_cast<int>(std::ceil((hi - lo) / step)) + 1;
		size = (std::min)(count, static_cast<int>(std::ceil(3 * half / step)) + 1);
		if (!previous.overview && oldStep == step && oldSize == size && oldStart <= (std::max)(lo, centre - half - 2 * step)
			&& oldStart + oldSize * step >= (std::min)(hi, centre + half + 2 * step)) {
			start = oldStart;
			return;
		}
		const int first = std::clamp(static_cast<int>((centre - lo) / step) - size / 2, 0, count - size);
		start = lo + (first - 0.5f) * step;
	};
	axis(cam.bounds[0], cam.bounds[2], cam.cx, cam.mw, previous.x0, previous.cols, previous.cellX, 1, area.x0, area.cols, area.cellX);
	axis(cam.bounds[1], cam.bounds[3], cam.cy, cam.mh, previous.y0, previous.rows, previous.cellY, 181.0f / 256, area.y0, area.rows, area.cellY);
	return area;
}

struct WorldFogGrid : WorldFogLayout {
	uint64_t id = 0;
	std::vector<uint8_t> explored, seen;
};

struct WorldFogRows {
	int first, end;
};

// Compare with the last grid on the card: the presenter can skip several grids. One band keeps each mask to one upload.
inline WorldFogRows WorldFogChangedRows(const WorldFogGrid &grid, const WorldFogGrid *previous, bool explored)
{
	if (!previous || !(grid == *previous)) return {0, grid.rows};
	const auto &mask = explored ? grid.explored : grid.seen;
	const auto &old = explored ? previous->explored : previous->seen;
	if (mask.size() != old.size()) return {0, grid.rows};
	const auto unchanged = [&](int y) {
		const size_t i = static_cast<size_t>(y) * grid.cols;
		return std::memcmp(mask.data() + i, old.data() + i, grid.cols) == 0;
	};
	int first = 0, end = grid.rows;
	while (first < end && unchanged(first)) ++first;
	if (first == end) return {0, 0};
	while (end > first + 1 && unchanged(end - 1)) --end;
	// Each row of the overview affects its two neighbours through the vertical filter.
	if (grid.overview) {
		if (first > 0) --first;
		if (end < grid.rows) ++end;
	}
	return {first, end};
}

// Use a single separable 1-2-1 pass. Threshold the explored mask here, before bilinear sampling on the GPU.
inline void WorldFogSoften(const std::vector<uint8_t> &raw, int cols, int rows, bool explored, std::vector<uint8_t> &out,
	std::vector<uint8_t> &across, WorldFogRows band)
{
	across.resize(raw.size());
	out.resize(raw.size());
	const int start = (std::max)(0, band.first - 1), end = (std::min)(rows, band.end + 1);
	for (int y = start; y < end; ++y) {
		const size_t row = static_cast<size_t>(y) * cols;
		for (int x = 0; x < cols; ++x) {
			const int a = raw[row + (std::max)(0, x - 1)] != 0, b = raw[row + x] != 0, c = raw[row + (std::min)(cols - 1, x + 1)] != 0;
			across[row + x] = static_cast<uint8_t>(a + 2 * b + c);
		}
	}
	for (int y = band.first; y < band.end; ++y) {
		const size_t row = static_cast<size_t>(y) * cols;
		const size_t up = static_cast<size_t>((std::max)(0, y - 1)) * cols, down = static_cast<size_t>((std::min)(rows - 1, y + 1)) * cols;
		for (int x = 0; x < cols; ++x) {
			int sum = across[up + x] + 2 * across[row + x] + across[down + x];
			if (explored) sum = (std::max)(0, 2 * sum - 16);
			out[row + x] = static_cast<uint8_t>((sum * 255 + 8) / 16);
		}
	}
}

inline void WorldFogSoften(const std::vector<uint8_t> &raw, int cols, int rows, bool explored, std::vector<uint8_t> &out)
{
	std::vector<uint8_t> across;
	WorldFogSoften(raw, cols, rows, explored, out, across, {0, rows});
}

struct WorldFogView {
	const WorldCamSample &cam;
	bool overview;
	float z;
};

struct WorldSight {
	int x, y, radius;
};

// Game thread. A change of viewer invalidates both the grid and the scenes that refer to it.
void WorldFogStep(const WorldFogView &view, const std::vector<WorldSight> &eyes);
bool WorldFogClassic(void *zoom, int w, int h, void (*toWorld)(void *, int, int, int *), WorldFogGrid &grid);
unsigned WorldFogViewerMask(const char *game, unsigned viewer);
bool WorldFogCanSee(int x, int y, const std::vector<WorldSight> &eyes);
bool WorldFogClassicCanSee(int x, int y, const std::vector<WorldSight> &eyes);
bool WorldFogShaded();
uint64_t WorldFogEpoch();
std::shared_ptr<const WorldFogGrid> WorldFogExplored();
void WorldFogForget();

// Exploration alone only reveals neutral wildlife. A cached sprite is never evidence of sight.
inline bool WorldUnitVisible(bool fog, bool shared, bool inSight, bool wildlife, bool explored, bool groundHidden = false)
{
	// CVXFog can hide a nearby visual even when the animal's tile is already explored.
	if (groundHidden) return fog && !shared && wildlife && explored;
	return !fog || shared || inSight || (wildlife && explored);
}

// CVXFog fades each viewer's last 32 world units in squared distance, then keeps the brightest shade.
inline int WorldSightShade(int radius, int64_t distanceSquared)
{
	const int64_t outer = static_cast<int64_t>(radius) * radius;
	if (radius <= 0 || distanceSquared > outer) return 0x2000;
	const int64_t inner = static_cast<int64_t>(radius - 32) * (radius - 32);
	if (distanceSquared <= inner) return 0x3e00;
	return 0x2000 + static_cast<int>((outer - distanceSquared) * 0x1e00 / (outer - inner));
}

// The game truncates the horizontal interpolation on both rows before interpolating vertically.
inline int WorldInterpolateShade(int a, int b, int c, int d, int fx, int fy)
{
	const int top = (a * (16 - fx) + b * fx) >> 4;
	const int bottom = (c * (16 - fx) + d * fx) >> 4;
	return (top * (16 - fy) + bottom * fy) >> 4;
}

// CVXFog::IsObjectHiddenByFog tests the shade at the interpolated position, including the fade at the sight radius.
inline bool WorldSightBright(int shade) { return shade >= 0x3000; }

// Shared sight can light an unexplored tile for as long as an ally sees it.
template<class Sight>
bool WorldFogDiscovered(bool known, bool vision, bool allies, const Sight &sight)
{
	return known || (vision && allies && sight());
}

struct WorldNativeFog {
	const uint16_t *shades = nullptr;
	int left = 0, top = 0, cols = 0, rows = 0;

	// The native window can still contain the neutral replay or the previous player.
	WorldNativeFog ForViewer(bool following) const { return following ? WorldNativeFog{} : *this; }

	// Read just the four ground samples needed by a dot or sprite. Never expand the entire map to a 16-unit grid.
	template <class IsKnown>
	int Shade(int x, int y, const std::vector<WorldSight> &eyes, const IsKnown &known) const
	{
		const int x0 = x & ~15, y0 = y & ~15;
		const auto sample = [&](int wx, int wy) {
			const int col = (wx - left) / 16, row = (wy - top) / 16;
			if (shades && col >= 0 && col < cols && row >= 0 && row < rows)
				return static_cast<int>(shades[static_cast<size_t>(row) * cols + col]);
			if (!known(wx, wy)) return 0;
			int shade = 0x2000;
			for (const WorldSight &eye : eyes) {
				const int64_t dx = static_cast<int64_t>(wx) - eye.x, dy = static_cast<int64_t>(wy) - eye.y;
				shade = (std::max)(shade, WorldSightShade(eye.radius, dx * dx + dy * dy));
				if (shade == 0x3e00) break;
			}
			return shade;
		};
		return WorldInterpolateShade(sample(x0, y0), sample(x0 + 16, y0), sample(x0, y0 + 16), sample(x0 + 16, y0 + 16),
			x - x0, y - y0);
	}
};

// The 16-unit ground lattice interpolates the 32-unit exploration grid. At a
// half step a neighbouring explored corner can contribute to the fade.
template <class IsKnown>
bool WorldFogHasExploration(int x, int y, const IsKnown &known)
{
	const int dx = x & 16, dy = y & 16;
	return known(x, y) || (dx && known(x + dx, y)) || (dy && known(x, y + dy)) || (dx && dy && known(x + dx, y + dy));
}

// CVXFog allocates one more sample on each axis than it copies when scrolling.
// The zoomed-out view can show that stale rim between two areas of known terrain.
struct WorldFogWindow {
	int left = 0, top = 0, right = 0, bottom = 0, stride = 0;
	struct Sample {
		size_t index;
		uint16_t shade;
	};
	std::vector<Sample> saved;

	void Reset(int x, int y, int cols, int rows)
	{
		left = x;
		top = y;
		stride = rows > 0 ? cols : 0;
		right = left + (std::max)(0, cols - 1);
		bottom = top + (std::max)(0, rows - 1);
		saved.clear();
	}

	bool Inside(int x, int y) const
	{
		return x >= left && x < right && y >= top && y < bottom;
	}

	// A single lit row and column can cross inside the view. Neither belongs to
	// a lit 2x2 square, even at their intersection. Ignore the stale outer rim.
	bool HasArea(int x, int y, const uint16_t *p) const
	{
		const bool west = x > left && p[-1], east = x + 1 < right && p[1];
		const auto adjacent = [&](int dy) {
			return p[dy] && ((west && p[dy - 1]) || (east && p[dy + 1]));
		};
		return (y > top && adjacent(-stride)) || (y + 1 < bottom && adjacent(stride));
	}

	template <class IsKnown>
	bool Copy(int x, int y, const uint16_t *native, std::vector<uint16_t> &shades, size_t index, const IsKnown &known)
	{
		if (!native || stride <= 0 || x < left || x > right || y < top || y > bottom) return false;
		const uint16_t *p = native + static_cast<size_t>(y - top) * stride + (x - left);
		if (x == right || y == bottom) {
			saved.push_back({index, *p});
			return false;
		}
		// Consult exploration only for thin, dim traces. Keep real paths and live sight intact.
		if (*p && !WorldSightBright(*p) && !HasArea(x, y, p) && !known()) {
			saved.push_back({index, *p});
			shades[index] = 0;
		}
		else shades[index] = *p;
		return true;
	}

	// Only the terrain is corrected. Unit visibility still uses the game's samples.
	void Restore(std::vector<uint16_t> &shades) const
	{
		for (const Sample &sample : saved) shades[sample.index] = sample.shade;
	}
};

inline uint8_t WorldShadeLight(int shade)
{
	if (shade < 0x200) return 0;
	if (shade >= 0x3c00) return 255;
	// Average the game's 8x8 dither without carrying its screen pattern through the zoom. The offsets
	// run from -512 to +512 in steps of 32, twice each except for the two endpoints.
	const int level = (shade - 512) >> 10;
	const int low = level * 68 / 31, high = (std::min)(14, level + 1) * 68 / 31;
	const int above = 1 + 2 * (((shade - 512) & 1023) >> 5);
	int sum = 64 * low + above * (high - low);
	// A dithered shade above 0x3a00 bypasses the RGB555 table, giving 32/32 instead of 30/32.
	if (shade > 0x3800) sum += 2 * (1 + 2 * ((shade - 0x3801) >> 5));
	return static_cast<uint8_t>((sum * 255 + 1024) >> 11);
}

// CVXZoomMap maps both end pixels to the inclusive endpoints of the projected map.
inline int WorldOverviewPixel(int lo, int hiExclusive, int pixel, int pixels)
{
	if (pixels <= 1 || hiExclusive <= lo) return lo;
	const int64_t span = static_cast<int64_t>(hiExclusive) - lo - 1;
	return static_cast<int>(lo + span * std::clamp(pixel, 0, pixels - 1) / (pixels - 1));
}
