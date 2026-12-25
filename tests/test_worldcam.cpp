// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 THIONG
// Part of Imperivm Liga Steam. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#define NOMINMAX
#include "check.h"

#include <windows.h>

#include <algorithm>
#include <cmath>

#include "game/worldcam.h"
#include "game/worldzoom.h"

namespace {
const float kBounds[4] = {0, 0, 16000, 8000};
const float kW = 1600, kH = 900, kMin = 0.1f;

int64_t Ms(double ms)
{
	LARGE_INTEGER f;
	QueryPerformanceFrequency(&f);
	return static_cast<int64_t>(ms * static_cast<double>(f.QuadPart) / 1000.0);
}

void Start(float cx, float cy, int64_t now) { WorldCamStart(kW / 2, kH / 2, kW, kH, cx, cy, kMin, 4, kBounds, now); }

// The notches of a fast turn, `every` ms apart, the mouse moving `slip` pixels at each.
int64_t Turn(float lx, float ly, float by, int notches, double every, float slip, int64_t now)
{
	for (int i = 0; i < notches; i++) {
		WorldCamZoomAt(lx + slip * i, ly, std::clamp(WorldCamTarget() * by, kMin, 1.0f), now);
		now += Ms(every);
	}
	return now;
}

// Out to the whole map and back in, fast: the camera ends where it began, also beside the map's edges.
void OutAndBack()
{
	const float places[][2] = {{8000, 4000}, {1000, 600}, {15000, 7400}, {2500, 7000}};
	const float cursors[][2] = {{800, 450}, {100, 80}, {1500, 850}, {1300, 200}};
	for (const auto &at : places) {
		for (const auto &c : cursors) {
			int64_t now = WorldCamNow();
			Start(at[0], at[1], now);
			const WorldCamSample before = WorldCamAt(now);
			now = Turn(c[0], c[1], 0.8f, 12, 12, 1, now);
			now = Turn(c[0], c[1], 1.25f, 12, 12, 1, now);
			const WorldCamSample after = WorldCamAt(now + Ms(1000));
			CHECK(std::fabs(after.z - 1) < 0.001f);
			CHECK(std::fabs(after.cx - before.cx) < 1 && std::fabs(after.cy - before.cy) < 1);
		}
	}
}

// Away from the edges the point under the cursor does not move while it zooms.
void Anchor()
{
	int64_t now = WorldCamNow();
	Start(8000, 4000, now);
	float wx, wy, x, y;
	WorldCamToWorld(WorldCamAt(now), 1100, 300, wx, wy);
	for (int i = 0; i < 5; i++) {
		WorldCamZoomAt(1100, 300, WorldCamTarget() * 0.8f, now);
		for (int k = 0; k < 4; k++) {
			now += Ms(5);
			WorldCamToWorld(WorldCamAt(now), 1100, 300, x, y);
			CHECK(std::fabs(x - wx) < 0.5f && std::fabs(y - wy) < 0.5f);
		}
	}
}

// A turn is over when the mouse goes elsewhere or the camera is moved: the next one takes what is under the cursor then.
void NewTurn()
{
	int64_t now = WorldCamNow();
	Start(8000, 4000, now);
	now = Turn(800, 450, 0.8f, 2, 12, 0, now) + Ms(500);
	WorldCamPan(500, 0, now);
	float wx, wy, x, y;
	WorldCamToWorld(WorldCamAt(now), 1000, 450, wx, wy);
	WorldCamZoomAt(1000, 450, 1, now);
	WorldCamToWorld(WorldCamAt(now + Ms(1000)), 1000, 450, x, y);
	CHECK(std::fabs(x - wx) < 0.5f && std::fabs(y - wy) < 0.5f);
}

void AtOnce()
{
	const int64_t now = WorldCamNow();
	Start(3000, 2000, now);
	WorldCamZoomNow(kW / 2, kH / 2, kMin, now);
	CHECK(WorldCamAt(now).z == kMin);
	CHECK(WorldCamSettled(now));
	float wx, wy, x, y;
	WorldCamToWorld(WorldCamAt(now), 600, 400, wx, wy);
	WorldCamZoomNow(600, 400, 1, now);
	const WorldCamSample s = WorldCamAt(now), later = WorldCamAt(now + Ms(300));
	WorldCamToWorld(s, 600, 400, x, y);
	CHECK(s.z == 1);
	CHECK(std::fabs(x - wx) < 0.5f && std::fabs(y - wy) < 0.5f);
	CHECK(std::fabs(s.cx - later.cx) < 0.01f && std::fabs(s.cy - later.cy) < 0.01f);
}

void HeroAndGroupRecall()
{
	for (unsigned key = '0'; key <= '9'; ++key) {
		CHECK(WorldZoomRecall::Key(key));
		CHECK(WorldZoomRecall::Key(0x12340000u | key));
		CHECK(WorldZoomRecall::Group(0x12340000u | key) == static_cast<int>(key - '0'));
	}
	CHECK(WorldZoomRecall::Key(VK_OEM_COMMA));
	CHECK(WorldZoomRecall::Group(VK_OEM_COMMA) == -1);
	CHECK(!WorldZoomRecall::Key(VK_SPACE) && !WorldZoomRecall::Key(VK_LEFT) && !WorldZoomRecall::Key('Q'));

	// Empty groups, creating a group and selecting without a focus request leave the camera alone.
	const RECT before = {2200, 1550, 3800, 2450};
	WorldZoomRecall recall{before};
	float x, y;
	CHECK(!recall.Destination(before, x, y));
	const RECT movedView = {12200, 5950, 13800, 6850};
	CHECK(recall.Destination(movedView, x, y) && x == 13000 && y == 6400);
	recall.centered = true;
	recall.target = {15500, 7600};
	CHECK(recall.Destination(before, x, y) && x == 15500 && y == 7600);
	CHECK(recall.Destination({14400, 7100, 16000, 8000}, x, y) && x == 15500 && y == 7600);

	const int64_t now = WorldCamNow();
	for (float z : {0.5f, 1.0f, 1.25f, 2.0f}) {
		Start(3000, 2000, now);
		WorldCamRestore(3000, 2000, z, now);
		WorldCamGlideTo(9000, 5000, now);
		const int64_t first = now + Ms(12), second = first + Ms(8);
		CHECK(WorldCamAt(first).cx > 3000 && WorldCamAt(first).cx < 9000);
		recall = {before};
		CHECK(recall.Destination(movedView, x, y));
		WorldCamJump(x, y, first);
		CHECK(WorldCamAt(first).cx == 13000 && WorldCamAt(first).cy == 6400);
		CHECK(WorldCamSettled(first) && WorldCamTarget() == z);
		WorldFrame firstHero, secondHero;
		firstHero.camera = WorldCamAt(first);
		recall = {movedView, true, {2400, 1100}};
		CHECK(recall.Destination({1600, 650, 3200, 1550}, x, y));
		WorldCamJump(x, y, second);
		secondHero.camera = WorldCamAt(second);
		// The camera can jump while the presenter still holds terrain and fog from the first hero, or vice versa.
		CHECK(firstHero.CameraFor(secondHero.camera).cx == 13000);
		CHECK(secondHero.CameraFor(firstHero.camera).cx == 2400);
		for (double ms : {0.0, 16.0, 40.0, 500.0}) {
			const auto s = WorldCamAt(second + Ms(ms));
			CHECK(s.cx == 2400 && s.cy == 1100 && s.z == z);
		}
		WorldCamJump(0, 8000, second);
		const auto edge = WorldCamAt(second);
		CHECK(edge.cx == kW / (2 * z) && edge.cy == 8000 - kH / (2 * z));
	}

	// A zoom in progress keeps its timing, but the next turn anchors at the new hero.
	Start(3000, 2000, now);
	WorldCamZoomAt(1000, 350, 1.25f, now);
	const auto expected = WorldCamAt(now + Ms(80));
	WorldCamJump(13000, 6400, now + Ms(30));
	const auto moved = WorldCamAt(now + Ms(80));
	CHECK(moved.cx == 13000 && moved.cy == 6400 && moved.z == expected.z);
	WorldCamZoomAt(1000, 350, 1, now + Ms(400));
	const auto after = WorldCamAt(now + Ms(900));
	CHECK(after.cx == 12960 && after.cy == 6420 && after.z == 1);
}

void MapGroupRecall()
{
	WorldGroupTap tap;
	CHECK(!tap.Repeat(1, 1, 1000));
	CHECK(!tap.Repeat(1, 1, 2000)); // Too late, the game recorded a new first press.
	CHECK(tap.Repeat(1, 1, 2000));
	CHECK(!tap.Repeat(3, 1, 2000)); // Empty group.
	CHECK(!tap.Repeat(0, 0, 2500));
	CHECK(tap.Repeat(0, 0, 2500));
	const int64_t now = WorldCamNow(), second = now + Ms(100);
	for (float zoom : {0.5f, 0.8f, 1.0f, 1.25f, 2.0f}) {
		WorldCamStart(kW / 2, kH / 2, kW, kH, 3800, 2500, kMin, 4, kBounds, now, zoom);
		WorldFrame before, map, hero;
		before.camera = WorldCamAt(now);
		WorldMapVisit visit;
		visit.Open(before.camera, kMin, now);
		map.camera = WorldCamAt(now);
		WorldZoomRecall recall{{3000, 2050, 4600, 2950}, false, {}, 1};
		const RECT pointer = {1600, 300, 3200, 1200};
		float x = 0, y = 0;
		CHECK(!recall.Destination(pointer, x, y));
		CHECK(WorldCamAt(now).overview);
		recall.centered = true;
		recall.target = {13000, 6400};
		CHECK(recall.Destination(pointer, x, y));
		visit.Descend(map.camera, x, y, second);
		hero.camera = WorldCamAt(second);
		CHECK(!visit.Origin().on && WorldCamSettled(second));
		CHECK(map.CameraFor(hero.camera).overview);
		CHECK(before.CameraFor(hero.camera).cx == 3800);
		CHECK(hero.CameraFor(before.camera).cx == 13000);
		for (double ms : {0.0, 8.0, 16.0, 100.0, 500.0}) {
			const auto live = WorldCamAt(second + Ms(ms));
			CHECK(!live.overview && live.z == zoom && live.cx == 13000 && live.cy == 6400);
		}
		// The classic map suspends the camera. Its first frame also starts directly on the requested group.
		WorldCamStop();
		WorldCamStart(kW / 2, kH / 2, kW, kH, x, y, kMin, 4, kBounds, second, WorldCamReturnZoom(zoom, kMin));
		const auto resumed = WorldCamAt(second);
		CHECK(WorldCamSettled(second) && resumed.z == zoom && resumed.cx == 13000 && resumed.cy == 6400);
		CHECK(!resumed.SameView(hero.camera));
	}
}

// The wheel stops at the game's own scale on the way to either limit, at every speed.
void WheelSpeed()
{
	CHECK(std::fabs(WorldCamWheelTarget(1, -1, 100, kMin) - 0.8f) < 1e-4f);
	for (int speed = 50; speed <= 200; speed++) {
		for (float start = 0.5f; start < 1; start *= 1.013f) {
			float z = start;
			bool own = false;
			for (int i = 0; i < 20 && z < 2; i++) {
				const float to = WorldCamWheelTarget(z, 1, speed, kMin);
				CHECK(to > z && to <= 2);
				z = to;
				own = own || z == 1;
			}
			CHECK(own && z == 2 && WorldCamWheelTarget(z, 1, speed, kMin) == z);
			own = false;
			for (int i = 0; i < 20 && z > 0.5f; i++) {
				const float to = WorldCamWheelTarget(z, -1, speed, kMin);
				CHECK(to < z && to >= 0.5f);
				z = to;
				own = own || z == 1;
			}
			CHECK(own && z == 0.5f && WorldCamWheelTarget(z, -1, speed, kMin) == z);
		}
	}
	CHECK(WorldCamWheelTarget(1, 1, 200, kMin) > WorldCamWheelTarget(1, 1, 100, kMin));
	CHECK(WorldCamWheelTarget(1, 1, 100, kMin) > WorldCamWheelTarget(1, 1, 50, kMin));
	CHECK(WorldCamWheelTarget(1, 120, 200, kMin) == 2);
	CHECK(WorldCamWheelTarget(1, -120, 200, kMin) == 0.5f);
}

void RespawnTimers()
{
	CHECK(WorldTimersVisible(0.77f, false));
	CHECK(!WorldTimersVisible(0.78f, false));
	CHECK(!WorldTimersVisible(1.0f, false));
	for (float z : {WorldCamMapZoom(kW, kH, 2000, 1000), WorldCamMapZoom(kW, kH, 1000, 500)}) {
		CHECK(z > kWorldMarksFromZ);
		CHECK(WorldTimersVisible(z, WorldCamWholeMap(z, z)));
		CHECK(!WorldTimersVisible(z, WorldCamWholeMap(z, kMin)));
	}
}

void WholeMap()
{
	for (float mapZoom : {kMin, 0.49f, 0.6f, 0.999f}) {
		const float low = WorldCamWheelTarget(1, -20, 200, mapZoom);
		CHECK(low >= 0.5f && !WorldCamWholeMap(low, mapZoom));
		CHECK(WorldCamWholeMap(mapZoom, mapZoom));
		CHECK(WorldCamWheelTarget(mapZoom, 1, 100, mapZoom) == mapZoom);
		CHECK(WorldCamWheelTarget(mapZoom, -1, 100, mapZoom) == mapZoom);
	}
	const int64_t now = WorldCamNow();
	Start(8000, 4000, now);
	WorldCamZoomNow(kW / 2, kH / 2, kMin, now);
	WorldCamSetFrame(kW / 4, kH / 4, kW / 2, kH / 2, kMin / 2, kBounds, now);
	CHECK(WorldCamTarget() == kMin / 2);
	WorldCamZoomNow(300, 200, 1, now);
	CHECK(WorldCamTarget() == 1);
}

WorldMapTarget Empty(int, int) { return {true, 0}; }

void MapUnitClick()
{
	const int64_t now = WorldCamNow();
	Start(3800, 2500, now);
	WorldMapVisit visit;
	const auto building = [](int, int) { return WorldMapTarget::FromHit(75, 0x800000); };
	const auto unit = [](int, int) { return WorldMapTarget::FromHit(76, 0x400001); };
	const auto hero = [](int, int) { return WorldMapTarget::FromHit(75, 0x1410002); };
	CHECK(WorldMapTarget::FromHit(77, 0).object == 77);
	CHECK(WorldMapTarget::FromHit(78, 0x1000000).object == 0);
	for (bool doubleClick : {false, true}) {
		visit.Open(WorldCamAt(now), kMin, now);
		const auto map = WorldCamAt(now);
		CHECK(visit.Pick(map, 600, 450, building, now) == WorldMapAction::Select);
		visit.Release(600, 450);
		CHECK(visit.Pick(map, 600, 450, doubleClick ? +hero : +unit, now, doubleClick) == WorldMapAction::Descend);
		const auto ground = WorldCamAt(now);
		CHECK(!ground.overview && ground.cx == 6000 && ground.cy == 4000);
		CHECK(visit.Pick(ground, 600, 450, unit, now) == WorldMapAction::Pass);
	}
}

void MapSelection()
{
	using Action = WorldMapAction;
	const int64_t now = WorldCamNow();
	Start(3800, 2500, now);
	WorldCamRestore(3800, 2500, 1.25f, now);
	WorldMapVisit visit;
	visit.Open(WorldCamAt(now), kMin, now);
	const WorldCamSample map = WorldCamAt(now);
	// The native picker and the selection manager must see the same projected pixel.
	const auto target = [](int x, int y) -> WorldMapTarget {
		if (x == 12000 && y == 6666) return {true, 1};
		if (x == 1000 && y == 888) return {true, 2};
		return {true, 0};
	};
	CHECK(visit.Pick(map, 1200, 750, target, now) == Action::Select);
	visit.Release(1200, 750);
	CHECK(visit.Pick(map, 100, 100, target, now) == Action::Select);
	visit.Release(100, 100);
	CHECK(WorldCamAt(now).overview);
	CHECK(visit.Pick(map, 800, 450, [](int, int) { return WorldMapTarget{}; }, now) == Action::Pass);
	visit.Back(WorldCamAt(now), now);
	const WorldCamSample ground = WorldCamAt(now);
	CHECK(ground.cx == 3800 && ground.cy == 2500 && ground.z == 1.25f);
	visit.Open(ground, kMin, now);
	CHECK(visit.Pick(WorldCamAt(now), 1200, 750, target, now) == Action::Select);
	visit.Release(1200, 750);
	CHECK(visit.Pick(WorldCamAt(now), 600, 450, target, now) == Action::Descend);
	const WorldCamSample moved = WorldCamAt(now);
	CHECK(!moved.overview && moved.cx == 6000 && moved.cy == 4000 && moved.z == ground.z);
}

void MapDoubleClick()
{
	using Action = WorldMapAction;
	const int64_t now = WorldCamNow();
	const int64_t soon = now + Ms(GetDoubleClickTime() / 2.0);
	const int64_t late = now + Ms(GetDoubleClickTime() + 1.0);
	const auto object = [](int, int) { return WorldMapTarget{true, 75}; };
	const auto neighbour = [](int, int) { return WorldMapTarget{true, 76}; };
	const auto blocked = [](int, int) { return WorldMapTarget{}; };
	for (bool native : {false, true}) {
		Start(3000, 2500, now);
		const float zoom = native ? 0.5f : 2.0f;
		WorldCamRestore(3000, 2500, zoom, now);
		WorldMapVisit visit;
		visit.Open(WorldCamAt(now), kMin, now);
		const auto map = WorldCamAt(now);
		CHECK(visit.Pick(map, 1199, 749, object, now) == Action::Select);
		visit.Release(1199, 749);
		CHECK(visit.Pick(map, 1200, 750, neighbour, soon, native) == Action::Select);
		visit.Release(1200, 750);
		CHECK(visit.Pick(map, 1200, 750, neighbour, soon, native) == Action::Descend);
		const auto ground = WorldCamAt(soon);
		CHECK(!ground.overview && ground.z == zoom && ground.cx == 12000 && std::fabs(ground.cy - 6666.667f) < 0.01f);
	}

	Start(3000, 2500, now);
	WorldMapVisit visit;
	visit.Open(WorldCamAt(now), kMin, now);
	const auto map = WorldCamAt(now);
	const auto first = [&] {
		visit.CancelClick();
		CHECK(visit.Pick(map, 1000, 350, object, now) == Action::Select);
		visit.Release(1000, 350);
	};
	first();
	CHECK(visit.Pick(map, 1000, 350, object, late) == Action::Select);
	CHECK(visit.Pick(map, 1000, 350, object, late) == Action::Select);
	first();
	visit.Move(1012, 350);
	visit.Move(1000, 350);
	CHECK(visit.Pick(map, 1000, 350, object, soon) == Action::Select);
	first();
	CHECK(visit.Pick(map, 1000, 350, blocked, soon, true) == Action::Pass);
	CHECK(visit.Pick(map, 1000, 350, object, soon) == Action::Select);
	first();
	visit.Back(map, now);
	visit.Open(WorldCamAt(now), kMin, now);
	CHECK(visit.Pick(map, 1000, 350, object, soon, true) == Action::Select);
	visit.Release(1000, 350);
	CHECK(visit.Pick(map, 1002, 351, object, soon) == Action::Descend);
	CHECK(WorldCamAt(soon).cx == 10020);
}

void MapReturn()
{
	const int64_t now = WorldCamNow();
	for (float z : {0.5f, 1.0f, 1.25f, 2.0f}) {
		Start(3000, 2000, now);
		WorldCamRestore(3000, 2000, z, now);
		WorldMapVisit visit;
		visit.Open(WorldCamAt(now), kMin, now);
		CHECK(WorldCamAt(now).overview);
		WorldCamPan(4200, 3500, now);
		WorldCamGlideTo(12000, 6400, now);
		WorldCamJump(8000, 5500, now);
		WorldCamSetFrame(900, 600, 1800, 1200, 0.1125f, kBounds, now);
		const WorldCamSample map = WorldCamAt(now);
		CHECK(visit.Pick(map, 1800, 600, Empty, now) == WorldMapAction::Pass);
		CHECK(WorldCamAt(now).overview);
		visit.Back(map, now);
		const WorldCamSample back = WorldCamAt(now);
		CHECK(!back.overview && back.cx == 3000 && back.cy == 2000 && back.z == z);
		CHECK(back.zx == z && back.zy == z);
		CHECK(visit.Pick(back, 500, 300, Empty, now) == WorldMapAction::Pass);
	}
}

void OverviewHeroWheel()
{
	const int64_t now = WorldCamNow();
	const RECT pointer = {7000, 400, 8600, 1300};
	WorldZoomRecall wheel{{2200, 1550, 3800, 2450}};
	wheel.wheelOnMap = true;
	float x, y;
	CHECK(!wheel.Destination(pointer, x, y));
	for (float z : {0.5f, 1.0f, 1.25f, 2.0f}) {
		Start(3000, 2000, now);
		WorldCamRestore(3000, 2000, z, now);
		WorldMapVisit visit;
		visit.Open(WorldCamAt(now), kMin, now);
		const auto map = WorldCamAt(now);
		float rect[4];
		CHECK(map.overview && visit.GroundRect(map, kMin, rect));
		const float width = rect[2] - rect[0], height = rect[3] - rect[1];
		for (POINT hero : {POINT{13000, 6400}, POINT{2400, 1100}, POINT{13000, 6400}}) {
			wheel.centered = true;
			wheel.target = hero;
			CHECK(wheel.Destination(pointer, x, y));
			CHECK(visit.FocusHero(map, x, y));
			visit.Move(1580, 120);
			CHECK(visit.GroundRect(map, kMin, rect));
			CHECK((rect[0] + rect[2]) * 0.5f == x && (rect[1] + rect[3]) * 0.5f == y);
			CHECK(std::fabs(rect[2] - rect[0] - width) < 0.01f && std::fabs(rect[3] - rect[1] - height) < 0.01f);
			CHECK(visit.Origin().z == z && WorldCamAt(now).SameView(map) && WorldCamTarget() == map.z);
		}
		CHECK(!visit.FocusHero(map, 16000, 100));
		visit.Back(map, now);
		const auto ground = WorldCamAt(now);
		CHECK(!ground.overview && ground.cx == 13000 && ground.cy == 6400 && ground.z == z);
		CHECK(!visit.FocusHero(map, 1500, 1000));
		visit.Open(ground, kMin, now);
		CHECK(visit.FocusHero(map, 5, 7996));
		CHECK(visit.GroundRect(map, kMin, rect));
		CHECK(rect[0] >= 0 && rect[0] <= 5 && rect[3] >= 7996 && rect[3] <= 8000);
		visit.Back(map, now);
		CHECK(WorldCamAt(now).cx == kW / (2 * z) && WorldCamAt(now).cy == 8000 - kH / (2 * z));
		visit.Open(WorldCamAt(now), kMin, now);
		CHECK(visit.GroundRect(map, kMin, rect) && rect[0] > 0 && rect[3] < 8000);
		CHECK(visit.FocusHero(map, 13000, 6400));
		const auto empty = [](int, int) { return WorldMapTarget{true, 0}; };
		CHECK(visit.Pick(map, 800, 450, empty, now) == WorldMapAction::Descend);
		CHECK(WorldCamAt(now).cx == 8000 && WorldCamAt(now).cy == 4000 && WorldCamAt(now).z == z);
	}
}

void OverviewFootprint()
{
	const int64_t now = WorldCamNow();
	float rect[4] = {};
	for (float zoom : {0.5f, 0.8f, 1.0f, 2.0f}) {
		for (float x : {0.f, 5400.f, 16000.f}) {
			Start(x, 0, now);
			WorldCamRestore(x, 0, zoom, now);
			const auto ground = WorldCamAt(now);
			float first[4] = {};
			CHECK(WorldCamGroundRect(ground, ground, kMin, first));
			WorldMapVisit visit;
			visit.Open(ground, kMin, now);
			const auto map = WorldCamAt(now);
			CHECK(map.zx != map.zy);
			CHECK(WorldCamGroundRect(visit.Origin(), map, kMin, rect));
			CHECK(std::equal(first, first + 4, rect));
			CHECK(rect[0] > 0 && rect[1] > 0 && rect[2] < 16000 && rect[3] < 8000);
			CHECK(std::fabs(rect[2] - rect[0] - 0.6f * kW / zoom) < 0.01f);
			CHECK(std::fabs(rect[3] - rect[1] - 0.6f * kH / zoom) < 0.01f);
			CHECK(std::fabs((rect[0] + rect[2]) * 0.5f - ground.cx) < 0.01f);
			CHECK(std::fabs((rect[1] + rect[3]) * 0.5f - ground.cy) < 0.01f);
			visit.Move(1599, 899);
			visit.Back(map, now);
			CHECK(WorldCamAt(now).cx == ground.cx && WorldCamAt(now).z == zoom);
			CHECK(!WorldCamGroundRect(visit.Origin(), map, kMin, rect));
		}
	}
	// A resize in the overview can put the old centre outside the new camera's range.
	Start(0, 8000, now);
	WorldMapVisit visit;
	visit.Open(WorldCamAt(now), kMin, now);
	WorldCamSetFrame(2560, 800, 5120, 1440, 0.18f, kBounds, now);
	const auto wide = WorldCamAt(now);
	CHECK(WorldCamGroundRect(visit.Origin(), wide, wide.z, rect));
	CHECK(std::fabs((rect[2] - rect[0]) * wide.zx - 0.15f * wide.mw) < 0.01f);
	CHECK(std::fabs((rect[3] - rect[1]) / (rect[2] - rect[0]) - 1440.f / 5120.f) < 0.001f);
	visit.Back(wide, now);
	CHECK((rect[0] + rect[2]) * 0.5f == WorldCamAt(now).cx);
	CHECK((rect[1] + rect[3]) * 0.5f == WorldCamAt(now).cy);

	WorldCamSample tiny = WorldCamAt(now);
	tiny.bounds[0] = -70;
	tiny.bounds[2] = 400;
	CHECK(WorldCamGroundRect(tiny, tiny, kMin, rect));
	CHECK((rect[0] + rect[2]) * 0.5f == 165 && std::fabs(rect[2] - rect[0] - 70.5f) < 0.01f);
	tiny.bounds[2] = -70;
	CHECK(!WorldCamGroundRect(tiny, tiny, kMin, rect));
	// A large map on a small screen still has room for the marker's two three-pixel borders.
	const float huge[] = {0, 0, 32768, 23200};
	WorldCamStart(640, 380, 1280, 620, 16000, 11500, 0.026f, 4, huge, now);
	WorldCamRestore(16000, 11500, 2, now);
	visit.Open(WorldCamAt(now), 0.026f, now);
	const auto largeMap = WorldCamAt(now);
	CHECK(WorldCamGroundRect(visit.Origin(), largeMap, largeMap.z, rect));
	CHECK(std::fabs((rect[3] - rect[1]) * largeMap.zy - 8) < 0.01f);
	CHECK(WorldCamReturnZoom(0.5f, 0.5f) == 0.55f);
	CHECK(WorldCamReturnZoom(2.0f, 0.5f) == 2.0f);
}

void MapDuringWheel()
{
	const int64_t now = WorldCamNow(), open = now + Ms(16);
	for (int steps : {-8, -1, 1, 8}) {
		for (bool click : {false, true}) {
			Start(3800, 2500, now);
			const float zoom = WorldCamWheelTarget(1, steps, 100, kMin);
			WorldCamZoomAt(1000, 350, zoom, now);
			const auto before = WorldCamAt(open);
			CHECK(before.z != zoom);
			WorldMapVisit visit;
			visit.Open(before, kMin, open);
			const auto map = WorldCamAt(open);
			CHECK(map.overview);
			if (click) CHECK(visit.Pick(map, 600, 450, Empty, open) == WorldMapAction::Descend);
			else visit.Back(map, open);
			const auto ground = WorldCamAt(open);
			CHECK(!ground.overview && ground.z == zoom && WorldCamTarget() == zoom);
			CHECK(ground.cx == (click ? 6000 : before.cx) && ground.cy == (click ? 4000 : before.cy));
		}
	}
	// The larger view now fits the whole map at the former ground zoom.
	Start(8000, 4000, now);
	WorldCamRestore(8000, 4000, 0.5f, now);
	WorldMapVisit visit;
	visit.Open(WorldCamAt(now), kMin, now);
	WorldCamSetFrame(4000, 2000, 8000, 4000, 0.5f, kBounds, now);
	visit.Back(WorldCamAt(now), now);
	CHECK(!WorldCamAt(now).overview && WorldCamTarget() == WorldCamWheelTarget(1, -8, 100, 0.5f));
}

void MapFirstFrame()
{
	const int64_t now = WorldCamNow();
	for (float zoom : {0.5f, 0.8f, 1.0f, 1.25f, 2.0f}) {
		for (bool click : {false, true}) {
			// A paused camera (classic map) must start directly at the saved zoom.
			WorldCamStop();
			WorldCamStart(kW / 2, kH / 2, kW, kH, 3800, 2500, kMin, 4, kBounds, now, zoom);
			CHECK(WorldCamAt(now).z == zoom && WorldCamTarget() == zoom && WorldCamSettled(now));
			WorldMapVisit visit;
			WorldFrame ground, overview;
			for (int i = 0; i < 2; ++i) {
				const auto open = now + Ms(1000 * i), close = open + Ms(i ? 120 : 1);
				ground.camera = WorldCamAt(open);
				visit.Open(ground.camera, kMin, open);
				overview.camera = WorldCamAt(open);
				// Either the camera or the frame may be read first across a view switch.
				CHECK(overview.camera.overview && overview.CameraFor(ground.camera).overview);
				CHECK(ground.CameraFor(overview.camera).z == zoom);
				if (click) CHECK(visit.Pick(overview.camera, 600, 450, Empty, close) == WorldMapAction::Descend);
				else visit.Back(overview.camera, close);
				CHECK(WorldCamSettled(close));
				const auto pending = overview.CameraFor(WorldCamAt(close));
				CHECK(pending.overview && pending.z == kMin);
				ground.camera = WorldCamAt(close);
				const auto first = ground.CameraFor(overview.camera);
				CHECK(!first.overview && first.z == zoom && first.zx == zoom && first.zy == zoom);
				CHECK(first.cx == (click ? 6000 : 3800) && first.cy == (click ? 4000 : 2500));
				for (double ms : {0.0, 8.0, 16.0, 40.0, 100.0, 350.0}) {
					const auto shown = ground.CameraFor(WorldCamAt(close + Ms(ms)));
					CHECK(shown.z == zoom && shown.cx == first.cx && shown.cy == first.cy);
				}
			}
			// Scrolling and wheel glides still update between two captures of the same view.
			const auto turn = now + Ms(2000);
			WorldCamPan(10, -5, turn);
			CHECK(ground.CameraFor(WorldCamAt(turn)).cx == ground.camera.cx + 10);
			WorldCamZoomAt(kW / 2, kH / 2, zoom == 1 ? 1.25f : 1.0f, turn);
			const auto mid = ground.CameraFor(WorldCamAt(turn + Ms(20)));
			CHECK(mid.z != zoom && mid.z != WorldCamTarget());
		}
	}
}

void MapFitAndPick()
{
	const float bounds[] = {-80, 120, 16272, 11417};
	const float sizes[][2] = {{1600, 766}, {2560, 1306}, {2558, 1226}, {3840, 946}, {5120, 1306}, {1280, 1000}};
	const int64_t now = WorldCamNow();
	for (const auto &size : sizes) {
		const float w = size[0], h = size[1], mx = w / 2, my = 80 + h / 2;
		const float z = WorldCamMapZoom(w, h, bounds[2] - bounds[0], bounds[3] - bounds[1]);
		WorldCamStart(mx, my, w, h, 14860, 10581, z, 4, bounds, now);
		WorldMapVisit visit;
		visit.Open(WorldCamAt(now), z, now);
		WorldCamPan(-1200, 500, now);
		const WorldCamSample s = WorldCamAt(now);
		CHECK(s.overview && s.cx == 8096 && s.cy == 5768.5f);
		CHECK(std::fabs((bounds[2] - bounds[0]) * s.zx - w) < 0.001f);
		CHECK(std::fabs((bounds[3] - bounds[1]) * s.zy - h) < 0.001f);
		float x, y;
		CHECK(!WorldCamToWorld(s, -1, my, x, y));
		CHECK(!WorldCamToWorld(s, w, my, x, y));
		CHECK(!WorldCamToWorld(s, mx, 79, x, y));
		CHECK(!WorldCamToWorld(s, mx, 80 + h, x, y));
		for (float sx : {0.0f, mx - 1, mx, w - 1}) {
			for (float sy : {80.0f, my, 80 + h - 1}) {
				CHECK(WorldCamToWorld(s, sx, sy, x, y));
				CHECK(x >= bounds[0] && x < bounds[2] && y >= bounds[1] && y < bounds[3]);
				CHECK(std::fabs(mx + (x - s.cx) * s.zx - sx) < 0.001f);
				CHECK(std::fabs(my + (y - s.cy) * s.zy - sy) < 0.001f);
			}
		}
		CHECK(visit.Pick(s, mx + (11000 - s.cx) * s.zx, my + (8000 - s.cy) * s.zy, Empty, now) == WorldMapAction::Descend);
		const WorldCamSample ground = WorldCamAt(now);
		CHECK(ground.z == 1 && std::fabs(ground.cx - 11000) < 0.01f && std::fabs(ground.cy - 8000) < 0.01f);
		visit.Open(ground, z, now);
		visit.Back(WorldCamAt(now), now);
		CHECK(WorldCamAt(now).cx == ground.cx && WorldCamAt(now).cy == ground.cy);
		visit.Open(ground, z, now);
		CHECK(visit.Pick(WorldCamAt(now), 0, 80, Empty, now) == WorldMapAction::Descend);
		const WorldCamSample edge = WorldCamAt(now);
		CHECK(edge.cx == bounds[0] + w / 2 && edge.cy == bounds[1] + h / 2);
	}
}

void OrderTargets()
{
	const int64_t now = WorldCamNow();
	WorldCamStop();
	CHECK(!WorldCamPointer(WorldCamAt(now), 100, 100).onMap);
	// The inventory passes the screen point, including the HUD above the map.
	WorldCamStart(800, 530, kW, kH, 8000, 4000, kMin, 4, kBounds, now);
	const auto native = WorldCamPointer(WorldCamAt(now), 1400, 230);
	CHECK(native.onMap && native.x == 8600 && native.y == 3700);
	CHECK(!WorldCamPointer(WorldCamAt(now), 800, 79).onMap);
	CHECK(!WorldCamPointer(WorldCamAt(now), 1600, 530).onMap);
	CHECK(!WorldCamPointer(WorldCamAt(now), 800, 980).onMap);
	WorldCamRestore(8000, 4000, 0.5f, now);
	const auto hover = WorldCamPointer(WorldCamAt(now), 1400, 230);
	CHECK(hover.onMap && hover.x == 9200 && hover.y == 3400);
	// While the 1:1 view catches up, a press must never place a siege machine at its clamped edge.
	CHECK(!hover.InView(7200, 3550, 8800, 4450));
	CHECK(hover.InView(8400, 2950, 10000, 3850));
	CHECK(!hover.InView(7600, 2950, 9200, 3850));
	CHECK(!hover.InView(8400, 2500, 10000, 3400));
	// The native centre can move only 100 pixels to the left here. The target still needs that move.
	WorldCamRestore(1600, 4000, 0.5f, now);
	const auto edge = WorldCamPointer(WorldCamAt(now), 25, 530);
	CHECK(edge.onMap && edge.x == 50 && !edge.InView(100, 3550, 1700, 4450));
	CHECK(edge.InView(0, 3550, 1600, 4450));
	WorldCamRestore(8000, 4000, 2, now);
	const auto drop = WorldCamPointer(WorldCamAt(now), 1401, 231);
	CHECK(drop.onMap && drop.x == 8300 && drop.y == 3850);
	WorldCamRestore(8000, 4000, kMin, now);
	const auto overview = WorldCamPointer(WorldCamAt(now), 1200, 305);
	CHECK(overview.onMap && overview.x == 12000 && overview.y == 2000);
}

// What a spectator gets of it: the centre, the z it goes to, and the rectangle the points of the screen are taken from.
void Watched()
{
	const int64_t now = WorldCamNow();
	WorldCamStop();
	int x = 0, y = 0, zoom = 0, shown[4] = {};
	CHECK(!WorldCamView(now, x, y, zoom) && !WorldCamShown(now, shown));
	Start(8000, 4000, now);
	CHECK(WorldCamView(now, x, y, zoom) && x == 8000 && y == 4000 && zoom == 1000);
	CHECK(WorldCamShown(now, shown) && shown[0] == 7200 && shown[1] == 3550 && shown[2] == 8799 && shown[3] == 4449);
	WorldCamZoomAt(1000, 500, 2.0f, now);
	const auto middle = WorldCamAt(now + Ms(25));
	CHECK(WorldCamView(now + Ms(25), x, y, zoom, WorldCamScale::Follow));
	CHECK(x == std::lround(middle.cx) && y == std::lround(middle.cy));
	CHECK(zoom == std::lround(middle.z * 1000) && zoom > 1000 && zoom < 2000);
	CHECK(WorldCamView(now + Ms(25), x, y, zoom) && zoom == 2000);
	WorldCamRestore(8000, 4000, 0.5f, now);
	CHECK(WorldCamView(now, x, y, zoom) && x == 8000 && y == 4000 && zoom == 500);
	CHECK(WorldCamShown(now, shown) && shown[0] == 6400 && shown[1] == 3100 && shown[2] == 9599 && shown[3] == 4899);
	// At the edge the centre is clamped. The overview shows the complete bounds.
	WorldCamRestore(0, 0, 1, now);
	CHECK(WorldCamView(now, x, y, zoom) && x == 800 && y == 450);
	WorldCamRestore(0, 0, 0.001f, now);
	CHECK(WorldCamView(now, x, y, zoom) && zoom == 100 && x == 8000 && y == 4000);
	CHECK(WorldCamShown(now, shown) && shown[1] == 0 && shown[3] == 7999);
	CHECK(WorldCamView(now, x, y, zoom, WorldCamScale::Follow) && zoom == kWorldCamOverviewZoom);
	for (float local : {0.08f, 0.108f, 0.6f, 0.999f}) {
		const float map = WorldCamFollowTarget(zoom, 1, local);
		CHECK(map == local);
		CHECK(WorldCamFollowTarget(0, map, local) == 1);
		CHECK(WorldCamFollowTarget(1000, map, local) == 1);
		float last = map;
		for (int z = 500; z <= 1000; ++z) {
			const float ground = WorldCamFollowTarget(z, last, local);
			CHECK(!WorldCamWholeMap(ground, local) && ground >= last);
			last = ground;
		}
	}
	WorldCamRestore(8000, 4000, 0.5f, now);
	CHECK(WorldCamView(now, x, y, zoom, WorldCamScale::Follow) && zoom == 500);
	CHECK(WorldCamFollowTarget(0, 1.25f, kMin) == 1.25f);
	WorldCamStart(800, 450, kW, kH, 8000, 4000, 0.6f, 4, kBounds, now, 0.6f);
	CHECK(WorldCamView(now, x, y, zoom, WorldCamScale::Follow) && zoom == kWorldCamOverviewZoom);
}
}

int main()
{
	WheelSpeed();
	HeroAndGroupRecall();
	MapGroupRecall();
	RespawnTimers();
	WholeMap();
	MapUnitClick();
	MapSelection();
	MapDoubleClick();
	MapReturn();
	OverviewFootprint();
	OverviewHeroWheel();
	MapDuringWheel();
	MapFirstFrame();
	MapFitAndPick();
	OrderTargets();
	OutAndBack();
	Anchor();
	NewTurn();
	AtOnce();
	Watched();
	return test::Summary("worldcam");
}
