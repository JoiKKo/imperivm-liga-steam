// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 THIONG
// Part of Imperivm Resurrected. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#define NOMINMAX
#include "game/waroverview.h"

#include <windows.h>

#include <utility>

#include "addr/engine.h"
#include "addr/script.h"
#include "addr/state.h"
#include "addr/ui.h"
#include "addr/world.h"
#include "game/allycolors.h"
#include "game/gamelayout.h"

namespace {

using PixelAt = const uint16_t *(__fastcall *)(void *, void *, int, int);
using Lock = void *(__cdecl *)(unsigned);
using Unlock = void(__cdecl *)(unsigned);
using IsKind = int(__fastcall *)(void *, void *, const char *);
using ObjectPosition = int *(__fastcall *)(void *, void *, int *);
using Transform = int *(__fastcall *)(void *, void *, int *, const int *);

template <class Fn> Fn Method(void *object, size_t offset)
{
	const uintptr_t table = Field<uintptr_t>(object, 0);
	if (table < addr::kGameRdataBegin || table > addr::kGameRdataEnd - offset - sizeof(uintptr_t)) return nullptr;
	const uintptr_t fn = Field<uintptr_t>(reinterpret_cast<void *>(table), offset);
	return fn >= addr::kGameTextBegin && fn < addr::kGameTextEnd ? reinterpret_cast<Fn>(fn) : nullptr;
}

bool CopyPixels(void *bitmap, WarOverview &out)
{
	const PixelAt pixel = Method<PixelAt>(bitmap, 0x10);
	const unsigned handle = Field<unsigned>(bitmap, 4);
	if (!pixel || !handle) return false;
	const bool acquire = !reinterpret_cast<Lock>(addr::kMemLockedPtr)(handle);
	if (acquire && !reinterpret_cast<Lock>(addr::kMemLock)(handle)) return false;
	__try {
		for (int y = 0; y < out.h; ++y) {
			const uint16_t *row = pixel(bitmap, nullptr, 0, y);
			if (!row) return false;
			for (int x = 0; x < out.w; ++x) out.pixels[y * out.w + x] = Rgb555ToRgb(row[x]);
		}
		return true;
	}
	__finally {
		if (acquire) reinterpret_cast<Unlock>(addr::kMemUnlock)(handle);
	}
}

bool Forum(const char *game, const char *settlement, void *zoom, Transform project, WarForum &forum)
{
	__try {
		// The primary building of the settlement determines whether it is a forum. A freed handle may still name its previous object.
		const uint16_t handle = Field<uint16_t>(settlement, 0x8c);
		if (handle == 0xffff) return false;
		void *building = reinterpret_cast<void *const *>(addr::kHandleTable)[handle];
		if (!building || Field<uint16_t>(building, 8) != handle) return false;
		void *cls = Field<void *>(building, 0x3c);
		if (!cls || !reinterpret_cast<IsKind>(addr::kIsKindOfName)(cls, nullptr, "BaseTownhall")) return false;
		const char *owner = Field<const char *>(settlement, 0x90);
		if (!owner) return false;
		const int index = Field<int>(owner, layout::kPlayerId);
		if (index < 0 || index >= layout::kPlayerCount || owner != layout::PlayerAt(game, index)) return false;
		const ObjectPosition position = Method<ObjectPosition>(building, 0x3c);
		int world[4] = {}, xy[2] = {};
		if (!position || !position(building, nullptr, world) || !project(zoom, nullptr, xy, world)) return false;
		forum = {xy[0], xy[1], Rgb555ToRgb(AllyColorsRealColor(index, Field<unsigned>(owner, layout::kPlayerColor))), index};
		return true;
	}
	__except (EXCEPTION_EXECUTE_HANDLER) {
		return false;
	}
}

bool Snapshot(WarOverview &out)
{
	const char *game = *reinterpret_cast<const char *const *>(addr::kGame);
	const char *map = *reinterpret_cast<const char *const *>(addr::kMap);
	const char *dialog = *reinterpret_cast<const char *const *>(addr::kZoomMapDialog);
	void *zoom = *reinterpret_cast<void *const *>(addr::kZoomMapGlobal);
	if (!game || !map || !dialog || !zoom) return false;
	// InitMapView transfers the terrain and buildings to the zoom dialog (+0x18) and frees the original.
	// Its working bitmap (+0x14) can be absent until the player opens the map and includes their fog of war.
	void *bitmap = Field<void *>(dialog, 0x18);
	if (!bitmap || Field<short>(bitmap, 0x10) != 16) return false;
	out.w = Field<int>(bitmap, 8);
	out.h = Field<int>(bitmap, 0xc);
	if (out.w < 2 || out.h < 2 || out.w > 8192 || out.h > 8192 || out.w * out.h > 16 * 1024 * 1024 ||
		Field<int>(dialog, 0x34) != out.w || Field<int>(dialog, 0x38) != out.h) return false;
	// As the native unit dots do, project straight from world coordinates to pixels of this bitmap, including terrain height.
	const Transform project = Method<Transform>(zoom, 0x64);
	if (!project) return false;
	const uintptr_t first = Field<uintptr_t>(map, 0x4c), end = Field<uintptr_t>(map, 0x50);
	if ((!first && end) || end < first || (end - first) % sizeof(void *) || end - first > 1024 * sizeof(void *)) return false;
	out.pixels.resize(static_cast<size_t>(out.w) * out.h);
	if (!CopyPixels(bitmap, out)) return false;
	for (uintptr_t entry = first; entry != end; entry += sizeof(void *)) {
		const char *settlement = *reinterpret_cast<const char *const *>(entry);
		WarForum forum;
		if (settlement && Forum(game, settlement, zoom, project, forum) && forum.x >= 0 && forum.x < out.w && forum.y >= 0 && forum.y < out.h)
			out.forums.push_back(forum);
	}
	return true;
}

bool SafeSnapshot(WarOverview &out)
{
	__try {
		return Snapshot(out);
	}
	__except (EXCEPTION_EXECUTE_HANDLER) {
		return false;
	}
}
}

bool ReadWarOverview(WarOverview &out)
{
	WarOverview result;
	if (!SafeSnapshot(result)) return false;
	out = std::move(result);
	return true;
}
