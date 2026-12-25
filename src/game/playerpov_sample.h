// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 THIONG
// Part of Imperivm Liga Steam. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#pragma once
#include <algorithm>
#include <cstdint>
#include <utility>
#include <vector>

#include "game/gamelayout.h"
#include "game/playerpov.h"
#include "game/respawnsites.h"

namespace povcapture {
// The holder field belongs to units only. A held hero can still be selected
// with a hotkey, but its position must not be drawn over the building.
inline PovSelection SelectedObject(const char *object, const char *player)
{
	if (!object || !player) return {};
	constexpr unsigned invisible = 0x200000, unit = 0x400000, building = 0x800000, hero = 0x1000000, scripted = 0x8000000;
	const unsigned flags = Field<unsigned>(object, 0x2c);
	if (!(flags & (unit | hero | building)) || (flags & (scripted | invisible)) || Field<const char *>(object, 0x70) != player) return {};
	PovSelection pick;
	pick.health = Field<int>(object, 0xc0);
	if (pick.health <= 0) return {};
	pick.maximum = Field<int>(object, 0xc8);
	if (flags & building) {
		pick.kind = PovSelectionKind::Building;
	} else {
		pick.held = Field<uint16_t>(object, 0x154) != 0xffff;
		if (pick.held && !(flags & hero)) return {};
		pick.kind = flags & hero ? PovSelectionKind::Hero : PovSelectionKind::Unit;
	}
	return pick;
}

template <class IsKind> PovSelectionKind BuildingKind(IsKind isKind)
{
	if (isKind("Outpost")) return PovSelectionKind::Fort;
	if (isKind("BaseVillage")) return PovSelectionKind::Village;
	if (isKind("BaseTownhall")) return PovSelectionKind::Forum;
	if (isKind("BaseBarracks")) return PovSelectionKind::Barracks;
	return PovSelectionKind::Building;
}

struct Rect {
	int left = 0, top = 0, right = 0, bottom = 0;
};

// CVXZoomMap stretches the whole projected map (+0x628) to its bitmap's inclusive destination.
// The ordinary view (+0x618) stays centred on the last region visited on the ground.
inline bool ClassicMapRects(const char *dialog, const char *visible, Rect &pixels, Rect &map)
{
	if (!dialog || !visible) return false;
	pixels = {Field<int>(dialog, 4), Field<int>(dialog, 8), Field<int>(dialog, 0xc), Field<int>(dialog, 0x10)};
	map = {Field<int>(visible, 0x628), Field<int>(visible, 0x62c), Field<int>(visible, 0x630), Field<int>(visible, 0x634)};
	return pixels.left < pixels.right && pixels.top < pixels.bottom && map.left < map.right && map.top < map.bottom;
}

inline bool Project(const Rect &from, const Rect &to, int sx, int sy, int &x, int &y)
{
	return RespawnProjectAxis(sx, from.left, from.right, to.left, to.right, x) &&
		RespawnProjectAxis(sy, from.top, from.bottom, to.top, to.bottom, y);
}

inline void AnchorCommand(const Rect &rect, int &x, int &y)
{
	if (x >= rect.left && x <= rect.right && y >= rect.top && y <= rect.bottom) return;
	x = (rect.left + rect.right) / 2;
	y = (rect.top + rect.bottom) / 2;
}

inline bool SamePoint(const PovPoint &a, const PovPoint &b)
{
	return a.space == b.space && a.x == b.x && a.y == b.y && a.command == b.command;
}

class Samples {
public:
	void Click(PlayerPovFrame frame)
	{
		if (frame.cursor.space != PovSpace::Hidden && pending.size() < 32) pending.push_back(std::move(frame));
	}

	void TakeClicks(std::vector<PlayerPovFrame> &out)
	{
		if (pending.empty()) return;
		lastCursor = pending.back().cursor;
		lastDrag = pending.back().dragStart;
		lastMap = pending.back().strategicMap;
		for (auto &frame : pending) out.push_back(std::move(frame));
		pending.clear();
	}

	bool PollDue(uint32_t wallMs)
	{
		if (sent && wallMs - lastPoll < 65) return false;
		lastPoll = wallMs;
		return true;
	}

	void Observe(PlayerPovFrame frame, uint16_t *handles, unsigned count, std::vector<PlayerPovFrame> &out)
	{
		std::sort(handles, handles + count);
		const auto end = std::unique(handles, handles + count);
		const bool keyframe = !sent || frame.clock - lastKeyframe >= 2000;
		frame.hasSelection = keyframe || !std::equal(handles, end, selection.begin(), selection.end());
		if (!frame.hasSelection && frame.strategicMap == lastMap && SamePoint(frame.cursor, lastCursor) && SamePoint(frame.dragStart, lastDrag)) return;
		if (frame.hasSelection) {
			selection.assign(handles, end);
			frame.selection = selection;
		}
		if (keyframe) lastKeyframe = frame.clock;
		sent = true;
		lastCursor = frame.cursor;
		lastDrag = frame.dragStart;
		lastMap = frame.strategicMap;
		out.push_back(std::move(frame));
	}

private:
	bool sent = false, lastMap = false;
	PovPoint lastCursor, lastDrag;
	std::vector<PlayerPovFrame> pending;
	std::vector<uint16_t> selection;
	uint32_t lastKeyframe = 0, lastPoll = 0;
};
}
