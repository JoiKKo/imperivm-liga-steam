// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 THIONG
// Part of Imperivm Resurrected. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#include "game/supplyroutes.h"

#define NOMINMAX
#include <windows.h>

#include <algorithm>
#include <cstddef>

#include "addr/engine.h"
#include "addr/script.h"
#include "addr/state.h"
#include "addr/world.h"
#include "game/diplomacyrules.h"
#include "game/gamelayout.h"
#include "game/povfog.h"
#include "game/worldsilhouette.h"

namespace {
typedef int *(__fastcall *ObjectPos_t)(void *object, void *edx, int *out);
typedef unsigned(__fastcall *Height_t)(void *map, void *edx, unsigned *position);
}

// Its slot 0x3c, as the game's own route drawing asks it, called only when its table and the function are the game's.
bool MapObjectPosition(char *object, int &x, int &y)
{
	const uintptr_t vtable = *reinterpret_cast<uintptr_t *>(object);
	if (vtable < addr::kGameRdataBegin || vtable >= addr::kGameRdataEnd) return false;
	const uintptr_t fn = reinterpret_cast<uintptr_t *>(vtable)[0x3c / 4];
	if (fn < addr::kGameTextBegin || fn >= addr::kGameTextEnd) return false;
	int out[4] = {};
	const int *p = reinterpret_cast<ObjectPos_t>(fn)(object, nullptr, out);
	if (!p) return false;
	x = p[0];
	y = p[1];
	return true;
}

void MapProject(void *map, int wx, int wy, int &x, int &y)
{
	unsigned position[] = {static_cast<unsigned>(wx), static_cast<unsigned>(wy)};
	x = wx;
	y = ((wy * 0xb5) >> 8) - static_cast<int>(reinterpret_cast<Height_t>(addr::kGetHeightAt)(map, nullptr, position));
}

// As CVXZoomMap::DrawLinkArrows (006124f0) finds them: the sender's owner shares its control with this player, the sender's supply
// (+0x5c) names an entry (+0x38) whose settlement (+0xc) is another one, still standing (+0x8c, its building), whose owner the sender has
// a ceasefire with.
void ReadSupplyRoutes(std::vector<SupplyRoute> &routes)
{
	routes.clear();
	char *map = *reinterpret_cast<char **>(addr::kMap);
	char *game = *reinterpret_cast<char **>(addr::kGame);
	if (!map || !game) return;
	char *local = layout::LocalPlayer(game);
	if (!local) return;
	const int viewer = Field<int>(local, layout::kPlayerId);
	if (viewer < 0 || viewer >= layout::kPlayerCount) return;
	char **table = reinterpret_cast<char **>(addr::kHandleTable);
	auto handle = [table](char *object, size_t offset) { return table[*reinterpret_cast<unsigned short *>(object + offset)]; };
	char **it = *reinterpret_cast<char ***>(map + 0x4c), **end = *reinterpret_cast<char ***>(map + 0x50);
	for (int n = 0; it && it != end && n < 1024; ++it, ++n) {
		char *from = *it;
		if (!from) continue;
		char *owner = *reinterpret_cast<char **>(from + 0x90);
		if (!owner || !(Field<unsigned>(owner, layout::kPlayerDiplomacy + viewer * 4) & diplomacy::kControl)) continue;
		char *building = handle(from, 0x8c), *supply = handle(from, 0x5c);
		if (!building || !supply) continue;
		char *entry = handle(supply, 0x38);
		char *to = entry ? handle(entry, 0xc) : nullptr;
		if (!to || to == from) continue;
		char *toBuilding = handle(to, 0x8c), *toOwner = *reinterpret_cast<char **>(to + 0x90);
		if (!toBuilding || !toOwner) continue;
		const int toId = Field<int>(toOwner, layout::kPlayerId);
		if (toId < 0 || toId >= layout::kPlayerCount || !(Field<unsigned>(owner, layout::kPlayerDiplomacy + toId * 4) & diplomacy::kCeasefire)) continue;
		int ax = 0, ay = 0, bx = 0, by = 0;
		if (!MapObjectPosition(building, ax, ay) || !MapObjectPosition(toBuilding, bx, by)) continue;
		SupplyRoute r;
		MapProject(map, ax, ay, r.ax, r.ay);
		MapProject(map, bx, by, r.bx, r.by);
		r.rgb = Rgb555ToRgb(Field<unsigned>(owner, layout::kPlayerColor) & 0x7fff);
		routes.push_back(r);
	}
}

namespace {
// CVXTeleport::destination is a handle. Traverse records the player's shared vision mask on the entrance that was used.
constexpr ptrdiff_t kDestination = 0x208, kTraversed = 0x214;

char *AsTeleport(char *building)
{
	if (!building) return nullptr;
	using Cast = char *(__fastcall *)(char *, void *, const char *);
	char *base = building + 4 + Field<int>(Field<const char *>(building, 4), 4);
	const auto cast = Field<Cast const *>(base, 0)[1];
	return cast(base, nullptr, *reinterpret_cast<const char *const *>(addr::kTeleportClassName));
}

bool ReadMouth(char *map, char *cave, int zoom, const CaveView &view, CaveMouth &m)
{
	int x = 0, y = 0;
	if (!MapObjectPosition(cave, x, y)) return false;
	MapProject(map, x, y, m.x, m.y);
	m.traversed = Field<unsigned>(cave, kTraversed);
	m.selected = (Field<unsigned>(cave, 0x2c) & 0x10000) != 0;
	if (view.zx > 0) {
		const auto shape = WorldSilhouetteOf(Field<const char *>(cave, 0x3c), zoom);
		if (shape) {
			m.halfW = std::max(10.0f, shape->w * zoom * view.zx * 0.5f);
			m.halfH = std::max(8.0f, shape->h * zoom * view.zy * 0.5f);
		}
	}
	return true;
}

void ReadCaveRoutes(std::vector<SupplyRoute> &routes, const WorldCamSample &cam, bool overMap, int mouseX, int mouseY)
{
	char *map = *reinterpret_cast<char **>(addr::kMap);
	char *game = *reinterpret_cast<char **>(addr::kGame);
	char *player = game ? layout::LocalPlayer(game) : nullptr;
	if (!map || !player || cam.mw <= 0 || cam.mh <= 0) return;
	const int id = Field<int>(player, layout::kPlayerId);
	if (id < 0 || id >= layout::kPlayerCount) return;
	CaveView view;
	view.mask = Field<unsigned>(layout::PlayerAt(game, id), 0x18);
	if (!view.mask) return;
	const float w = cam.bounds[2] - cam.bounds[0], h = cam.bounds[3] - cam.bounds[1];
	if (w <= 0 || h <= 0) return;
	// The first overview frame is captured before the camera switches. Use the same two independent scales as the overview.
	if (overMap) {
		view.zx = cam.mw / w;
		view.zy = cam.mh / h;
		view.x = cam.bounds[0] + w * 0.5f + (mouseX - cam.mcx) / view.zx;
		view.y = cam.bounds[1] + h * 0.5f + (mouseY - cam.mcy) / view.zy;
	}
	const float wanted = std::max(w / cam.mw, h / cam.mh);
	const int zoom = wanted < 11.3f ? 8 : wanted < 22.6f ? 16 : 32;
	char *const *table = reinterpret_cast<char *const *>(addr::kHandleTable);
	char *const *it = Field<char *const *>(map, 0x4c), *const *end = Field<char *const *>(map, 0x50);
	for (int n = 0; it && it != end && n < 1024; ++n, ++it) {
		if (!*it) continue;
		const auto centre = Field<uint16_t>(*it, 0x8c);
		char *a = centre == 0xffff ? nullptr : AsTeleport(table[centre]);
		if (!a) continue;
		const auto dest = Field<uint16_t>(a, kDestination);
		char *b = dest == 0xffff ? nullptr : AsTeleport(table[dest]);
		if (!b || b == a) continue;
		CaveMouth first, second;
		if (ReadMouth(map, a, zoom, view, first) && ReadMouth(map, b, zoom, view, second)) view.Add(routes, first, second);
	}
}
}

void AppendCaveRoutes(std::vector<SupplyRoute> &routes, const WorldCamSample &cam, bool overMap, int mouseX, int mouseY)
{
	__try {
		WithPovFog([&] { ReadCaveRoutes(routes, cam, overMap, mouseX, mouseY); });
	}
	__except (EXCEPTION_EXECUTE_HANDLER) {
		// Missing or stale cave handles must not discard the independently captured supply routes.
	}
}
