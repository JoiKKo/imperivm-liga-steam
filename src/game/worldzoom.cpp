// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 THIONG
// Part of Imperivm Liga Steam. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#include "game/worldzoom.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <deque>
#include <memory>
#include <mutex>
#include <new>
#include <vector>

#include "addr/script.h"
#include "addr/state.h"
#include "addr/world.h"
#include "core/config.h"
#include "core/log.h"
#include "core/playout.h"
#include "game/bigmap.h"
#include "game/chat.h"
#include "game/controls.h"
#include "game/gamelayout.h"
#include "game/gamemenu.h"
#include "game/loadcurtain.h"
#include "game/povfog.h"
#include "game/quickicons.h"
#include "game/respawnsites.h"
#include "game/supplyroutes.h"
#include "game/worldcam.h"
#include "game/worldfog.h"
#include "game/worldhooks.h"
#include "game/worldterrain.h"
#include "hooks/displaymode.h"
#include "hooks/gamestate.h"
#include "hooks/selectionguard.h"

namespace {
typedef void(__fastcall *CenterOn_t)(void *view, void *edx, int *pos, int *x);

// CVXVisibleMgr: the view (+0x618) and the bounds of the map (+0x628), inclusive int rectangles of the projected space.
const ptrdiff_t kViewRect = 0x618, kMapBounds = 0x628;
// CWindow: its rectangle (+0x10, inclusive shorts) and its flags (+0x28, 2 while shown).
const ptrdiff_t kWindowRect = 0x10, kWindowFlags = 0x28;
// The background work (the land and the decor) runs at most this often, on the outermost update only.
const double kStepEveryMs = 15;
// The land is drawn whole under the loading curtain, for this long at most; what is left then comes with the updates, this much with each.
const double kLandLoadingMs = 4000, kLandStepMs = 6;
// The scene is read again at most this often; the camera moves over it at the pace of the screen.
const double kSceneEveryMs = 16;
// Units are seen to jump when a scene comes later than this after the one before.
const double kSceneLateMs = 40;
// Reading it takes at most one part in this of the game's thread, as long as that leaves a scene each kSceneAtLeastMs.
const double kSceneShare = 3, kSceneAtLeastMs = 33;
// Spectators can follow a player using the full range of the original continuous zoom.
const float kZMax = 4.0f;
// The wheel is also the middle button, easily pressed while it turns fast: it drags the camera once the mouse has gone this far (in the
// game's pixels) with it down, and not if the wheel turned this recently.
const int kDragFrom = 6;
const double kDragAfterWheelMs = 250;
// The middle button let go sooner than this, where it was pressed, is a click.
const double kClickMs = 500;
// The game's world stays silenced while the presenter drew the world this recently.
const double kSilenceAfterMs = 1000;
// A scene at z = 1 waits this long at most for the pictures of all its objects before the game's world is silenced.
const double kPicturesWaitMs = 3000;
// Below z = 1 the game's view follows the camera when it is a quarter of the view away, at most this often, while the cursor is not over
// the map view; while it is, the game's view follows the world point under the cursor instead, once that point is more than kPointerOff of
// the view from the view's centre and the mouse has been still for kPointerStillMs (at once when the point is out of the view and a button
// is down, goes down or comes up, so the game never takes a press, a box or a drag at a point other than the one under the cursor): each
// time it moves costs the game some milliseconds, a hitch of the mouse if it came along with every sweep of it.
const double kFollowFarEveryMs = 150;
const float kPointerOff = 0.25f;
const double kPointerStillMs = 150;
// After the camera moves under a still cursor, the game is given a move of the mouse where it is (its hover, its box, its cursor and its
// building's ghost follow the world point under the cursor), at most this often.
const double kPointerPostEveryMs = 30;
// Past z = 1 the camera's footprint may stick out of the game's view this much (SetViewRect rounds its left to 4).
const float kFollowSlack = 4;
// The strips of the land at 1:1 are drawn for up to this long in each scene.
const double kNearBudgetMs = 4.0;
// The same when the camera goes from far to z = 1 at once: the land there is wanted in the first frame.
const double kNearJumpBudgetMs = 20.0;
// The supply routes and the respawn timers are read again this often while they show.
const DWORD kMarksEveryMs = 200;
// The routes of what is selected are read again this often.
const DWORD kUnitRoutesEveryMs = 100;
const DWORD kReportEveryMs = 10000;
// The game's mouse messages (CDesktop::HandleMessage 00633d80, CSelectionManager::OnMessage 005ea4e0): 0x101 a move; 0x111 / 0x112 the
// left button down / up (0x113 a double click), 0x121 / 0x122 / 0x123 the right one's, 0x131 / 0x132 the middle one's.
const int kMouseMove = 0x101, kLeftDown = 0x111, kLeftUp = 0x112, kLeftDouble = 0x113;
// The selection manager (CSelectionManager::OnMessage 005ea4e0): +0x54 set while its box is open (BeginBoxSelect to EndBoxSelect).
const ptrdiff_t kManagerBoxOpen = 0x54;

bool MouseMessage(int msg) { return msg == kMouseMove || (msg >= 0x110 && msg < 0x140); }
bool PressMessage(int msg) { return msg >= 0x110 && msg < 0x140 && ((msg & 0xf) == 1 || (msg & 0xf) == 3); }
bool ReleaseMessage(int msg) { return msg >= 0x110 && msg < 0x140 && (msg & 0xf) == 2; }
bool ButtonsDown() { return ((GetAsyncKeyState(VK_LBUTTON) | GetAsyncKeyState(VK_RBUTTON) | GetAsyncKeyState(VK_MBUTTON)) & 0x8000) != 0; }

// The code of this file runs: a draw from the match's shared random generator then is counted.
thread_local int t_ours = 0;
thread_local int t_scroll = 0;
thread_local bool t_recalling = false;
thread_local WorldZoomRecall t_recall;
std::atomic<int> g_randomDraws{0};
struct Ours {
	Ours() { ++t_ours; }
	~Ours() { --t_ours; }
};
std::atomic<DWORD> g_thread{0};

void NoteThread(const char *where)
{
	const DWORD id = GetCurrentThreadId();
	DWORD first = 0;
	if (g_thread.compare_exchange_strong(first, id) || first == id) return;
	static std::atomic<bool> warned{false};
	if (!warned.exchange(true)) LogW("game", "zoom: %s come on thread %lu, not on %lu as the rest", where, id, first);
}

double MsSince(int64_t then, int64_t now)
{
	static const int64_t f = [] {
		LARGE_INTEGER q;
		QueryPerformanceFrequency(&q);
		return q.QuadPart > 0 ? q.QuadPart : 1;
	}();
	return 1000.0 * static_cast<double>(now - then) / static_cast<double>(f);
}

// The native pick needs the game's visuals around the click. A previous hover may still refer to the other side of the map.
WorldMapTarget MapTargetAt(int px, int py)
{
	typedef const void *(__cdecl *SelectableAtPoint_t)(const int *);
	__try {
		const char *selection = *reinterpret_cast<const char **>(addr::kSelectionManager);
		if (!selection || Field<void *>(selection, layout::kManagerArmed) || Field<int>(selection, kManagerBoxOpen)) return {};
		const int point[2] = {px, py};
		const void *object = reinterpret_cast<SelectableAtPoint_t>(addr::kSelectableAtPoint)(point);
		constexpr ptrdiff_t kObjFlags = 0x2c;
		return WorldMapTarget::FromHit(reinterpret_cast<uintptr_t>(object), object ? Field<unsigned>(object, kObjFlags) : 0);
	}
	__except (EXCEPTION_EXECUTE_HANDLER) {
		return {};
	}
}

// The map view, the game's view and the map's bounds, exclusive.
struct Rects {
	RECT map, view, bounds;
};

bool ReadRectsRaw(Rects &r)
{
	__try {
		const char *window = *reinterpret_cast<const char **>(addr::kMapView);
		const char *visible = *reinterpret_cast<const char **>(addr::kVisibleMgr);
		if (!window || !visible || !(Field<unsigned>(window, kWindowFlags) & 2)) return false;
		const short *m = reinterpret_cast<const short *>(window + kWindowRect);
		const int *v = reinterpret_cast<const int *>(visible + kViewRect);
		const int *b = reinterpret_cast<const int *>(visible + kMapBounds);
		r.map = {m[0], m[1], m[2] + 1, m[3] + 1};
		r.view = {v[0], v[1], v[2] + 1, v[3] + 1};
		r.bounds = {b[0], b[1], b[2] + 1, b[3] + 1};
		return true;
	}
	__except (EXCEPTION_EXECUTE_HANDLER) {
		return false;
	}
}

bool ReadRects(Rects &r)
{
	if (!ReadRectsRaw(r)) return false;
	const int mw = r.map.right - r.map.left, mh = r.map.bottom - r.map.top;
	const bool ok = mw > 16 && mh > 16 && r.view.right - r.view.left == mw && r.view.bottom - r.view.top == mh && r.bounds.right - r.bounds.left > mw / 2 &&
		r.bounds.bottom - r.bounds.top > mh / 2;
	if (!ok) {
		static int logged = 0;
		if (logged++ < 4) {
			LogW("game", "zoom: the map view (%ld,%ld-%ld,%ld) and the game's view (%ld,%ld-%ld,%ld, bounds %ld,%ld-%ld,%ld) do not match; no camera",
				r.map.left, r.map.top, r.map.right, r.map.bottom, r.view.left, r.view.top, r.view.right, r.view.bottom, r.bounds.left, r.bounds.top,
				r.bounds.right, r.bounds.bottom);
		}
	}
	return ok;
}

void *Game() { return *reinterpret_cast<void **>(addr::kGame); }
void *GameMap() { return *reinterpret_cast<void **>(addr::kMap); }
bool ViewLocked() { return *reinterpret_cast<const int *>(addr::kViewLocked) != 0; }

// The game's view follows an object of its own (CVXMapView::Render centres on it every frame): the game moves it, not the cursor.
bool ViewFollowsObject()
{
	__try {
		const unsigned short handle = *reinterpret_cast<const unsigned short *>(addr::kViewFollowHandle);
		return handle != 0xffff && reinterpret_cast<void *const *>(addr::kHandleTable)[handle] != nullptr;
	}
	__except (EXCEPTION_EXECUTE_HANDLER) {
		return false;
	}
}

bool Eligible(const char *&why)
{
	why = nullptr;
	if (!WorldCamPresenterReady()) why = "no Direct3D presenter";
	else if (!WorldHooksReady()) why = "the game's world cannot be silenced";
	else if (!Game() || !GameMap()) why = "no match";
	else if (LoadCurtainUp()) why = "loading";
	return !why;
}

int WheelSteps(int &rest, int delta)
{
	if ((rest > 0 && delta < 0) || (rest < 0 && delta > 0)) rest = 0;
	rest += delta;
	const int steps = rest / WHEEL_DELTA;
	rest -= steps * WHEEL_DELTA;
	return steps;
}

// The camera, and what it was started with.
struct Camera {
	bool on = false;
	bool resumingClassic = false;
	void *gameMap = nullptr;
	RECT map = {}, bounds = {};
	float zMin = 1;
	// The game's view as last seen (after our own CenterOn too): a change is the game's.
	RECT lastView = {};
	// The camera glides to a place the game asked for: the game's view does not follow it meanwhile.
	bool external = false;
	int64_t followAt = 0;
	// The last CenterOn asked and the view it gave: not asked again while nothing changes.
	int askX = 0, askY = 0;
	RECT askView = {};
	int wheelRest = 0;
	WorldMapVisit visit;
	bool swallowLeftUp = false, descendedOnPress = false;
	UnitOrderButtons orderButtons;
	UnitOrderClicks orderClicks;
	bool drag = false, dragMoved = false;
	int64_t wheelAt = 0, pressedAt = 0;
	// The world point the game was last given with a mouse message; the game's view still has to come to it (it moved too recently).
	float seenX = 0, seenY = 0;
	bool seen = false, pointerWaits = false;
	int64_t postedAt = 0;
	// Moves posted that the map view has not seen come back (the mouse is held by another window of the game): a few, then no more until
	// the mouse's own comes.
	int unseenPosts = 0;
	int dragX = 0, dragY = 0;
	// Where the mouse was with its last message, and when it last moved.
	int mouseX = 0, mouseY = 0;
	int64_t mouseAt = 0, startedAt = 0;
};
Camera g_cam;
WorldGroupTap g_groupTap;
// The middle button went down on the camera: its release is the camera's too, however the drag ended, or the game would open its big map.
bool g_middleOurs = false;

std::atomic<int64_t> g_drawnAt{0};
std::mutex g_latestLock;
std::shared_ptr<const WorldFrame> g_latest;
// The last scenes, the newest at the end, and when each is shown.
std::deque<std::shared_ptr<const WorldScene>> g_scenes;
Playout g_playout;
const size_t kScenesKept = 12;
uint64_t g_frameSerial = 0;
int64_t g_capturedAt = 0;
// What reading a scene takes lately.
double g_captureMs = 0;
uint64_t g_updates = 0, g_capturedUpdates = 0;
int64_t g_steppedAt = 0;
std::vector<WorldNearRef> g_nearRefs;
// The land the camera shows at 1:1 is all there (or the camera is further out): the game's world may be silenced. Once it is, it stays
// so while the presenter draws.
bool g_landReady = false;
// The supply routes and the respawn timers read last.
std::vector<SupplyRoute> g_routes;
TradeRouteToggle g_tradeRoutes;
std::vector<WorldTimer> g_timers;
DWORD g_routesAt = 0, g_timersAt = 0;
bool g_routesFailed = false, g_timersFailed = false;
// Where what is selected is going, as read last.
std::shared_ptr<const std::vector<UnitRoute>> g_unitRoutes;
DWORD g_unitRoutesAt = 0;
bool g_unitRoutesFailed = false;

void ReadTimers(std::vector<WorldTimer> &timers)
{
	timers.clear();
	const unsigned clock = RespawnClock();
	for (const RespawnMark &m : RespawnMarks()) {
		const unsigned left = RespawnRemaining(m, clock);
		if (!left) continue;
		int x = 0, y = 0;
		MapProject(GameMap(), m.x, m.y, x, y);
		char text[16];
		RespawnTimeText(left, m.approximate, text);
		timers.push_back({static_cast<float>(x), static_cast<float>(y), text});
	}
}

void RefreshSupplyRoutes()
{
	const DWORD now = GetTickCount();
	if (g_routesFailed || (g_routesAt && now - g_routesAt < kMarksEveryMs)) return;
	g_routesAt = now;
	__try {
		WithPovFog([] { ReadSupplyRoutes(g_routes); });
	}
	__except (EXCEPTION_EXECUTE_HANDLER) {
		g_routes.clear();
		g_routesFailed = true;
		LogE("game", "zoom: ERROR reading supply routes, hidden for the rest of this match");
	}
}

void RefreshTimers()
{
	const DWORD now = GetTickCount();
	if (g_timersFailed || (g_timersAt && now - g_timersAt < kMarksEveryMs)) return;
	g_timersAt = now;
	__try {
		ReadTimers(g_timers);
	}
	__except (EXCEPTION_EXECUTE_HANDLER) {
		g_timers.clear();
		g_timersFailed = true;
		LogE("game", "zoom: ERROR reading respawn timers, hidden for the rest of this match");
	}
}

bool ReadUnitRoutesSafely(std::vector<UnitRoute> *routes)
{
	__try {
		WithPovFog([routes] { ReadUnitRoutes(*routes); });
		return true;
	}
	__except (EXCEPTION_EXECUTE_HANDLER) {
		return false;
	}
}

void RefreshUnitRoutes()
{
	const DWORD now = GetTickCount();
	if (g_unitRoutesFailed || (g_unitRoutesAt && now - g_unitRoutesAt < kUnitRoutesEveryMs)) return;
	g_unitRoutesAt = now;
	g_unitRoutes.reset();
	std::vector<UnitRoute> routes;
	if (!ReadUnitRoutesSafely(&routes)) {
		g_unitRoutesFailed = true;
		LogE("game", "zoom: ERROR reading where the selected units go; their routes are not drawn any more");
		return;
	}
	if (!routes.empty()) g_unitRoutes = std::make_shared<const std::vector<UnitRoute>>(std::move(routes));
}

bool g_matchSeen = false;
// The map what is kept of the match was read from.
const void *g_seenMap = nullptr;
// The game made its view of the match again: the camera goes on from here.
struct Resume {
	bool viewAgain = false, camera = false, classic = false;
	RECT nativeView = {};
	WorldMapVisit visit;
	float cx = 0, cy = 0, z = 1;
};
Resume g_resume;
std::atomic<uint64_t> g_matchSerial{0};

struct Timing {
	int centers = 0, captures = 0, failed = 0;
	int64_t centerTicks = 0, centerWorst = 0, captureTicks = 0, captureWorst = 0;
	DWORD since = 0;
	int late = 0;
	double gapWorst = 0;
};
Timing g_timing;

void Report()
{
	Timing &t = g_timing;
	const DWORD now = GetTickCount();
	if (!t.since) t.since = now;
	if (now - t.since < kReportEveryMs) return;
	const auto ms = [](int64_t ticks) { return MsSince(0, ticks); };
	double behind = 0;
	{
		std::lock_guard<std::mutex> lock(g_latestLock);
		behind = g_playout.DelayMs();
	}
	LogD("game", "zoom: in %.1f s, %d scenes (%.2f ms on average, %.2f ms at most, %d not read; %d came over %.0f ms after the one before, %.0f ms at most; shown %.0f ms late), %d CenterOn of the game's view (%.2f ms on average, "
		"%.2f ms at most), %d draws of the shared random generator",
		(now - t.since) / 1000.0, t.captures, t.captures ? ms(t.captureTicks) / t.captures : 0.0, ms(t.captureWorst), t.failed, t.late, kSceneLateMs, t.gapWorst, behind, t.centers,
		t.centers ? ms(t.centerTicks) / t.centers : 0.0, ms(t.centerWorst), g_randomDraws.load());
	t = Timing();
	t.since = now;
}

void Publish(std::shared_ptr<const WorldFrame> frame)
{
	std::lock_guard<std::mutex> lock(g_latestLock);
	const bool switchView = frame && g_latest && !frame->camera.SameView(g_latest->camera);
	g_latest = std::move(frame);
	if (!g_latest || !g_latest->scene) {
		g_scenes.clear();
		g_playout.Clear();
		return;
	}
	const std::shared_ptr<const WorldScene> &scene = g_latest->scene;
	if (!switchView && !g_scenes.empty() && g_scenes.back() == scene) return;
	if (!g_scenes.empty() && (switchView || scene->lostSight || scene->tick < g_scenes.back()->tick || scene->epoch != g_scenes.back()->epoch ||
		scene->fogEpoch != g_scenes.back()->fogEpoch)) {
		g_scenes.clear();
		g_playout.Clear();
	}
	g_scenes.push_back(scene);
	if (g_scenes.size() > kScenesKept) g_scenes.pop_front();
	g_playout.Add(MsSince(0, scene->at), scene->tick);
}

// The game's view moved to (x, y) through its own CenterOn. False when it could not be.
bool CenterOn(int x, int y)
{
	void *view = *reinterpret_cast<void **>(addr::kVisibleMgr);
	if (!view) return false;
	int pos[2] = {x, y};
	const int64_t t0 = WorldCamNow();
	bool ok = true;
	__try {
		reinterpret_cast<CenterOn_t>(addr::kCenterOn)(view, nullptr, pos, nullptr);
	}
	__except (EXCEPTION_EXECUTE_HANDLER) {
		ok = false;
	}
	const int64_t ticks = WorldCamNow() - t0;
	g_timing.centers++;
	g_timing.centerTicks += ticks;
	g_timing.centerWorst = std::max(g_timing.centerWorst, ticks);
	if (!ok) LogE("game", "zoom: CenterOn(%d, %d) faulted", x, y);
	return ok;
}

// The game's view to the camera's place.
void MoveView(float x, float y, int64_t now)
{
	const int ax = static_cast<int>(std::lround(x)), ay = static_cast<int>(std::lround(y));
	Rects r;
	if (ax == g_cam.askX && ay == g_cam.askY && ReadRectsRaw(r) && EqualRect(&r.view, &g_cam.askView)) return;
	g_cam.followAt = now;
	if (!CenterOn(ax, ay) || !ReadRectsRaw(r)) return;
	g_cam.askX = ax;
	g_cam.askY = ay;
	g_cam.askView = r.view;
	g_cam.lastView = r.view;
}

float ZMin(const Rects &r)
{
	const float mw = static_cast<float>(r.map.right - r.map.left), mh = static_cast<float>(r.map.bottom - r.map.top);
	const float bw = static_cast<float>(r.bounds.right - r.bounds.left), bh = static_cast<float>(r.bounds.bottom - r.bounds.top);
	return WorldCamMapZoom(mw, mh, bw, bh);
}

void BoundsOf(const Rects &r, float out[4])
{
	out[0] = static_cast<float>(r.bounds.left);
	out[1] = static_cast<float>(r.bounds.top);
	out[2] = static_cast<float>(r.bounds.right);
	out[3] = static_cast<float>(r.bounds.bottom);
}

void Capture(bool now, float toZ = 0);

bool Start()
{
	Rects r;
	if (!ReadRects(r)) return false;
	const float mw = static_cast<float>(r.map.right - r.map.left), mh = static_cast<float>(r.map.bottom - r.map.top);
	const float mcx = (r.map.left + r.map.right) * 0.5f, mcy = (r.map.top + r.map.bottom) * 0.5f;
	float cx = (r.view.left + r.view.right) * 0.5f, cy = (r.view.top + r.view.bottom) * 0.5f;
	float bounds[4];
	BoundsOf(r, bounds);
	g_cam = Camera();
	g_groupTap = {};
	g_landReady = false;
	g_cam.on = true;
	g_cam.gameMap = GameMap();
	g_cam.map = r.map;
	g_cam.bounds = r.bounds;
	g_cam.zMin = ZMin(r);
	g_cam.lastView = r.view;
	g_cam.startedAt = WorldCamNow();
	float zoom = 1;
	if (g_resume.camera) {
		g_cam.visit = g_resume.visit;
		g_cam.resumingClassic = g_resume.classic;
		// In the classic map the game moves its own view on a click. With no move, keep even a subpixel centre near an edge.
		const bool moved = g_resume.classic && !EqualRect(&r.view, &g_resume.nativeView);
		zoom = g_resume.classic ? WorldCamReturnZoom(g_resume.z, g_cam.zMin) : g_resume.z;
		if (!moved) {
			cx = g_resume.cx;
			cy = g_resume.cy;
		}
		g_resume.classic = false;
	}
	g_resume.camera = false;
	WorldCamStart(mcx, mcy, mw, mh, cx, cy, g_cam.zMin, kZMax, bounds, g_cam.startedAt, zoom);
	const WorldCamSample s = WorldCamAt(WorldCamNow());
	LogI("game", "zoom: camera on at z %.3f, centre %.0f,%.0f (map view %ld,%ld-%ld,%ld, bounds %ld,%ld-%ld,%ld, z from %.3f to %.0f)", s.z, s.cx, s.cy, r.map.left,
		r.map.top, r.map.right, r.map.bottom, r.bounds.left, r.bounds.top, r.bounds.right, r.bounds.bottom, g_cam.zMin, kZMax);
	Capture(true, g_cam.resumingClassic ? s.z : 0);
	return true;
}

void Stop(const char *why)
{
	if (!g_cam.on) return;
	const WorldCamSample s = WorldCamAt(WorldCamNow());
	LogI("game", "zoom: camera off (%s) at z %.3f, centre %.0f,%.0f, %d draws of the shared random generator", why, s.z, s.cx, s.cy, g_randomDraws.load());
	g_tradeRoutes.Cancel();
	WorldCamStop();
	g_cam = Camera();
	WorldSilenceSet(false);
	Publish(nullptr);
}

// What is known of the match is dropped when it ends or another one loads.
void ForgetMatch(const char *why)
{
	Stop(why);
	g_resume = Resume();
	g_seenMap = nullptr;
	WorldTerrainForget();
	WorldFogForget();
	g_tradeRoutes = {};
	g_routes.clear();
	g_timers.clear();
	g_routesAt = g_timersAt = 0;
	g_routesFailed = g_timersFailed = false;
	g_unitRoutes.reset();
	g_unitRoutesAt = 0;
	WorldObjectsForget();
	if (g_matchSeen) {
		g_matchSeen = false;
		++g_matchSerial;
	}
}

bool CursorOverMap(int &x, int &y);

// The game's view and the camera, one behind the other: a move of the game's own that is not a CenterOn (WorldZoomNoteCenterOn takes those)
// moves the camera as much, or to it when it is far; else the game's view is brought to the camera when it shows what the game's view does not (below z = 1 only while the cursor is not over
// the map view: there the view follows the cursor, BringViewToPointer).
void Follow(int64_t now)
{
	Rects r;
	if (!ReadRects(r)) {
		Stop("the map view is gone");
		return;
	}
	if (!EqualRect(&r.map, &g_cam.map) || !EqualRect(&r.bounds, &g_cam.bounds)) {
		g_cam.visit.CancelClick();
		float bounds[4];
		BoundsOf(r, bounds);
		g_cam.map = r.map;
		g_cam.bounds = r.bounds;
		g_cam.zMin = ZMin(r);
		WorldCamSetFrame((r.map.left + r.map.right) * 0.5f, (r.map.top + r.map.bottom) * 0.5f, static_cast<float>(r.map.right - r.map.left),
			static_cast<float>(r.map.bottom - r.map.top), g_cam.zMin, bounds, now);
		LogI("game", "zoom: the map view is now %ld,%ld-%ld,%ld (bounds %ld,%ld-%ld,%ld)", r.map.left, r.map.top, r.map.right, r.map.bottom, r.bounds.left,
			r.bounds.top, r.bounds.right, r.bounds.bottom);
	}
	const float vw = static_cast<float>(r.view.right - r.view.left), vh = static_cast<float>(r.view.bottom - r.view.top);
	const float vcx = (r.view.left + r.view.right) * 0.5f, vcy = (r.view.top + r.view.bottom) * 0.5f;
	if (!EqualRect(&r.view, &g_cam.lastView)) {
		const float dx = vcx - (g_cam.lastView.left + g_cam.lastView.right) * 0.5f, dy = vcy - (g_cam.lastView.top + g_cam.lastView.bottom) * 0.5f;
		g_cam.lastView = r.view;
		if (std::fabs(dx) < vw / 2 && std::fabs(dy) < vh / 2) {
			WorldCamPan(dx, dy, now);
		}
		else {
			WorldCamGlideTo(vcx, vcy, now);
			g_cam.external = true;
		}
		return;
	}
	if (ViewLocked() || ViewFollowsObject()) return;
	if (g_cam.external && !WorldCamSettled(now)) return;
	g_cam.external = false;
	const WorldCamSample s = WorldCamAt(now);
	bool need = false;
	if (s.z >= 0.999f) {
		const float hw = 0.5f * s.mw / s.zx, hh = 0.5f * s.mh / s.zy;
		need = s.cx - hw < r.view.left - kFollowSlack || s.cx + hw > r.view.right + kFollowSlack || s.cy - hh < r.view.top - kFollowSlack ||
			s.cy + hh > r.view.bottom + kFollowSlack;
	}
	else {
		int x = 0, y = 0;
		need = !CursorOverMap(x, y) && (std::fabs(s.cx - vcx) > vw / 4 || std::fabs(s.cy - vcy) > vh / 4) &&
			MsSince(g_cam.followAt, now) >= kFollowFarEveryMs;
	}
	if (need) MoveView(s.cx, s.cy, now);
}

// The centre the game's view needs to show (wx, wy): the point, or as near it as the map's bounds let the view go (as the game's own
// SetViewRect keeps the view in them), so a point by the edge does not move the view again and again.
void ViewCentreFor(const Rects &r, float wx, float wy, float &cx, float &cy)
{
	const auto axis = [](float p, float lo, float hi, float half) {
		const float a = lo + half, b = hi - half;
		return a > b ? (lo + hi) * 0.5f : std::min(std::max(p, a), b);
	};
	cx = axis(wx, static_cast<float>(r.bounds.left), static_cast<float>(r.bounds.right), (r.view.right - r.view.left) * 0.5f);
	cy = axis(wy, static_cast<float>(r.bounds.top), static_cast<float>(r.bounds.bottom), (r.view.bottom - r.view.top) * 0.5f);
}

// At low zoom the native view follows the pointer. Only ordinary hover can wait for it to settle. Near the edge of the
// map even a small shift of the bounded view centre can uncover the intended target.
void BringViewToPointer(const WorldCamSample &s, const WorldPointer &p, bool exact, int64_t now, Rects &r)
{
	g_cam.pointerWaits = false;
	const bool followCamera = s.z >= 0.999f;
	if ((exact || followCamera) && p.InView(r.view.left, r.view.top, r.view.right, r.view.bottom)) return;
	float cx = 0, cy = 0;
	ViewCentreFor(r, followCamera ? s.cx : p.wx, followCamera ? s.cy : p.wy, cx, cy);
	if (!exact && !followCamera) {
		const float vw = static_cast<float>(r.view.right - r.view.left), vh = static_cast<float>(r.view.bottom - r.view.top);
		const float vcx = (r.view.left + r.view.right) * 0.5f, vcy = (r.view.top + r.view.bottom) * 0.5f;
		if (std::fabs(cx - vcx) <= vw * kPointerOff && std::fabs(cy - vcy) <= vh * kPointerOff) return;
		if (MsSince(g_cam.mouseAt, now) < kPointerStillMs || MsSince(g_cam.followAt, now) < kPointerStillMs) {
			g_cam.pointerWaits = true;
			return;
		}
	}
	MoveView(cx, cy, now);
	ReadRectsRaw(r);
}

// The camera moved under a still cursor (the wheel, a scroll, a glide), or the game's view still has to come to it: the game is given a
// move of the mouse where it is, through the window as the mouse's own, so what it shows under the cursor is of the world point there.
void PostPointerMove(int64_t now)
{
	int x = 0, y = 0, cx = 0, cy = 0;
	if (ViewLocked() || g_cam.drag || !CursorOverMap(x, y)) return;
	if (g_cam.unseenPosts >= 3 || (g_cam.postedAt && MsSince(g_cam.postedAt, now) < kPointerPostEveryMs)) return;
	const WorldCamSample s = WorldCamAt(now);
	float wx = 0, wy = 0;
	WorldCamToWorld(s, static_cast<float>(x), static_cast<float>(y), wx, wy);
	const bool moved = !g_cam.seen || std::fabs(wx - g_cam.seenX) >= 0.5f || std::fabs(wy - g_cam.seenY) >= 0.5f;
	const bool waits = g_cam.pointerWaits && MsSince(g_cam.mouseAt, now) >= kPointerStillMs && MsSince(g_cam.followAt, now) >= kPointerStillMs;
	if (!moved && !waits) return;
	HWND hwnd = DisplayGameWindow();
	if (!hwnd || !DisplayGameCursorClient(cx, cy)) return;
	WPARAM keys = 0;
	if (GetAsyncKeyState(VK_LBUTTON) & 0x8000) keys |= MK_LBUTTON;
	if (GetAsyncKeyState(VK_RBUTTON) & 0x8000) keys |= MK_RBUTTON;
	if (GetAsyncKeyState(VK_SHIFT) & 0x8000) keys |= MK_SHIFT;
	if (GetAsyncKeyState(VK_CONTROL) & 0x8000) keys |= MK_CONTROL;
	if (!PostMessageA(hwnd, WM_MOUSEMOVE, keys, MAKELPARAM(cx, cy))) return;
	g_cam.postedAt = now;
	g_cam.unseenPosts++;
}

// The background work of the world: its land, what the player has explored and the decor, from the start of the match, near the camera
// first.
void StepBackground(double landMs)
{
	if (!WorldCamPresenterReady() || !Game() || !GameMap()) return;
	const int64_t now = WorldCamNow();
	if (g_steppedAt && MsSince(g_steppedAt, now) < kStepEveryMs) return;
	g_steppedAt = now;
	Rects r;
	if (!ReadRectsRaw(r)) return;
	g_matchSeen = true;
	g_seenMap = GameMap();
	float cx = (r.view.left + r.view.right) * 0.5f, cy = (r.view.top + r.view.bottom) * 0.5f;
	if (g_cam.on) {
		const WorldCamSample s = WorldCamAt(now);
		cx = s.cx;
		cy = s.cy;
	}
	const int bounds[4] = {r.bounds.left, r.bounds.top, r.bounds.right, r.bounds.bottom};
	WorldTerrainStep(bounds, cx, cy, landMs);
	WorldObjectsStep();
}

// The scene the camera may show before the next one: what it shows now, or at the z it glides to if that is further out, and half as
// much again around it; and the land at 1:1 of what it shows when z is near 1 or past it. With `now` (the camera was moved by hand) even
// without an update of the match, but never more often than kSceneEveryMs.
//
// With `toZ` the camera has jumped to that z: the scene is read for it at once.
void Capture(bool now, float toZ)
{
	if (!g_cam.on) return;
	const int64_t t0 = WorldCamNow();
	const double every = std::clamp(kSceneShare * g_captureMs, kSceneEveryMs, kSceneAtLeastMs);
	if (toZ <= 0 && ((!now && g_capturedUpdates == g_updates) || (g_capturedAt && MsSince(g_capturedAt, t0) < every))) return;
	const WorldCamSample s = WorldCamAt(t0);
	const float target = toZ > 0 ? toZ : WorldCamTarget();
	const float z = std::max(0.01f, std::min(s.z, target));
	const bool whole = WorldCamWholeMap(z, g_cam.zMin);
	const float hw = 0.75f * s.mw / z, hh = 0.75f * s.mh / z;
	float view[4] = {s.cx - hw, s.cy - hh, s.cx + hw, s.cy + hh};
	if (toZ > 0 && WorldCamWholeMap(toZ, g_cam.zMin)) {
		view[0] = static_cast<float>(g_cam.bounds.left);
		view[1] = static_cast<float>(g_cam.bounds.top);
		view[2] = static_cast<float>(g_cam.bounds.right);
		view[3] = static_cast<float>(g_cam.bounds.bottom);
	}
	std::shared_ptr<const WorldScene> scene;
	try {
		const bool overview = z < kWorldMarkersFromZ || whole;
		scene = WorldObjectsCapture(view, overview ? g_cam.zMin : 0, GetConfig().ownerOutlines, {s, whole, z});
	}
	catch (const std::bad_alloc &) {
		static int logged = 0;
		if (logged++ < 4) LogE("game", "zoom: no memory for the objects");
	}
	std::shared_ptr<WorldFrame> frame;
	try {
		if (scene && (!WorldFogShaded() || scene->explored)) frame = std::make_shared<WorldFrame>();
	}
	catch (const std::bad_alloc &) {
		frame.reset();
	}
	if (!frame) {
		// A failed capture cannot certify the visibility of the last scene.
		g_timing.failed++;
		g_landReady = false;
		g_cam.resumingClassic = false;
		g_drawnAt = 0;
		WorldSilenceSet(false);
		Publish(nullptr);
		return;
	}
	frame->serial = ++g_frameSerial;
	frame->map = g_cam.map;
	frame->camera = s;
	if (whole) {
		frame->showGroundRect = g_cam.visit.GroundRect(s, g_cam.zMin, frame->groundRect);
	}
	frame->scene = scene;
	frame->water = WorldTerrainWaterNow();
	frame->fogShaded = WorldFogShaded();
	if (z < kWorldMarksFromZ) {
		RefreshSupplyRoutes();
		if (g_tradeRoutes.visible) frame->routes = g_routes;
	}
	if (WorldTimersVisible(z, whole)) {
		RefreshTimers();
		frame->timers = g_timers;
	}
	if (whole && !GameDialogOpen()) {
		// Hover, selection and the first traversal can all change between two supply-route updates.
		int mx = 0, my = 0;
		const bool overMap = CursorOverMap(mx, my);
		AppendCaveRoutes(frame->routes, s, overMap, mx, my);
	}
	if constexpr (kShowUnitRoutes) {
		RefreshUnitRoutes();
		frame->unitRoutes = g_unitRoutes;
	}
	else if (!g_cam.orderClicks.points.empty()) {
		g_cam.orderClicks.Update((GetKeyState(VK_SHIFT) & 0x8000) != 0, GetTickCount());
		frame->orderClicks = g_cam.orderClicks;
	}
	bool ready = true;
	if (std::max(s.z, target) >= kWorldNearFromZ) {
		const float nz = std::max(kWorldNearFromZ, z);
		const float nw = 0.6f * s.mw / nz, nh = 0.6f * s.mh / nz;
		const float around[4] = {s.cx - nw, s.cy - nh, s.cx + nw, s.cy + nh};
		const bool whole = WorldTerrainNear(around, frame->serial, toZ > 0 ? kNearJumpBudgetMs : kNearBudgetMs, g_nearRefs);
		if (s.z >= kWorldNearFromZ) ready = whole;
		for (const WorldNearRef &n : g_nearRefs) {
			WorldLandStrip t;
			t.x = n.x;
			t.y = n.y;
			t.w = static_cast<float>(kWorldNearW);
			t.h = static_cast<float>(kWorldNearH);
			t.slot = static_cast<float>(n.slot);
			frame->land.push_back(t);
		}
	}
	const bool pictures = (scene && !scene->missing) || MsSince(g_cam.startedAt, t0) > kPicturesWaitMs;
	g_landReady = ready && pictures;
	Publish(std::move(frame));
	if (g_capturedAt) {
		const double gap = MsSince(g_capturedAt, t0);
		g_timing.gapWorst = std::max(g_timing.gapWorst, gap);
		if (gap > kSceneLateMs) g_timing.late++;
	}
	g_capturedAt = t0;
	g_capturedUpdates = g_updates;
	const int64_t ticks = WorldCamNow() - t0;
	g_captureMs += (MsSince(0, ticks) - g_captureMs) * 0.1;
	g_timing.captures++;
	g_timing.captureTicks += ticks;
	g_timing.captureWorst = std::max(g_timing.captureWorst, ticks);
}

bool InsideMap(int x, int y) { return x >= g_cam.map.left && x < g_cam.map.right && y >= g_cam.map.top && y < g_cam.map.bottom; }

// The cursor (in the game's logical pixels) is over the map view itself, not over the interface on it nor under a menu of the game.
bool CursorOverMap(int &x, int &y)
{
	return DisplayGameCursor(x, y) && InsideMap(x, y) && GameMapWindowAt(x, y) && !GameDialogOpen();
}

bool Wheel(WPARAM wp)
{
	int x = 0, y = 0;
	// Without Ctrl the game cycles heroes.
	if ((GET_KEYSTATE_WPARAM(wp) & (MK_CONTROL | MK_SHIFT)) != MK_CONTROL || !g_cam.on || !CursorOverMap(x, y)) {
		g_cam.wheelRest = 0;
		return false;
	}
	const float from = WorldCamTarget();
	if (ViewLocked() || !WorldSilenceOn() || WorldCamWholeMap(from, g_cam.zMin)) {
		g_cam.wheelRest = 0;
		return true;
	}
	const int steps = WheelSteps(g_cam.wheelRest, GET_WHEEL_DELTA_WPARAM(wp));
	if (!steps) return true;
	const int64_t now = WorldCamNow();
	g_cam.wheelAt = now;
	const float target = WorldCamWheelTarget(from, steps, GetConfig().zoomSpeed, g_cam.zMin);
	if (target == from) return true;
	WorldCamZoomAt(static_cast<float>(x), static_cast<float>(y), target, now);
	Capture(true);
	return true;
}
}

void WorldZoomRouteInput(UINT msg, WPARAM wp, LPARAM lp, bool handled)
{
	if (!g_cam.on) return;
	bool allowed = !handled;
	if (allowed && (wp == VK_MENU || wp == VK_LMENU || wp == VK_RMENU) && msg < WM_MOUSEFIRST) {
		allowed = ControlsMapHasFocus() && !GameDialogOpen();
		for (int key : {VK_CONTROL, VK_SHIFT, VK_LWIN, VK_RWIN, VK_LBUTTON, VK_RBUTTON, VK_MBUTTON, VK_XBUTTON1, VK_XBUTTON2})
			if (GetKeyState(key) & 0x8000) allowed = false;
	}
	if (g_tradeRoutes.Input(msg, wp, lp, allowed)) {
		Ours ours;
		Capture(true);
	}
}

bool WorldZoomHandleMouse(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
	Ours ours;
	NoteThread("the window's mouse messages");
	if (msg == WM_MOUSEWHEEL || msg == WM_MBUTTONDOWN || msg == WM_MBUTTONDBLCLK || msg == WM_RBUTTONDOWN || msg == WM_RBUTTONDBLCLK)
		g_cam.visit.CancelClick();
	if (msg == WM_MOUSEWHEEL) return Wheel(wp);
	const int x = static_cast<short>(LOWORD(lp)), y = static_cast<short>(HIWORD(lp));
	switch (msg) {
	case WM_LBUTTONDOWN:
	case WM_LBUTTONDBLCLK:
		g_cam.orderButtons.shiftLeft = (wp & MK_SHIFT) != 0;
		return false;
	case WM_RBUTTONDOWN:
	case WM_RBUTTONDBLCLK:
		g_cam.orderButtons.shiftRight = (wp & MK_SHIFT) != 0;
		return false;
	case WM_MBUTTONDOWN:
	case WM_MBUTTONDBLCLK:
		// Dragged, the middle button moves the camera; a click of it is seen when it is let go. The game never sees it.
		if (!g_cam.on || !InsideMap(x, y) || !GameMapWindowAt(x, y) || ViewLocked()) return false;
		g_middleOurs = true;
		g_cam.drag = true;
		g_cam.dragMoved = false;
		g_cam.dragX = x;
		g_cam.dragY = y;
		g_cam.pressedAt = WorldCamNow();
		return true;
	case WM_MBUTTONUP: {
		const bool click = g_cam.drag && !g_cam.dragMoved && g_cam.on;
		g_cam.drag = false;
		if (!g_middleOurs) return false;
		g_middleOurs = false;
		const int64_t now = WorldCamNow();
		// Pressed by accident while it turned, or held and thought better of.
		if (!click || ViewLocked() || MsSince(g_cam.pressedAt, now) > kClickMs || (g_cam.wheelAt && MsSince(g_cam.wheelAt, g_cam.pressedAt) < kDragAfterWheelMs)) return true;
		if (ControlsMouseBound(VK_MBUTTON)) {
			--t_ours;
			DisplayForwardMessage(hwnd, WM_KEYDOWN, VK_MBUTTON, 1);
			DisplayForwardMessage(hwnd, WM_KEYUP, VK_MBUTTON, static_cast<LPARAM>(0xC0000001));
			++t_ours;
		}
		else if (!WorldZoomTakeBigMap()) ShowClassicBigMap();
		return true;
	}
	case WM_MOUSEMOVE:
		if (!g_cam.drag) return false;
		if (!(wp & MK_MBUTTON) || !g_cam.on) {
			g_cam.drag = false;
			return false;
		}
		{
			const int64_t now = WorldCamNow();
			if (g_cam.wheelAt && MsSince(g_cam.wheelAt, now) < kDragAfterWheelMs) {
				g_cam.dragMoved = false;
				g_cam.dragX = x;
				g_cam.dragY = y;
			}
			else if (g_cam.dragMoved || std::abs(x - g_cam.dragX) >= kDragFrom || std::abs(y - g_cam.dragY) >= kDragFrom) {
				const WorldCamSample s = WorldCamAt(now);
				const float z = s.z > 0 ? s.z : 1.0f;
				if (g_cam.dragMoved) WorldCamPan(-(x - g_cam.dragX) / z, -(y - g_cam.dragY) / z, now);
				g_cam.dragMoved = true;
				g_cam.dragX = x;
				g_cam.dragY = y;
				Capture(true);
			}
		}
		// The game is given the move without the button it never saw go down.
		--t_ours;
		DisplayForwardMessage(hwnd, msg, wp & ~static_cast<WPARAM>(MK_MBUTTON), lp);
		++t_ours;
		return true;
	default:
		return false;
	}
}

void WorldZoomButtonsLost()
{
	g_tradeRoutes.Cancel();
	g_cam.visit.CancelClick();
	g_cam.drag = false;
	g_cam.wheelRest = 0;
	g_cam.swallowLeftUp = g_cam.descendedOnPress = false;
	g_cam.orderButtons = {};
	g_cam.orderClicks.Update(false, GetTickCount());
}

void WorldZoomMatchLoaded()
{
	Ours ours;
	// Keep the game thread available for the first native packets while terrain continues in WorldZoomGameTick.
	StepBackground(g_resume.viewAgain || GameIsMultiplayer() ? kLandStepMs : kLandLoadingMs);
}

void WorldZoomViewAgain()
{
	Ours ours;
	g_resume.viewAgain = true;
	if (g_cam.on) {
		const WorldCamSample s = WorldCamAt(WorldCamNow());
		g_resume.camera = true;
		g_resume.visit = g_cam.visit;
		g_resume.visit.CancelClick();
		g_resume.cx = s.cx;
		g_resume.cy = s.cy;
		// Restore clamps zero to the whole map's scale at the new resolution.
		const float target = WorldCamTarget();
		g_resume.z = WorldCamWholeMap(target, g_cam.zMin) ? 0.0f : target;
	}
	WorldSilenceDrop();
	Stop("the game makes its view again");
}

void WorldZoomMapGone(const void *map)
{
	Ours ours;
	if (map && map == g_seenMap) ForgetMatch("its map is gone");
}

void WorldZoomMatchOver()
{
	Ours ours;
	WorldSilenceDrop();
	ForgetMatch("the match ended");
}

void WorldZoomGameTick(bool outermost, bool recovering)
{
	Ours ours;
	NoteThread("the game's updates");
	g_updates++;
	if (!Game()) ForgetMatch("the match ended");
	if (!outermost) return;
	const char *why = nullptr;
	const bool ok = Eligible(why);
	if (g_cam.on && !ok) Stop(why);
	else if (g_cam.on && GameMap() != g_cam.gameMap) ForgetMatch("another map");
	if (!g_cam.on && ok && !BigMapShown()) Start();
	if (!LoadCurtainUp()) StepBackground(recovering ? 1.0 : kLandStepMs);
	if (g_cam.on) {
		const int64_t now = WorldCamNow();
		Follow(now);
		const int64_t drawn = g_drawnAt.load();
		const bool drawing = drawn != 0 && MsSince(drawn, now) < kSilenceAfterMs;
		// The classic map paused a working presenter. Avoid a native 1:1 frame while it acknowledges the new scene.
		if (g_cam.resumingClassic && MsSince(g_cam.startedAt, now) >= kSilenceAfterMs) g_cam.resumingClassic = false;
		const bool resume = g_cam.resumingClassic && (g_landReady || WorldTerrainWhole());
		if (g_cam.on) WorldSilenceSet(resume || (drawing && (WorldSilenceOn() || g_landReady)));
		if (drawn >= g_cam.startedAt) g_cam.resumingClassic = false;
		Capture(false);
		if (g_cam.on) PostPointerMove(now);
	}
	WorldSelectionBoxRead();
	Report();
}

bool WorldZoomCameraOn()
{
	return g_cam.on;
}

static void ResumeGround(int64_t now)
{
	const WorldCamSample ground = WorldCamAt(now);
	g_cam.external = false;
	g_cam.wheelRest = 0;
	g_cam.seen = g_cam.pointerWaits = false;
	if (!ViewLocked()) MoveView(ground.cx, ground.cy, now);
	Capture(true, ground.z);
}

bool WorldZoomItemPoint(int sx, int sy, int point[2])
{
	if (!g_cam.on || !WorldSilenceOn() || ViewLocked()) return false;
	Ours ours;
	const int64_t now = WorldCamNow();
	const WorldCamSample s = WorldCamAt(now);
	const WorldPointer p = WorldCamPointer(s, sx, sy);
	Rects r;
	if (!p.onMap || !ReadRectsRaw(r)) return false;
	// The recipient needs a native visual even on the first drop, before the pointer has settled.
	if (!ViewFollowsObject()) BringViewToPointer(s, p, true, now, r);
	point[0] = p.x;
	point[1] = p.y;
	return true;
}

WorldMouseAction WorldZoomMousePoint(int &msg, int sx, int sy, short local[2], bool placing)
{
	if (!g_cam.on) return WorldMouseAction::Pass;
	const bool queued = g_cam.orderButtons.TakeShift(msg);
	if (msg == kLeftUp && g_cam.swallowLeftUp) {
		g_cam.swallowLeftUp = false;
		g_cam.visit.Release(static_cast<float>(sx), static_cast<float>(sy));
		return WorldMouseAction::Consume;
	}
	WorldMouseAction result = WorldMouseAction::Pass;
	Ours ours;
	const int64_t now = WorldCamNow();
	const WorldCamSample s = WorldCamAt(now);
	const WorldPointer p = WorldCamPointer(s, sx, sy);
	const bool leftPress = msg == kLeftDown || msg == kLeftDouble;
	// The second half of a map double click may arrive after the camera is already on the ground.
	const bool trailingDouble = msg == kLeftDouble && g_cam.descendedOnPress && !s.overview;
	if (leftPress) g_cam.swallowLeftUp = g_cam.descendedOnPress = false;
	Rects r;
	const auto consumePress = [] {
		g_cam.visit.CancelClick();
		g_cam.swallowLeftUp = true;
		return WorldMouseAction::Consume;
	};
	const bool mapPress = s.overview && leftPress;
	const bool placePress = placing && leftPress;
	if (trailingDouble || (mapPress && !WorldSilenceOn()) || ((mapPress || placePress) && (ViewLocked() || g_cam.drag || !p.onMap))) return consumePress();
	if (!ReadRectsRaw(r)) return mapPress || placePress ? consumePress() : WorldMouseAction::Pass;
	if (placePress) msg = kLeftDown;
	if (PressMessage(msg) && (queued || !g_cam.orderClicks.points.empty()) && p.onMap && !ViewLocked() && !g_cam.drag && CanGiveUnitOrder(msg))
		g_cam.orderClicks.Order(queued, p.wx, p.wy, s.zx, s.zy, GetTickCount());
	if (MouseMessage(msg)) {
		if (!ViewLocked() && !ViewFollowsObject()) {
			// A siege preview left at the edge of the native view would validate a different place from the press.
			const bool exact = PressMessage(msg) || ReleaseMessage(msg) || (!g_cam.drag && (placing || ButtonsDown()));
			BringViewToPointer(s, p, exact, now, r);
		}
		if (placePress && !p.InView(r.view.left, r.view.top, r.view.right, r.view.bottom)) return consumePress();
		// In the final photo a click selects troops without leaving the overview.
		if (!s.overview || !WorldSilenceOn() || ViewLocked() || !InsideMap(sx, sy) || g_cam.drag || EndMenuCovered()) g_cam.visit.CancelClick();
		else if (leftPress) {
			const auto action = g_cam.visit.Pick(s, static_cast<float>(sx), static_cast<float>(sy), MapTargetAt, now, msg == kLeftDouble);
			if (action == WorldMapAction::Descend) {
				g_cam.swallowLeftUp = true;
				g_cam.descendedOnPress = msg == kLeftDown;
				ResumeGround(now);
				return WorldMouseAction::Consume;
			}
			if (action == WorldMapAction::Pass) {
				const char *selection = *reinterpret_cast<const char **>(addr::kSelectionManager);
				if (!selection || !Field<void *>(selection, layout::kManagerArmed)) return consumePress();
			}
			else if (action == WorldMapAction::Select) {
				msg = kLeftDown;
				g_cam.swallowLeftUp = true;
				result = WorldMouseAction::Click;
			}
		}
		else if (msg == kLeftUp) g_cam.visit.Release(static_cast<float>(sx), static_cast<float>(sy));
		else if (msg == kMouseMove) g_cam.visit.Move(static_cast<float>(sx), static_cast<float>(sy));
		else if (PressMessage(msg)) g_cam.visit.CancelClick();
		if (sx != g_cam.mouseX || sy != g_cam.mouseY) {
			g_cam.mouseX = sx;
			g_cam.mouseY = sy;
			g_cam.mouseAt = now;
		}
		g_cam.seenX = p.wx;
		g_cam.seenY = p.wy;
		g_cam.seen = true;
		g_cam.unseenPosts = 0;
	}
	local[0] = static_cast<short>(std::clamp(p.x, static_cast<int>(r.view.left), static_cast<int>(r.view.right) - 1) - r.view.left);
	local[1] = static_cast<short>(std::clamp(p.y, static_cast<int>(r.view.top), static_cast<int>(r.view.bottom) - 1) - r.view.top);
	return result;
}

bool WorldZoomFootprint(int rect[4])
{
	if (!g_cam.on) return false;
	Rects r;
	if (!ReadRectsRaw(r)) return false;
	const WorldCamSample s = WorldCamAt(WorldCamNow());
	if (s.z <= 0) return false;
	const float hw = 0.5f * s.mw / s.zx, hh = 0.5f * s.mh / s.zy;
	rect[0] = std::max(static_cast<int>(std::floor(s.cx - hw)), static_cast<int>(r.bounds.left));
	rect[1] = std::max(static_cast<int>(std::floor(s.cy - hh)), static_cast<int>(r.bounds.top));
	rect[2] = std::min(static_cast<int>(std::ceil(s.cx + hw)) - 1, static_cast<int>(r.bounds.right) - 1);
	rect[3] = std::min(static_cast<int>(std::ceil(s.cy + hh)) - 1, static_cast<int>(r.bounds.bottom) - 1);
	return rect[0] <= rect[2] && rect[1] <= rect[3];
}

bool WorldZoomFollowView(int x, int y, int zoom, bool newView)
{
	if (!g_cam.on || ViewLocked()) return false;
	Ours ours;
	g_cam.visit = {};
	const float current = WorldCamTarget();
	const float target = WorldCamFollowTarget(zoom, current, g_cam.zMin);
	const bool changeMode = WorldCamWholeMap(current, g_cam.zMin) != WorldCamWholeMap(target, g_cam.zMin);
	WorldCamRestore(static_cast<float>(x), static_cast<float>(y), target, WorldCamNow());
	g_cam.external = false;
	Capture(true, changeMode || newView ? target : 0);
	return true;
}

bool WorldZoomTakeBigMap()
{
	if (!g_cam.on) return false;
	if (!WorldSilenceOn()) return true;
	Ours ours;
	const int64_t now = WorldCamNow();
	const WorldCamSample s = WorldCamAt(now);
	g_cam.wheelRest = 0;
	if (s.overview) {
		g_cam.visit.Back(s, now);
		ResumeGround(now);
	}
	else {
		const char *selection = *reinterpret_cast<const char **>(addr::kSelectionManager);
		if (selection && Field<int>(selection, kManagerBoxOpen)) return true;
		g_groupTap = {};
		QuickIconsOpenOverview();
		if (!GetConfig().animatedOverview) {
			// At low zoom the native view can be at the pointer. Centre it before handing the map to the game.
			if (!ViewLocked()) MoveView(s.cx, s.cy, now);
			g_resume.camera = g_resume.classic = true;
			g_resume.nativeView = g_cam.lastView;
			g_resume.cx = s.cx;
			g_resume.cy = s.cy;
			g_resume.z = WorldCamTarget();
			g_resume.visit = {};
			Stop("classic strategic map");
			return false;
		}
		g_cam.visit.Open(s, g_cam.zMin, now);
		Capture(true, g_cam.zMin);
	}
	return true;
}

void WorldZoomScrollBegin()
{
	++t_scroll;
}

void WorldZoomScrollEnd()
{
	--t_scroll;
}

bool WorldZoomTakeViewRect(const int *rect)
{
	if (t_scroll <= 0 || !g_cam.on || !rect || ViewLocked()) return false;
	Ours ours;
	Rects r;
	if (!ReadRectsRaw(r)) return false;
	const int64_t now = WorldCamNow();
	const WorldCamSample s = WorldCamAt(now);
	const float z = s.z > 0 ? s.z : 1.0f;
	// The step is in pixels of the screen: the camera moves as far on the screen whatever its z.
	WorldCamPan((rect[0] - r.view.left) / z, (rect[1] - r.view.top) / z, now);
	return true;
}

// The engine compares the group's centre to its 1:1 view, which follows the pointer at low zoom.
// When that view is already near the group it skips CenterOn. Read the same selection and projection as the game.
static bool SelectedGroupCenter(POINT &target)
{
	using Center = void(__cdecl *)(const void *, int *);
	__try {
		const char *manager = *reinterpret_cast<const char **>(addr::kSelectionManager);
		void *map = GameMap();
		if (!manager || !map || Field<void *>(manager, layout::kManagerArmed) || Field<int>(manager, kManagerBoxOpen)) return false;
		// The effective selection at +0xf0 contains its list at +0x14 (size at +8).
		const char *list = manager + 0x104;
		if (!Field<unsigned>(list, 8)) return false;
		int position[2] = {};
		reinterpret_cast<Center>(addr::kGroupWorldCenter)(list, position);
		if (position[0] <= 0 || position[1] <= 0) return false;
		int x, y;
		MapProject(map, position[0], position[1], x, y);
		target = {x, y};
		return true;
	}
	__except (EXCEPTION_EXECUTE_HANDLER) {
		return false;
	}
}

// CycleHero can change the effective selection without calling CenterOn when the hero is already in the native view.
static bool SelectedHeroCenter(POINT &target)
{
	__try {
		const char *manager = *reinterpret_cast<const char **>(addr::kSelectionManager);
		void *map = GameMap();
		if (!manager || !map || !Game() || Field<void *>(manager, layout::kManagerArmed) || Field<int>(manager, kManagerBoxOpen)) return false;
		const char *local = layout::LocalPlayer(static_cast<const char *>(Game()));
		const char *head = Field<const char *>(manager, 0x108);
		const unsigned count = Field<unsigned>(manager, 0x10c);
		if (!local || !head || !count || count > 512) return false;
		const char *node = Field<const char *>(head, 0);
		const char *hero = nullptr;
		for (unsigned i = 0; i < count && node && node != head; ++i, node = Field<const char *>(node, 0)) {
			const uint16_t handle = Field<uint16_t>(node, 8);
			const char *object = handle == 0xffff ? nullptr : SelectionMapObject(handle);
			if (!object || !(Field<unsigned>(object, 0x2c) & 0x1000000) || Field<const char *>(object, 0x70) != local) continue;
			if (hero) return false;
			hero = object;
		}
		if (!hero) return false;
		const int wx = Field<int>(hero, 0x24), wy = Field<int>(hero, 0x28);
		if (wx < 0 || wy < 0 || wx >= 4000000 || wy >= 4000000) return false;
		int x, y;
		MapProject(map, wx, wy, x, y);
		target = {x, y};
		return true;
	}
	__except (EXCEPTION_EXECUTE_HANDLER) {
		return false;
	}
}

bool WorldZoomRecall::Begin(int group, Source source)
{
	if (t_recalling || t_ours > 0) return false;
	const bool classic = !g_cam.on && g_resume.camera && g_resume.classic;
	if (!g_cam.on && !classic) return false;
	const bool overview = classic || WorldCamWholeMap(WorldCamTarget(), g_cam.zMin);
	if (group < 0 && overview && source != Source::HeroWheel) return false;
	Rects r;
	if (!classic && !ReadRectsRaw(r)) return false;
	t_recall = {classic ? g_resume.nativeView : r.view};
	t_recall.group = group;
	t_recall.wheelOnMap = overview && source == Source::HeroWheel;
	t_recalling = true;
	return true;
}

void WorldZoomRecall::End()
{
	t_recalling = false;
	const bool classic = !g_cam.on && g_resume.camera && g_resume.classic;
	if (!g_cam.on && !classic) return;
	const bool nativeCenter = t_recall.centered;
	if (t_recall.wheelOnMap) {
		if (ViewLocked() || GameDialogOpen()) return;
		if (!t_recall.centered) t_recall.centered = SelectedHeroCenter(t_recall.target);
	}
	if (t_recall.group >= 0) {
		const bool repeat = g_groupTap.Repeat(t_recall.group, *reinterpret_cast<const int *>(addr::kLastGroupNumber),
			*reinterpret_cast<const unsigned *>(addr::kLastGroupTime));
		if (!t_recall.centered && repeat && !ViewLocked() && !GameDialogOpen()) t_recall.centered = SelectedGroupCenter(t_recall.target);
	}
	Rects r;
	float x, y;
	if (!classic && !ReadRectsRaw(r)) return;
	if (!t_recall.Destination(classic ? g_resume.nativeView : r.view, x, y)) return;
	Ours ours;
	if (t_recall.wheelOnMap) {
		g_groupTap = {};
		if (classic) {
			// The native overview draws its own marker from the 1:1 view.
			if (!nativeCenter && BigMapShown() && !CenterOn(t_recall.target.x, t_recall.target.y)) return;
			g_resume.cx = x;
			g_resume.cy = y;
			if (ReadRectsRaw(r)) g_resume.nativeView = r.view;
			return;
		}
		const auto map = WorldCamAt(WorldCamNow());
		if (!g_cam.visit.FocusHero(map, x, y)) return;
		g_cam.lastView = r.view;
		g_cam.external = false;
		Capture(true, g_cam.zMin);
		return;
	}
	if (classic) {
		HideClassicBigMap();
		g_resume.cx = x;
		g_resume.cy = y;
		if (ReadRectsRaw(r)) g_resume.nativeView = r.view;
		return;
	}
	g_cam.lastView = r.view;
	const int64_t now = WorldCamNow();
	const WorldCamSample s = WorldCamAt(now);
	if (s.overview) {
		g_cam.visit.Descend(s, x, y, now);
		ResumeGround(now);
		return;
	}
	WorldCamJump(x, y, now);
	g_cam.external = false;
	g_cam.seen = g_cam.pointerWaits = false;
	// The previous scene may be on the other side of the map, even within the same game tick.
	Capture(true, WorldCamTarget());
}

void WorldZoomNoteCenterOn(const int *pos)
{
	if (t_ours > 0) return;
	if (t_recalling) {
		t_recall.centered = true;
		t_recall.target = {pos[0], pos[1]};
		return;
	}
	if (!g_cam.on) return;
	Rects r;
	if (!ReadRectsRaw(r)) return;
	g_cam.lastView = r.view;
	const float x = static_cast<float>(pos[0]), y = static_cast<float>(pos[1]);
	WorldCamGlideTo(x, y, WorldCamNow());
	g_cam.external = true;
}

void WorldZoomNoteWorldDrawn()
{
	g_drawnAt = WorldCamNow();
}

std::shared_ptr<const WorldFrame> WorldZoomLatest()
{
	std::lock_guard<std::mutex> lock(g_latestLock);
	return g_latest;
}

WorldShown WorldZoomShown(const WorldCamSample &cam, int64_t now)
{
	std::lock_guard<std::mutex> lock(g_latestLock);
	WorldShown shown;
	if (g_scenes.empty() || !g_latest || !g_latest->camera.SameView(cam)) return shown;
	const double tick = g_playout.At(MsSince(0, now));
	shown.scene = g_scenes.back();
	if (tick >= shown.scene->tick || cam.z <= 0) return shown;
	size_t i = 0;
	while (g_scenes[i]->tick < tick) i++;
	const WorldScene &s = *g_scenes[i];
	// The camera went where the scene does not reach.
	const float hw = 0.5f * cam.mw / cam.zx, hh = 0.5f * cam.mh / cam.zy;
	if (cam.cx - hw < s.view[0] || cam.cy - hh < s.view[1] || cam.cx + hw > s.view[2] || cam.cy + hh > s.view[3]) return shown;
	shown.scene = g_scenes[i];
	if (i == 0 || g_scenes[i - 1]->serial + 1 != s.serial || s.tick <= g_scenes[i - 1]->tick) return shown;
	shown.back = static_cast<float>(std::clamp((s.tick - tick) / (s.tick - g_scenes[i - 1]->tick), 0.0, 1.0));
	return shown;
}

uint64_t WorldZoomMatchSerial()
{
	return g_matchSerial.load();
}

void WorldZoomNoteRandomDraw(const void *caller)
{
	if (t_ours <= 0) return;
	const int n = ++g_randomDraws;
	if (n <= 8) LogW("game", "zoom: the shared random generator was drawn from while the continuous zoom ran (from %p, %d so far)", caller, n);
}
