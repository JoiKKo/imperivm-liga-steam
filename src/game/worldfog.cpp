// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 THIONG
// Part of Imperivm Liga Steam. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#include "game/worldfog.h"

#define NOMINMAX
#include <windows.h>

#include <algorithm>
#include <cstring>

#include "addr/state.h"
#include "addr/world.h"
#include "core/log.h"
#include "game/diplomacyrules.h"
#include "game/gamelayout.h"
#include "game/povfog.h"

namespace {
typedef unsigned char(__fastcall *IsExplored_t)(void *exploration, void *edx, unsigned *point, unsigned player);
typedef unsigned(__fastcall *VisionRun_t)(void *query, void *edx, int *point, void *player);
typedef void(__stdcall *ScreenToMap_t)(unsigned *out, const unsigned *in);

// CVXGame's CVXFog flags and CVXMap's exploration and inclusive world bounds.
const ptrdiff_t kGameFog = 0x44d4, kFogVision = 0xd4, kFogExplored = 0xd8;
const ptrdiff_t kMapExploration = 0xb0, kMapBounds = 0xb4;
constexpr int kSlices = 6;

struct Viewer {
	const void *game = nullptr;
	void *map = nullptr, *exploration = nullptr;
	unsigned index = 0, mask = 0;
	bool shaded = false, vision = false, allies = false, following = false;
	int world[4] = {};
	alignas(16) unsigned char player[0x40] = {};

	bool SameView(const Viewer &v) const
	{
		return game == v.game && map == v.map && exploration == v.exploration && index == v.index && mask == v.mask &&
			shaded == v.shaded && vision == v.vision && following == v.following && memcmp(world, v.world, sizeof(world)) == 0;
	}
};

struct Point {
	int x, y;
};

// CVXFog covers the game's own view. Extend its lattice into the margins visible through Ctrl + wheel.
struct Ground {
	int left = 0, top = 0, cols = 0, rows = 0;
	std::vector<uint16_t> shades;
	WorldFogWindow window;

	int At(int x, int y) const
	{
		const int dx = x - left, dy = y - top;
		if (dx < 0 || dy < 0 || dx / 16 >= cols - 1 || dy / 16 >= rows - 1) return 0;
		const uint16_t *p = &shades[static_cast<size_t>(dy / 16) * cols + dx / 16];
		return WorldInterpolateShade(p[0], p[1], p[cols], p[cols + 1], dx % 16, dy % 16);
	}

	void ExtendSight(const WorldSight &eye)
	{
		const int r = eye.radius;
		if (r <= 0) return;
		const int x0 = std::max(0, (eye.x - left - r) / 16), x1 = std::min(cols - 1, (eye.x - left + r) / 16);
		const int y0 = std::max(0, (eye.y - top - r) / 16), y1 = std::min(rows - 1, (eye.y - top + r) / 16);
		if (window.Inside(x0, y0) && window.Inside(x1, y1)) return;
		for (int y = y0; y <= y1; ++y) {
			const int64_t dy = top + y * 16 - eye.y;
			for (int x = x0; x <= x1; ++x) {
				if (window.Inside(x, y)) continue;
				const int64_t dx = left + x * 16 - eye.x;
				auto &cell = shades[static_cast<size_t>(y) * cols + x];
				if (cell && cell < 0x3e00) cell = std::max(cell, static_cast<uint16_t>(WorldSightShade(r, dx * dx + dy * dy)));
			}
		}
	}
};

struct State {
	Ground land;
	std::vector<Point> terrain;
	Viewer viewer;
	WorldFogGrid next;
	std::shared_ptr<const WorldFogGrid> grid;
	int slice = 0;
	DWORD sampled = 0, refreshed = 0;
	bool dirty = false, valid = false;
};
State g;
uint64_t g_epoch = 0, g_serial = 0;

bool ReadViewer(Viewer &v)
{
	__try {
		const char *game = *reinterpret_cast<char **>(addr::kGame);
		char *map = *reinterpret_cast<char **>(addr::kMap);
		if (!game || !map) return false;
		const char *fog = Field<const char *>(game, kGameFog);
		const char *player = layout::LocalPlayer(game);
		if (!fog || !player) return false;
		v.game = game;
		v.following = PovFogFollowing(game);
		v.map = map;
		v.exploration = Field<void *>(map, kMapExploration);
		v.index = static_cast<unsigned>((player - layout::PlayerAt(game, 0)) / static_cast<ptrdiff_t>(layout::kPlayerSize));
		if (v.index > 7) return true;
		v.shaded = Field<int>(fog, kFogExplored) != 0;
		v.vision = Field<int>(fog, kFogVision) != 0;
		if (v.shaded && !v.exploration) return false;
		memcpy(v.world, map + kMapBounds, sizeof(v.world));
		if (v.world[2] < v.world[0] || v.world[3] < v.world[1]) return false;
		// VisionRun reads the mask at +0x14. Use received sight (+0x18) and the player's own bit (+0xc) on a copy.
		const unsigned self = Field<unsigned>(player, 0xc);
		v.mask = WorldFogViewerMask(game, v.index);
		v.allies = v.mask != self;
		memcpy(v.player, player, sizeof(v.player));
		memcpy(v.player + 0x14, &v.mask, sizeof(v.mask));
		return true;
	}
	__except (EXCEPTION_EXECUTE_HANDLER) {
		return false;
	}
}

// CVXZoomMap first maps an overview pixel to the projected rectangle, then resolves the relief via ScreenToMap.
bool Project(const WorldCamSample &cam, const Viewer &v)
{
	__try {
		const WorldFogLayout &a = g.next;
		int left = v.world[2], top = v.world[3], right = v.world[0], bottom = v.world[1];
		for (int y = 0; y < a.rows; ++y) {
			const int py = a.overview ? WorldOverviewPixel(static_cast<int>(cam.bounds[1]), static_cast<int>(cam.bounds[3]), y * 8, static_cast<int>(cam.mh))
				: std::min(static_cast<int>(cam.bounds[3]) - 1, static_cast<int>(a.y0 + (y + 0.5f) * a.cellY));
			for (int x = 0; x < a.cols; ++x) {
				const int px = a.overview ? WorldOverviewPixel(static_cast<int>(cam.bounds[0]), static_cast<int>(cam.bounds[2]), x * 8, static_cast<int>(cam.mw))
					: std::min(static_cast<int>(cam.bounds[2]) - 1, static_cast<int>(a.x0 + (x + 0.5f) * a.cellX));
				const unsigned projected[] = {static_cast<unsigned>(px), static_cast<unsigned>(py)};
				unsigned pt[2] = {};
				reinterpret_cast<ScreenToMap_t>(addr::kScreenToMap)(pt, projected);
				Point &p = g.terrain[static_cast<size_t>(y) * a.cols + x];
				p.x = std::clamp(static_cast<int>(pt[0]), v.world[0], v.world[2]);
				p.y = std::clamp(static_cast<int>(pt[1]), v.world[1], v.world[3]);
				left = std::min(left, p.x);
				top = std::min(top, p.y);
				right = std::max(right, p.x);
				bottom = std::max(bottom, p.y);
			}
		}
		g.land.left = left & ~15;
		g.land.top = top & ~15;
		g.land.cols = (right - g.land.left) / 16 + 2;
		g.land.rows = (bottom - g.land.top) / 16 + 2;
		return true;
	}
	__except (EXCEPTION_EXECUTE_HANDLER) {
		return false;
	}
}

bool Known(const Viewer &v, int x, int y)
{
	unsigned pt[] = {static_cast<unsigned>(std::clamp(x, v.world[0], v.world[2])), static_cast<unsigned>(std::clamp(y, v.world[1], v.world[3]))};
	return !v.shaded || reinterpret_cast<IsExplored_t>(addr::kIsExplored)(v.exploration, nullptr, pt, v.index) != 0;
}

// CVXFog::Draw uses the current shades at +0xc8. The next buffer contains deltas, and +0xc4 is a byte count.
WorldNativeFog NativeFog(const Viewer &v)
{
	const auto *fog = Field<const char *>(v.game, kGameFog);
	const auto *native = Field<const uint16_t *>(fog, 0xc8);
	const int x0 = Field<int>(fog, 0xb8), y0 = Field<int>(fog, 0xbc);
	const int cols = Field<int>(fog, 0xc0), bytes = Field<int>(fog, 0xc4);
	if (!native || cols <= 1 || cols > 8192 || bytes <= 0 || bytes % (2 * cols) || (x0 & 15) || (y0 & 15)) return {};
	return WorldNativeFog{native, x0, y0, cols, bytes / (2 * cols)}.ForViewer(v.following);
}

bool CurrentSight(Viewer &v, int x, int y)
{
	alignas(16) unsigned char query[32] = {};
	int point[2] = {x, y};
	return reinterpret_cast<VisionRun_t>(addr::kVisionRun)(query, nullptr, point, v.player) != 0;
}

bool GroundKnown(Viewer &v, int x, int y)
{
	x = std::clamp(x, v.world[0], v.world[2]);
	y = std::clamp(y, v.world[1], v.world[3]);
	return WorldFogDiscovered(Known(v, x, y), v.vision, v.following && v.allies, [&] { return CurrentSight(v, x, y); });
}

bool ReadGround(Viewer &v, bool &extend)
{
	__try {
		const WorldNativeFog native = NativeFog(v);
		Ground &a = g.land;
		const auto known = [&](int wx, int wy) { return Known(v, wx, wy); };
		a.window.Reset((native.left - a.left) / 16, (native.top - a.top) / 16, native.cols, native.rows);
		for (int y = 0; y < a.rows; ++y) {
			const int wy = a.top + y * 16;
			for (int x = 0; x < a.cols; ++x) {
				const size_t i = static_cast<size_t>(y) * a.cols + x;
				const int wx = a.left + x * 16;
				const auto explored = [&] { return WorldFogHasExploration(wx, wy, known); };
				if (a.window.Copy(x, y, native.shades, a.shades, i, explored)) continue;
				extend = true;
				a.shades[i] = GroundKnown(v, wx, wy) ? (v.vision ? 0x2000 : 0x3c00) : 0;
			}
		}
		return true;
	}
	__except (EXCEPTION_EXECUTE_HANDLER) {
		return false;
	}
}

void PublishMasks()
{
	if (g.grid && !g.dirty) return;
	g.next.id = ++g_serial;
	g.grid = std::make_shared<WorldFogGrid>(g.next);
	g.dirty = false;
}

bool SampleGround(Viewer &v, const std::vector<WorldSight> &eyes)
{
	Ground &land = g.land;
	land.shades.resize(static_cast<size_t>(land.cols) * land.rows);
	land.window.saved.reserve(land.cols + land.rows);
	bool extend = false;
	if (!ReadGround(v, extend)) return false;
	if (extend && v.vision) {
		for (const WorldSight &eye : eyes) land.ExtendSight(eye);
	}
	for (size_t i = 0; i < g.terrain.size(); ++i) {
		const Point &p = g.terrain[i];
		const int shade = land.At(p.x, p.y);
		const uint8_t light = WorldShadeLight(shade);
		if (g.next.seen[i] != light) g.dirty = true;
		g.next.explored[i] = light ? 255 : 0;
		g.next.seen[i] = light;
	}
	land.window.Restore(land.shades);
	PublishMasks();
	return true;
}

bool OverviewSight(Viewer &v, int x, int y, const std::vector<WorldSight> &eyes)
{
	if (!CurrentSight(v, x, y)) return false;
	return WorldSightBright(NativeFog(v).Shade(x, y, eyes, [&](int wx, int wy) { return GroundKnown(v, wx, wy); }));
}

void OverviewAt(Viewer &v, int x, int y, uint8_t &explored, uint8_t &seen)
{
	const bool known = Known(v, x, y);
	const bool visible = v.vision && (known || v.allies) && CurrentSight(v, x, y);
	explored = known || visible ? 255 : 0;
	seen = !v.vision || visible ? 255 : 0;
}

bool SampleRow(Viewer &v, int row, bool &discovered)
{
	__try {
		WorldFogGrid &a = g.next;
		for (int col = 0; col < a.cols; ++col) {
			const size_t i = static_cast<size_t>(row) * a.cols + col;
			const Point &p = g.terrain[i];
			uint8_t explored, seen;
			OverviewAt(v, p.x, p.y, explored, seen);
			discovered |= a.explored[i] != explored;
			g.dirty |= discovered || a.seen[i] != seen;
			a.explored[i] = explored;
			a.seen[i] = seen;
		}
		return true;
	}
	__except (EXCEPTION_EXECUTE_HANDLER) {
		return false;
	}
}

bool SampleOverview(Viewer &v, DWORD now)
{
	const int count = g.grid ? std::clamp(static_cast<int>((now - g.sampled) / 16), 1, kSlices - g.slice) : kSlices;
	g.sampled = now;
	bool discovered = false;
	for (int end = g.slice + count; g.slice < end; ++g.slice) {
		for (int row = g.slice; row < g.next.rows; row += kSlices) {
			if (!SampleRow(v, row, discovered)) return false;
		}
	}
	// Keep the new frontier continuous when marching into unknown ground, without rescanning every frame.
	if (discovered && count < kSlices && now - g.refreshed >= 250) {
		for (int row = 0; row < g.next.rows; ++row) {
			if (!SampleRow(v, row, discovered)) return false;
		}
		g.slice = kSlices;
		g.refreshed = now;
	}
	if (g.slice == kSlices) {
		g.slice = 0;
		PublishMasks();
	}
	return true;
}
}

// CVXZoomMap rebuilds its bitmap inside WithPovFog. Its own projection accounts
// for the relief. Keep these samples independent of the animated camera's grid.
bool WorldFogClassic(void *zoom, int w, int h, void (*toWorld)(void *, int, int, int *), WorldFogGrid &grid)
{
	Viewer v;
	if (!ReadViewer(v) || !v.vision || v.index > 7) return false;
	grid.cols = (w + 7) / 8 + 1;
	grid.rows = (h + 7) / 8 + 1;
	const size_t size = static_cast<size_t>(grid.cols) * grid.rows;
	grid.explored.resize(size);
	grid.seen.resize(size);
	for (int row = 0; row < grid.rows; ++row) {
		for (int col = 0; col < grid.cols; ++col) {
			int point[2] = {};
			toWorld(zoom, std::min(w - 1, col * 8), std::min(h - 1, row * 8), point);
			const size_t i = static_cast<size_t>(row) * grid.cols + col;
			OverviewAt(v, point[0], point[1], grid.explored[i], grid.seen[i]);
		}
	}
	return true;
}

unsigned WorldFogViewerMask(const char *game, unsigned viewer)
{
	if (viewer >= layout::kPlayerCount) return 0;
	const char *player = layout::PlayerAt(game, viewer);
	unsigned mask = Field<unsigned>(player, 0xc) & 0xffffu;
	const unsigned received = Field<unsigned>(player, 0x18);
	for (int i = 0; i < layout::kPlayerCount; ++i) {
		if (!(received & (1u << i))) continue;
		const char *owner = layout::PlayerAt(game, i);
		if (Field<unsigned>(owner, layout::kPlayerDiplomacy + 4 * viewer) & diplomacy::kVision) mask |= 1u << i;
	}
	return mask;
}

void WorldFogStep(const WorldFogView &view, const std::vector<WorldSight> &eyes)
{
	Viewer v;
	if (!WithPovFog([&] { return ReadViewer(v); })) {
		WorldFogForget();
		return;
	}
	if (!g.valid || !g.viewer.SameView(v)) {
		WorldFogForget();
		g.valid = true;
	}
	g.viewer = v;
	if (!v.shaded && !v.vision) return;
	const WorldFogLayout area = WorldFogArea(view.cam, view.overview, view.z, g.next);
	const DWORD now = GetTickCount();
	if (!(area == g.next)) {
		if (area.overview != g.next.overview) ++g_epoch;
		g.grid.reset();
		g.slice = 0;
		g.refreshed = now;
		const size_t cells = static_cast<size_t>(area.cols) * area.rows;
		g.next.explored.assign(cells, 0);
		g.next.seen.assign(cells, 0);
		g.terrain.resize(cells);
		static_cast<WorldFogLayout &>(g.next) = area;
		if (!Project(view.cam, v)) {
			WorldFogForget();
			return;
		}
	}
	if (!(view.overview ? SampleOverview(v, now) : SampleGround(v, eyes))) {
		static int logged = 0;
		if (logged++ < 4) LogW("game", "zoom: could not read the game's fog for player %u", v.index);
		WorldFogForget();
	}
}

bool WorldFogCanSee(int x, int y, const std::vector<WorldSight> &eyes)
{
	if (!g.valid) return false;
	if (!g.viewer.vision) return true;
	if (!g.grid) return false;
	__try {
		if (g.grid->overview) return OverviewSight(g.viewer, x, y, eyes);
		return WorldSightBright(g.land.At(x, y)) && CurrentSight(g.viewer, x, y);
	}
	__except (EXCEPTION_EXECUTE_HANDLER) {
		return false;
	}
}

bool WorldFogClassicCanSee(int x, int y, const std::vector<WorldSight> &eyes)
{
	// The animated scene can belong to a different camera or spectator while the classic map is open.
	Viewer v;
	if (!ReadViewer(v)) return false;
	__try {
		return !v.vision || OverviewSight(v, x, y, eyes);
	}
	__except (EXCEPTION_EXECUTE_HANDLER) {
		return false;
	}
}

bool WorldFogShaded()
{
	return !g.valid || g.viewer.shaded || g.viewer.vision;
}

uint64_t WorldFogEpoch()
{
	return g_epoch;
}

std::shared_ptr<const WorldFogGrid> WorldFogExplored()
{
	return g.grid;
}

void WorldFogForget()
{
	if (!g.valid) return;
	g = State();
	++g_epoch;
}
