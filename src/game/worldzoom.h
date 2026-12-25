// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 THIONG
// Part of Imperivm Liga Steam. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "game/supplyroutes.h"
#include "game/unitroutes.h"
#include "game/worldcam.h"
#include "game/worldobjects.h"
#include "game/worldwater.h"

// The continuous zoom, in every match. It is of this computer alone: the match's shared state is only read, and what the local player may
// not see is left out by the game's own rules. Through the whole match the mod draws the
// world of the map view with one camera of its own (game/worldcam.h), from z_min (the whole map) to 4: the land as the game draws it
// (game/worldterrain.h), every object and decor the local player may see as the game draws them now (game/worldobjects.h), their rings
// and health bars, and the fog of war. The game no longer draws its own world (game/worldhooks.h); its picture, with its interface and
// whatever else it draws in the map view, goes over the world as it is, so nothing of the interface moves with the camera.
// The game's view (rcView) follows the camera through the game's own CenterOn, so what the game does near the camera (its sounds, its
// selection, its orders) is as it would be there; below z = 1, while the cursor is over the map view, it follows the world point under
// the cursor instead (once the mouse is still, or at once for a button), so every click, box, drag and hover reaches the game at that very point through its own code at any z. A move the
// game makes of its view (the minimap, a key, a script) moves the camera, and a step of its scroll (the edges, the arrows) pans it.
// Ctrl + wheel zooms on the point under the cursor. The middle button drags the camera. The whole map shortcut switches between the
// overview and the previous view. Clicking terrain or troops goes there. Click a structure to select it and double click to go there.

// The supply routes fade in below this z. A small map can fit the overview above it.
constexpr float kWorldMarksFromZ = 0.78f;
constexpr bool WorldTimersVisible(float z, bool overview) { return overview || z < kWorldMarksFromZ; }
// Overview markers and the finer outlines on individual sprites fade out as the camera approaches the ground.
constexpr float kWorldMarkersFromZ = 0.36f, kWorldMarkersWholeZ = 0.2f, kWorldArmiesFromZ = 0.28f, kWorldArmiesWholeZ = 0.18f;

// Wait for the release so Alt used for a ping, a window shortcut or another command is never a tap.
struct TradeRouteToggle {
	bool visible = true;
	bool pending = false;

	void Cancel() { pending = false; }

	bool Input(UINT msg, WPARAM key, LPARAM flags, bool allowed)
	{
		const bool down = msg == WM_KEYDOWN || msg == WM_SYSKEYDOWN;
		const bool up = msg == WM_KEYUP || msg == WM_SYSKEYUP;
		if (!down && !up) {
			if (msg >= WM_LBUTTONDOWN && msg <= WM_MOUSELAST) Cancel();
			return false;
		}
		if (!allowed || (key != VK_MENU && key != VK_LMENU && key != VK_RMENU)) {
			Cancel();
			return false;
		}
		if (down) {
			if (!(flags & (1L << 30))) pending = true;
			return false;
		}
		if (!pending) return false;
		Cancel();
		visible = !visible;
		return true;
	}
};

// The time until a site of the map has its item again (game/respawnsites.h), at its point of the projected space.
struct WorldTimer {
	float x = 0, y = 0;
	std::string text;
};

// What the presenter draws with each picture: the objects of the match (null until one is read) and the strips of land at 1:1 near the
// camera, in the map view (the game's logical pixels, exclusive).
struct WorldFrame {
	uint64_t serial = 0;
	RECT map = {};
	WorldCamSample camera;
	bool showGroundRect = false;
	float groundRect[4] = {};
	std::shared_ptr<const WorldScene> scene;
	// The strips of land at 1:1, as instances of the presenter's array of them.
	std::vector<WorldLandStrip> land;
	WorldWaterNow water;
	std::vector<SupplyRoute> routes;
	std::vector<WorldTimer> timers;
	// Where what is selected is going, at any z.
	std::shared_ptr<const std::vector<UnitRoute>> unitRoutes;
	UnitOrderClicks orderClicks;
	// Either fog mask is active. Until it is available the world must stay hidden.
	bool fogShaded = true;

	// The render thread can see the new camera while the game thread still prepares its terrain and fog.
	// Keep the previous view intact until the first matching frame. Within a view the wheel and pan stay live.
	WorldCamSample CameraFor(const WorldCamSample &live) const
	{
		return live.SameView(camera) ? live : camera;
	}
};

// On the window's thread, before the game: true when the message was taken (Ctrl + wheel and the middle button over the map view).
bool WorldZoomHandleMouse(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);
void WorldZoomRouteInput(UINT msg, WPARAM wp, LPARAM lp, bool handled);
// The window lost the mouse: a drag of the middle button ends.
void WorldZoomButtonsLost();
// On the game thread with each update of the match: starts and ends the camera, keeps the game's view behind it, silences the game's
// world and reads the scene. The background work runs only on the `outermost` update (not on one the game runs from inside another).
void WorldZoomGameTick(bool outermost, bool recovering);
// Game thread: the match is painted under the loading curtain, which lifts after this.
void WorldZoomMatchLoaded();
// Game thread: the match is over. Its camera goes at once: left on while the next match loads, the mouse would take the view the game has
// just centred on the player's town to where that camera pointed.
void WorldZoomMatchOver();
// Game thread: the game makes its view of the same match again. The camera stops until it is there and then goes on where it was; nothing
// of the match is dropped.
void WorldZoomViewAgain();
// Game thread: the game is about to destroy a map. What was kept of it goes.
void WorldZoomMapGone(const void *map);
// Game thread: the camera is on.
bool WorldZoomCameraOn();
// Game thread, from the map view's mouse: (sx, sy) is the cursor in the game's logical pixels; `local` gets the point of the game's map
// view that shows the world point under it. Below z = 1 the game's view goes to that point while the cursor is over the map view (at once
// for a press, a release or a button held out of it; for the hover once the mouse is still, as moving the view costs the game some
// milliseconds), so the game takes every click, box and drag at the very
// world point under the cursor; past z = 1 it lies in the game's view anyway. After the camera moves under a still cursor the game is
// given a move of the mouse where it is (through the window), so its hover, box, cursor and building's ghost follow.
// On the overview, a structure gets one complete click so the selection box cannot extend to units.
enum class WorldMouseAction { Pass, Click, Consume };
WorldMouseAction WorldZoomMousePoint(int &msg, int sx, int sy, short local[2], bool placing);
// The inventory asks for projected map pixels directly, bypassing the map view's mouse messages.
bool WorldZoomItemPoint(int sx, int sy, int point[2]);
// Game thread: what the camera shows of the map, in projected pixels (inclusive, within the map's bounds). False while it is off.
bool WorldZoomFootprint(int rect[4]);
// Game thread: follow a player's projected centre and zoom in thousandths (0: native ground view, 1: fit the whole map).
// False while the camera is off or locked.
bool WorldZoomFollowView(int x, int y, int zoom, bool newView);
// Game thread: the big map was asked for; true when the camera took it (it goes out to the whole map).
bool WorldZoomTakeBigMap();
// Game thread: a step of the game's scroll is running; SetViewRect asks whether to take its rectangle (true: the camera pans by it and
// the game's view stays).
void WorldZoomScrollBegin();
void WorldZoomScrollEnd();
bool WorldZoomTakeViewRect(const int *rect);
// The game records a fresh time on a first press, but keeps it on a second press even if it skips CenterOn.
struct WorldGroupTap {
	int number = -1;
	unsigned time = 0;

	bool Repeat(int key, int selected, unsigned at)
	{
		const bool repeat = key >= 0 && key == selected && number == key && time == at;
		number = key == selected ? key : -1;
		time = at;
		return repeat;
	}
};

// The game may centre on a hero or group, move the view directly, or only change the selection.
struct WorldZoomRecall {
	enum class Source { Shortcut, HeroWheel };
	RECT before = {};
	bool centered = false;
	POINT target = {};
	int group = -1;
	bool wheelOnMap = false;

	static int Group(unsigned key)
	{
		const unsigned short vk = static_cast<unsigned short>(key);
		return vk >= '0' && vk <= '9' ? vk - '0' : -1;
	}

	static bool Key(unsigned key)
	{
		return Group(key) >= 0 || static_cast<unsigned short>(key) == VK_OEM_COMMA;
	}

	bool Destination(const RECT &after, float &x, float &y) const
	{
		// During a group press the native view can be at the pointer, far from the hero.
		if (!centered && (wheelOnMap || group >= 0 || EqualRect(&before, &after))) return false;
		// Near an edge the game's 1:1 view can be clamped even when the zoomed camera can reach the hero.
		x = centered ? static_cast<float>(target.x) : (after.left + after.right) * 0.5f;
		y = centered ? static_cast<float>(target.y) : (after.top + after.bottom) * 0.5f;
		return true;
	}

	template <typename Dispatch> static void Run(const Dispatch &dispatch, int group = -1, Source source = Source::Shortcut)
	{
		if (!Begin(group, source)) return dispatch();
		__try {
			dispatch();
		}
		__finally {
			End();
		}
	}

private:
	static bool Begin(int group, Source source);
	static void End();
};
// Game thread: the game centred its view on the projected point `pos` (a hero, a group, the minimap, a script, an object followed): the
// camera goes there. The camera's own calls are left out.
void WorldZoomNoteCenterOn(const int *pos);
// Render thread: the world was drawn (the game's world stays silenced while this keeps coming).
void WorldZoomNoteWorldDrawn();
// Any thread: what to draw now, or null while the camera is off.
std::shared_ptr<const WorldFrame> WorldZoomLatest();

// What is shown of the scenes read: one, with what moved in it `back` of the way to where it was in the one before.
struct WorldShown {
	std::shared_ptr<const WorldScene> scene;
	float back = 0;
};
// Render thread: what to show of them at `now` for `cam`, a little behind the match (core/playout.h), so units move evenly although the
// scenes come unevenly.
WorldShown WorldZoomShown(const WorldCamSample &cam, int64_t now);
// Any thread: changes each time what was known of a match is dropped (it ended, or another one loads).
uint64_t WorldZoomMatchSerial();
// A draw from the match's shared random generator (net/rejoin_trace.cpp): counted when it comes from the code of the continuous zoom,
// which must never draw.
void WorldZoomNoteRandomDraw(const void *caller);
