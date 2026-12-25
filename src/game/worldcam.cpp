// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 THIONG
// Part of Imperivm Liga Steam. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#include "game/worldcam.h"

#define NOMINMAX
#include <windows.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <mutex>

namespace {
// The glide's time constant: some 150 ms to all but arrive, as Tzar's wheel.
const double kGlideSeconds = 0.050;
// Below this the glide has ended: z is within a thousandth of its target, under a pixel at the edge of the view.
const double kSettled = 0.002;
// Steps of the wheel this close in time and, from the first one, in the screen are one turn of it.
const double kTurnSeconds = 0.6;
const float kTurnPixels = 24;
// A step of the wheel at 100 %, and how close to a whole z, as a part of it, is that z. At the slowest a step is 12 %, so it always gets away.
const float kNotch = 1.25f;
const float kSnap = 0.07f;
constexpr float kWheelMin = 0.5f, kWheelMax = 2.0f;

// On small maps leave a gap between the last wheel step and the whole map.
float WheelMinimum(float mapZoom)
{
	return std::clamp(mapZoom * 1.1f, kWheelMin, 1.0f);
}

float ReturnZoom(const WorldCamSample &origin, const WorldCamSample &map)
{
	// A resize during the visit can turn the old ground scale into the new overview scale.
	if (!origin.on) return 1.0f;
	return WorldCamReturnZoom(origin.z, map.z);
}

std::atomic<bool> g_presenterReady{false};

struct Glide {
	bool on = false;
	float mcx = 0, mcy = 0, mw = 0, mh = 0;
	float zMin = 1, zMax = 1;
	float bounds[4] = {};
	float zFrom = 1, zTo = 1;
	float wx = 0, wy = 0;
	float aStartX = 0, aStartY = 0, aEndX = 0, aEndY = 0;
	int64_t start = 0;
	// The turn of the wheel under way: where its first step was on the screen, and the projected point there.
	bool turn = false;
	float turnX = 0, turnY = 0, turnWx = 0, turnWy = 0;
	int64_t turnAt = 0;
};
std::mutex g_lock;
Glide g_glide;
uint64_t g_jump = 0;

int64_t Frequency()
{
	static const int64_t f = [] {
		LARGE_INTEGER q;
		QueryPerformanceFrequency(&q);
		return q.QuadPart > 0 ? q.QuadPart : 1;
	}();
	return f;
}

double Remaining(const Glide &g, int64_t now)
{
	const double dt = static_cast<double>(now - g.start) / static_cast<double>(Frequency());
	if (dt <= 0) return 1.0;
	const double k = std::exp(-dt / kGlideSeconds);
	return k < kSettled ? 0.0 : k;
}

// When the entire axis fits, panning and the previous centre must not shift the map into either margin.
float Keep(float c, float half, float lo, float hi)
{
	const float a = lo + half, b = hi - half;
	return a <= b ? std::clamp(c, a, b) : (lo + hi) * 0.5f;
}

struct Raw {
	float z, cx, cy;
};

// With g_lock held: where the glide is, before the centre is kept in the bounds.
Raw RawLocked(const Glide &g, int64_t now)
{
	const float k = static_cast<float>(Remaining(g, now));
	Raw r;
	r.z = g.zTo + (g.zFrom - g.zTo) * k;
	const float ax = g.aEndX + (g.aStartX - g.aEndX) * k, ay = g.aEndY + (g.aStartY - g.aEndY) * k;
	r.cx = g.wx - (ax - g.mcx) / r.z;
	r.cy = g.wy - (ay - g.mcy) / r.z;
	return r;
}

// With g_lock held.
WorldCamSample SampleLocked(int64_t now)
{
	WorldCamSample s;
	const Glide &g = g_glide;
	if (!g.on) return s;
	const Raw r = RawLocked(g, now);
	s.on = true;
	s.jump = g_jump;
	s.mcx = g.mcx;
	s.mcy = g.mcy;
	s.mw = g.mw;
	s.mh = g.mh;
	std::copy(g.bounds, g.bounds + 4, s.bounds);
	s.z = s.zx = s.zy = r.z;
	s.overview = WorldCamWholeMap(r.z, g.zMin);
	if (s.overview) {
		s.zx = g.mw / (g.bounds[2] - g.bounds[0]);
		s.zy = g.mh / (g.bounds[3] - g.bounds[1]);
		s.cx = (g.bounds[0] + g.bounds[2]) * 0.5f;
		s.cy = (g.bounds[1] + g.bounds[3]) * 0.5f;
	}
	else {
		s.cx = Keep(r.cx, 0.5f * g.mw / r.z, g.bounds[0], g.bounds[2]);
		s.cy = Keep(r.cy, 0.5f * g.mh / r.z, g.bounds[1], g.bounds[3]);
	}
	return s;
}

// With g_lock held: W is moved so the centre now is the kept one, so a pan against the edge leaves nothing to undo.
void SettleLocked(int64_t now)
{
	Glide &g = g_glide;
	const Raw r = RawLocked(g, now);
	const WorldCamSample s = SampleLocked(now);
	g.wx += s.cx - r.cx;
	g.wy += s.cy - r.cy;
}

// With g_lock held: a new glide of the point (wx, wy) from where it is now to (ax, ay), z to zTo.
void GlideLocked(float wx, float wy, float ax, float ay, float zTo, int64_t now)
{
	Glide &g = g_glide;
	const WorldCamSample s = SampleLocked(now);
	g.zFrom = s.z;
	g.zTo = std::clamp(zTo, g.zMin, g.zMax);
	g.wx = wx;
	g.wy = wy;
	g.aStartX = s.mcx + (wx - s.cx) * s.z;
	g.aStartY = s.mcy + (wy - s.cy) * s.z;
	g.aEndX = ax;
	g.aEndY = ay;
	g.start = now;
	g.turn = false;
}

// With g_lock held.
void ZoomLocked(float lx, float ly, float zTo, int64_t now)
{
	Glide &g = g_glide;
	const bool same = g.turn && now - g.turnAt < static_cast<int64_t>(kTurnSeconds * static_cast<double>(Frequency())) &&
		std::fabs(lx - g.turnX) <= kTurnPixels && std::fabs(ly - g.turnY) <= kTurnPixels;
	if (!same) {
		const WorldCamSample s = SampleLocked(now);
		g.turnX = lx;
		g.turnY = ly;
		g.turnWx = s.cx + (lx - s.mcx) / s.zx;
		g.turnWy = s.cy + (ly - s.mcy) / s.zy;
	}
	GlideLocked(g.turnWx, g.turnWy, g.turnX, g.turnY, zTo, now);
	g.turn = true;
	g.turnAt = now;
}
}

void WorldCamSetPresenterReady(bool ready) { g_presenterReady = ready; }
bool WorldCamPresenterReady() { return g_presenterReady; }

int64_t WorldCamNow()
{
	LARGE_INTEGER q;
	QueryPerformanceCounter(&q);
	return q.QuadPart;
}

void WorldCamStart(float mcx, float mcy, float mw, float mh, float cx, float cy, float zMin, float zMax, const float *bounds, int64_t now, float zoom)
{
	std::lock_guard<std::mutex> lock(g_lock);
	Glide g;
	g.on = true;
	g.mcx = mcx;
	g.mcy = mcy;
	g.mw = mw;
	g.mh = mh;
	g.zMin = std::min(zMin, 1.0f);
	g.zMax = std::max(zMax, 1.0f);
	g.zFrom = g.zTo = std::clamp(zoom, g.zMin, g.zMax);
	std::copy(bounds, bounds + 4, g.bounds);
	g.wx = cx;
	g.wy = cy;
	g.aStartX = g.aEndX = mcx;
	g.aStartY = g.aEndY = mcy;
	g.start = now - Frequency();
	g_glide = g;
	++g_jump;
}

void WorldCamRestore(float cx, float cy, float z, int64_t now)
{
	std::lock_guard<std::mutex> lock(g_lock);
	Glide &g = g_glide;
	if (!g.on) return;
	g.turn = false;
	const float next = std::clamp(z, g.zMin, g.zMax);
	if (WorldCamWholeMap(next, g.zMin) != WorldCamWholeMap(g.zTo, g.zMin)) ++g_jump;
	g.zFrom = g.zTo = next;
	g.wx = cx;
	g.wy = cy;
	g.aStartX = g.aEndX = g.mcx;
	g.aStartY = g.aEndY = g.mcy;
	g.start = now - Frequency();
}

void WorldCamSetFrame(float mcx, float mcy, float mw, float mh, float zMin, const float *bounds, int64_t now)
{
	std::lock_guard<std::mutex> lock(g_lock);
	Glide &g = g_glide;
	if (!g.on) return;
	const WorldCamSample s = SampleLocked(now);
	const bool wholeMap = WorldCamWholeMap(g.zTo, g.zMin);
	g.turn = false;
	g.mcx = mcx;
	g.mcy = mcy;
	g.mw = mw;
	g.mh = mh;
	g.zMin = std::min(zMin, 1.0f);
	std::copy(bounds, bounds + 4, g.bounds);
	g.zFrom = g.zTo = wholeMap ? g.zMin : std::clamp(s.z, g.zMin, g.zMax);
	g.wx = s.cx;
	g.wy = s.cy;
	g.aStartX = g.aEndX = mcx;
	g.aStartY = g.aEndY = mcy;
	g.start = now;
}

float WorldCamMapZoom(float viewW, float viewH, float mapW, float mapH)
{
	// Even a map smaller than the view needs a mode distinct from ground level.
	return std::min({0.999f, viewW / mapW, viewH / mapH});
}

bool WorldCamWholeMap(float z, float mapZoom)
{
	return z < 1.0f && z <= mapZoom * 1.01f;
}

float WorldCamReturnZoom(float groundZoom, float mapZoom)
{
	return WorldCamWholeMap(groundZoom, mapZoom) ? WheelMinimum(mapZoom) : groundZoom;
}

float WorldCamFollowTarget(int zoom, float current, float mapZoom)
{
	if (zoom == kWorldCamOverviewZoom) return mapZoom;
	if (!zoom) return WorldCamWholeMap(current, mapZoom) ? 1.0f : current;
	// Keep the entire glide on the ground even if the viewer fits more of the map than the sender.
	return std::max(WheelMinimum(mapZoom), zoom / 1000.0f);
}

bool WorldCamGroundRect(const WorldCamSample &ground, const WorldCamSample &view, float mapZoom, float rect[4], bool heroFocus)
{
	if (!ground.on || ground.overview || ground.z <= 0 || !view.on || view.mw <= 0 || view.mh <= 0) return false;
	const float mapW = view.bounds[2] - view.bounds[0], mapH = view.bounds[3] - view.bounds[1];
	if (mapW <= 0 || mapH <= 0) return false;
	const float z = WorldCamReturnZoom(ground.z, mapZoom);
	const float hw = view.mw * 0.5f / z, hh = view.mh * 0.5f / z;
	const float w = std::min(2 * hw, mapW), h = std::min(2 * hh, mapH);
	// DrawGroundRect needs room for both borders. The first frame still has the ground camera's zx and zy.
	const float shortest = std::min(w * view.mw / mapW, h * view.mh / mapH);
	const float focus = std::clamp(8.0f / shortest, 0.6f, 1.0f);
	const float scale = std::min({focus, 0.15f * mapW / w, 0.15f * mapH / h});
	const float dx = w * scale * 0.5f, dy = h * scale * 0.5f;
	// A hero near an edge must remain inside the marker even if the full ground view cannot centre on him.
	const float cx = Keep(ground.cx, heroFocus ? dx : hw, view.bounds[0], view.bounds[2]);
	const float cy = Keep(ground.cy, heroFocus ? dy : hh, view.bounds[1], view.bounds[3]);
	rect[0] = cx - dx;
	rect[1] = cy - dy;
	rect[2] = cx + dx;
	rect[3] = cy + dy;
	return rect[2] > rect[0] && rect[3] > rect[1];
}

float WorldCamWheelTarget(float from, int steps, int speedPercent, float mapZoom)
{
	if (!steps || WorldCamWholeMap(from, mapZoom)) return from;
	const float low = WheelMinimum(mapZoom);
	if ((steps < 0 && from <= low) || (steps > 0 && from >= kWheelMax)) return from;
	const float z = from * std::pow(kNotch, static_cast<float>(steps) * static_cast<float>(speedPercent) / 100.0f);
	if ((from < 1 && z > 1) || (from > 1 && z < 1)) return 1;
	const float whole = std::round(z);
	return std::clamp(whole >= 1 && std::fabs(z - whole) <= kSnap * z ? whole : z, low, kWheelMax);
}

void WorldCamZoomAt(float lx, float ly, float zTo, int64_t now)
{
	std::lock_guard<std::mutex> lock(g_lock);
	if (g_glide.on) ZoomLocked(lx, ly, zTo, now);
}

void WorldCamZoomNow(float lx, float ly, float zTo, int64_t now)
{
	std::lock_guard<std::mutex> lock(g_lock);
	Glide &g = g_glide;
	if (!g.on) return;
	g.turn = false;
	ZoomLocked(lx, ly, zTo, now);
	g.turn = false;
	g.zFrom = g.zTo;
	g.aStartX = g.aEndX;
	g.aStartY = g.aEndY;
	g.start = now - Frequency();
	SettleLocked(now);
}

void WorldCamGlideTo(float wx, float wy, int64_t now)
{
	std::lock_guard<std::mutex> lock(g_lock);
	Glide &g = g_glide;
	if (!g.on) return;
	GlideLocked(wx, wy, g.mcx, g.mcy, g.zTo, now);
}

void WorldCamJump(float wx, float wy, int64_t now)
{
	std::lock_guard<std::mutex> lock(g_lock);
	Glide &g = g_glide;
	if (!g.on) return;
	// Cycling heroes must not restart a Ctrl + wheel zoom or carry its cursor anchor across the map.
	++g_jump;
	g.turn = false;
	g.wx = wx;
	g.wy = wy;
	g.aStartX = g.aEndX = g.mcx;
	g.aStartY = g.aEndY = g.mcy;
	if (g.zFrom == g.zTo) g.start = now - Frequency();
}

void WorldCamPan(float dx, float dy, int64_t now)
{
	std::lock_guard<std::mutex> lock(g_lock);
	Glide &g = g_glide;
	if (!g.on) return;
	g.turn = false;
	SettleLocked(now);
	g.wx += dx;
	g.wy += dy;
	SettleLocked(now);
}

WorldCamSample WorldCamAt(int64_t now)
{
	std::lock_guard<std::mutex> lock(g_lock);
	return SampleLocked(now);
}

float WorldCamTarget()
{
	std::lock_guard<std::mutex> lock(g_lock);
	return g_glide.on ? g_glide.zTo : 1.0f;
}

bool WorldCamSettled(int64_t now)
{
	std::lock_guard<std::mutex> lock(g_lock);
	return !g_glide.on || Remaining(g_glide, now) == 0.0;
}

void WorldCamStop()
{
	std::lock_guard<std::mutex> lock(g_lock);
	g_glide = Glide();
}

bool WorldCamView(int64_t now, int &x, int &y, int &zoom, WorldCamScale scale)
{
	std::lock_guard<std::mutex> lock(g_lock);
	const WorldCamSample s = SampleLocked(now);
	if (!s.on) return false;
	x = static_cast<int>(std::lround(s.cx));
	y = static_cast<int>(std::lround(s.cy));
	// Pair the centre with the scale visible at this instant, even during a wheel glide.
	if (scale == WorldCamScale::Follow)
		zoom = s.overview ? kWorldCamOverviewZoom : std::max(500, static_cast<int>(std::lround(s.z * 1000)));
	else zoom = std::max(1, static_cast<int>(std::lround(g_glide.zTo * 1000)));
	return true;
}

bool WorldCamShown(int64_t now, int rect[4])
{
	const WorldCamSample s = WorldCamAt(now);
	if (!s.on || s.z <= 0) return false;
	const float hw = 0.5f * s.mw / s.zx, hh = 0.5f * s.mh / s.zy;
	rect[0] = static_cast<int>(std::lround(s.cx - hw));
	rect[1] = static_cast<int>(std::lround(s.cy - hh));
	rect[2] = std::max(rect[0], static_cast<int>(std::lround(s.cx + hw)) - 1);
	rect[3] = std::max(rect[1], static_cast<int>(std::lround(s.cy + hh)) - 1);
	return true;
}

bool WorldCamToWorld(const WorldCamSample &s, float lx, float ly, float &wx, float &wy)
{
	if (s.overview) {
		// Subtract the view origin first so even its first pixel maps exactly to the map edge.
		const float x = lx - (s.mcx - s.mw * 0.5f), y = ly - (s.mcy - s.mh * 0.5f);
		wx = s.bounds[0] + x / s.zx;
		wy = s.bounds[1] + y / s.zy;
		return x >= 0 && y >= 0 && x < s.mw && y < s.mh;
	}
	wx = s.cx + (lx - s.mcx) / s.zx;
	wy = s.cy + (ly - s.mcy) / s.zy;
	return wx >= s.bounds[0] && wy >= s.bounds[1] && wx < s.bounds[2] && wy < s.bounds[3];
}

WorldPointer WorldCamPointer(const WorldCamSample &s, int sx, int sy)
{
	WorldPointer p;
	if (!s.on || s.zx <= 0 || s.zy <= 0) return p;
	p.onMap = WorldCamToWorld(s, static_cast<float>(sx), static_cast<float>(sy), p.wx, p.wy) &&
		sx >= s.mcx - s.mw * 0.5f && sx < s.mcx + s.mw * 0.5f && sy >= s.mcy - s.mh * 0.5f && sy < s.mcy + s.mh * 0.5f;
	p.x = static_cast<int>(std::floor(p.wx));
	p.y = static_cast<int>(std::floor(p.wy));
	return p;
}

void WorldMapVisit::Open(const WorldCamSample &ground, float mapZoom, int64_t now)
{
	CancelClick();
	heroFocus = false;
	origin = ground;
	// Space can interrupt a wheel glide. Keep the centre on screen and the zoom chosen by the last notch.
	origin.z = WorldCamTarget();
	WorldCamRestore(ground.cx, ground.cy, mapZoom, now);
}

bool WorldMapVisit::FocusHero(const WorldCamSample &map, float x, float y)
{
	if (!origin.on || !map.overview || !(x >= map.bounds[0] && x < map.bounds[2] && y >= map.bounds[1] && y < map.bounds[3])) return false;
	CancelClick();
	heroFocus = true;
	origin.cx = x;
	origin.cy = y;
	return true;
}

void WorldMapVisit::Back(const WorldCamSample &map, int64_t now)
{
	const auto &at = origin.on ? origin : map;
	Descend(map, at.cx, at.cy, now);
}

void WorldMapVisit::Descend(const WorldCamSample &map, float wx, float wy, int64_t now)
{
	CancelClick();
	heroFocus = false;
	WorldCamRestore(wx, wy, ReturnZoom(origin, map), now);
	origin = {};
}

void WorldMapVisit::Move(float x, float y)
{
	if (selected && (std::fabs(x - pressX) >= 6 || std::fabs(y - pressY) >= 6)) CancelClick();
}

void WorldMapVisit::Release(float x, float y)
{
	Move(x, y);
	released = selected != 0;
}

WorldMapAction WorldMapVisit::Pick(const WorldCamSample &map, float x, float y, WorldMapTarget (*targetAt)(int, int), int64_t now, bool nativeDouble)
{
	float wx = 0, wy = 0;
	WorldMapTarget hit;
	if (map.overview && WorldCamToWorld(map, x, y, wx, wy)) hit = targetAt(static_cast<int>(std::floor(wx)), static_cast<int>(std::floor(wy)));
	if (!hit.valid) {
		CancelClick();
		return WorldMapAction::Pass;
	}
	if (hit.object) {
		// The desktop can turn a double click into two ordinary presses when the first selection changes the interface.
		Move(x, y);
		const bool same = selected == hit.object && released;
		if (!same || (!nativeDouble && now - pressAt > Frequency() * GetDoubleClickTime() / 1000)) {
			selected = hit.object;
			pressX = x;
			pressY = y;
			pressAt = now;
			released = false;
			return WorldMapAction::Select;
		}
	}
	Descend(map, wx, wy, now);
	return WorldMapAction::Descend;
}
