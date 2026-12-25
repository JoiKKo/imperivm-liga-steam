// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 THIONG
// Part of Imperivm Liga Steam. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#pragma once
#include <cstdint>

// The one camera of the map while the continuous zoom draws the world (game/worldzoom.h): a centre C in the game's projected pixels and a
// zoom z in logical pixels per projected pixel, with the map view's centre Mc as the point C is drawn at. A projected point W is drawn at
// Mc + (W - C) * (zx, zy). Only the overview fits the two axes independently.
//
// Every move is a glide of one world point W from where it is on the screen to a point A_end, with z going to a target: with
// k = e^(-dt / tau), z = z_to + (z_from - z_to) k and A = A_end + (A_start - A_end) k, and C follows from W being drawn at A. A wheel
// step keeps the point under the cursor there (A_start = A_end); a move the game asks for brings that point to Mc. A pan shifts W, so it
// moves the camera at once whatever glide is under way. It is a function of the time alone, so the game thread, which moves it, and the
// render thread, which draws it, agree without passing ticks.
// At ground zoom any axis that fits entirely in the view is centred.
// The game thread writes, both threads read; nothing here touches the game.

struct WorldCamSample {
	// The camera is on: the presenter draws the world with it.
	bool on = false;
	float z = 1, cx = 0, cy = 0;
	float zx = 1, zy = 1;
	bool overview = false;
	// The map view's centre and size, in the game's logical pixels.
	float mcx = 0, mcy = 0, mw = 0, mh = 0;
	// Projected map bounds, exclusive on the right and bottom. Drawing and picking share the same edges.
	float bounds[4] = {};
	// A hero jump can replace all visible terrain without changing scale or leaving ground view.
	uint64_t jump = 0;
	bool SameView(const WorldCamSample &other) const { return overview == other.overview && jump == other.jump; }
};

// The presenter can draw the world (Direct3D at feature level 10_0 or above); set by the render thread.
void WorldCamSetPresenterReady(bool ready);
bool WorldCamPresenterReady();

int64_t WorldCamNow();
// Starts the camera on (cx, cy) at the requested zoom for a map view of mw x mh centred on (mcx, mcy). `bounds` are the map's (left, top, right,
// bottom, exclusive); z stays within [zMin, zMax].
void WorldCamStart(float mcx, float mcy, float mw, float mh, float cx, float cy, float zMin, float zMax, const float *bounds, int64_t now, float zoom = 1);
// The camera just started goes at once to the centre and the z another one had.
void WorldCamRestore(float cx, float cy, float z, int64_t now);
// The map view or the map changed under a camera that is on: its frame is set again, the centre kept.
void WorldCamSetFrame(float mcx, float mcy, float mw, float mh, float zMin, const float *bounds, int64_t now);
// The whole map has its own scale, outside the range of Ctrl + wheel.
float WorldCamMapZoom(float viewW, float viewH, float mapW, float mapH);
bool WorldCamWholeMap(float z, float mapZoom);
float WorldCamReturnZoom(float groundZoom, float mapZoom);
// The overview fits the receiver's viewport. On the wire 1 (below any ground zoom) denotes that mode, 0 the native camera.
constexpr int kWorldCamOverviewZoom = 1;
enum class WorldCamScale { Local, Follow };
float WorldCamFollowTarget(int zoom, float current, float mapZoom);
// The focus marker centred on the return view, in projected world coordinates (right and bottom exclusive).
bool WorldCamGroundRect(const WorldCamSample &ground, const WorldCamSample &view, float mapZoom, float rect[4], bool heroFocus = false);
// The wheel stops at the game's own scale when it crosses it. A spectator can still follow players outside the wheel's range.
float WorldCamWheelTarget(float from, int steps, int speedPercent, float mapZoom);
// Glides z to zTo keeping the projected point under (lx, ly) of the screen there. The steps of one turn of the wheel keep the point of the
// first one, even if the hand moves the mouse a little or the map's edge held the centre: out and back in ends where it began.
void WorldCamZoomAt(float lx, float ly, float zTo, int64_t now);
// The same with no glide: it is there now.
void WorldCamZoomNow(float lx, float ly, float zTo, int64_t now);
// Glides the centre to the projected point (wx, wy), z going on to the z it glides to.
void WorldCamGlideTo(float wx, float wy, int64_t now);
// Puts the centre on (wx, wy) at once.
void WorldCamJump(float wx, float wy, int64_t now);
// Moves the camera by (dx, dy) projected pixels at once.
void WorldCamPan(float dx, float dy, int64_t now);
WorldCamSample WorldCamAt(int64_t now);
// The z the current glide ends at, and whether it has ended.
float WorldCamTarget();
bool WorldCamSettled(int64_t now);
void WorldCamStop();
// The centre in projected pixels and the zoom in thousandths (current for Follow, target for Local). False while off. This, and not the game's view
// (which follows the cursor when the camera is far), is where the player looks.
bool WorldCamView(int64_t now, int &x, int &y, int &zoom, WorldCamScale scale = WorldCamScale::Local);
// What the map view shows, inclusive. False while the camera is off.
bool WorldCamShown(int64_t now, int rect[4]);
// The projected point drawn at (lx, ly) of the screen. False in the margins, where there is no map to click.
bool WorldCamToWorld(const WorldCamSample &s, float lx, float ly, float &wx, float &wy);

// The camera tracks fractions of a pixel. Both native clicks and inventory drops pick the pixel containing the point.
struct WorldPointer {
	float wx = 0, wy = 0;
	int x = 0, y = 0;
	bool onMap = false;

	bool InView(int left, int top, int right, int bottom) const
	{
		return x >= left && x < right && y >= top && y < bottom;
	}
};
WorldPointer WorldCamPointer(const WorldCamSample &s, int sx, int sy);

// A failed hit test or a pending command must never count as empty ground.
struct WorldMapTarget {
	bool valid = false;
	uintptr_t object = 0;

	static WorldMapTarget FromHit(uintptr_t object, unsigned flags)
	{
		// CVXMapObj units and heroes are navigation targets on the overview.
		constexpr unsigned unit = 0x400000, hero = 0x1000000;
		return {true, (flags & (unit | hero)) ? 0 : object};
	}
};

enum class WorldMapAction { Pass, Select, Descend };

class WorldMapVisit {
	WorldCamSample origin;
	bool heroFocus = false;
	uintptr_t selected = 0;
	float pressX = 0, pressY = 0;
	int64_t pressAt = 0;
	bool released = false;

public:
	const WorldCamSample &Origin() const { return origin; }
	void Open(const WorldCamSample &ground, float mapZoom, int64_t now);
	bool FocusHero(const WorldCamSample &map, float x, float y);
	bool GroundRect(const WorldCamSample &map, float mapZoom, float rect[4]) const
	{
		return WorldCamGroundRect(origin, map, mapZoom, rect, heroFocus);
	}
	void Back(const WorldCamSample &map, int64_t now);
	void Descend(const WorldCamSample &map, float wx, float wy, int64_t now);
	WorldMapAction Pick(const WorldCamSample &map, float x, float y, WorldMapTarget (*targetAt)(int, int), int64_t now, bool nativeDouble = false);
	void Move(float x, float y);
	void Release(float x, float y);
	void CancelClick() { selected = 0; }
};
