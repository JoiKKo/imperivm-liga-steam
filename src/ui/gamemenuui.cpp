// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 THIONG
// Part of Imperivm Liga Steam. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#include "ui/gamemenuui.h"

#include <algorithm>
#include <memory>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

#include "core/config.h"
#include "core/guard.h"
#include "core/log.h"
#include "game/controls.h"
#include "game/gamemenu.h"
#include "game/gamestats.h"
#include "game/options.h"
#include "game/enddetails.h"
#include "game/profiles.h"
#include "game/settlementstats.h"
#include "mods/modvars.h"
#include "net/spectator.h"
#include "net/warmedia.h"
#include "ui/clans.h"
#include "ui/endboard.h"
#include "ui/endportrait.h"
#include "ui/fullscreen.h"
#include "ui/gamemenuui_view.h"
#include "ui/matchseats.h"
#include "ui/modui.h"
#include "ui/mpui.h"
#include "ui/savesui.h"
#include "ui/warcapture.h"
#include "ui/widgets.h"

using namespace ui;
using namespace gamemenuui;

namespace {

const int kNativeLoad = 0x1001, kNativeYes = 0x1002, kNativeNo = 0x1003, kNativeBack = 0x1007;
const int kTitleId = 0x1007f, kEndMessageId = 0x1009, kRatingIds[] = {0x100c, 0x100d};
const DWORD kReadEveryMs = 120;

struct RowSpec {
	int id;
	const char *label;
	bool strong, startsGroup;
};

const RowSpec kMenuRows[] = {
	{kNativeBack, "Back to game", true, false},
	{0x1001, "Load game", false, false},
	{0x1002, "Save game", false, false},
	{0x1003, "Options", false, false},
	{0x1004, "Restart", false, true},
	{0x1005, "Surrender", false, false},
	{kEndQuit, "Quit", false, false},
};

const RowSpec kEndRows[] = {
	{kNativeBack, "Continue", true, false},
	{kEndStatistics, "Statistics", false, false},
	{0x1001, "Load game", false, false},
	{0x1002, "Save game", false, false},
	{0x1003, "Options", false, false},
	{0x1004, "Restart", false, true},
	{kEndQuit, "Quit", false, false},
	{kEndQuitReplay, "Quit", false, false},
};

enum Screen { kScreenNone, kScreenMenu, kScreenEnd, kScreenStats, kScreenConfirm };

struct State {
	Screen screen = kScreenNone;
	void *dlg = nullptr;
	View view;
	std::vector<Hit> hits;
	bool mouseDown = false;
	bool statsShown = false;
	std::unique_ptr<WarCapture> pending;
	DWORD lastRead = 0;
};

std::mutex g_lock;
State g_s;
Canvas g_canvas;
bool g_swallowUp = false;
struct KeyOwner {
	Screen screen = kScreenNone;
	void *dlg = nullptr;
};
KeyOwner g_escArmed, g_enterArmed;

// The mod's own screens and the room handle what the game asks behind them.
bool OtherScreenOwnsInput() { return ModUiIsOpen() || MpUiNeedsDraw(); }

template <size_t N>
std::vector<Row> ReadRows(void *dlg, const RowSpec (&specs)[N], bool onlyVisible)
{
	std::vector<Row> rows;
	for (const RowSpec &spec : specs) {
		const NativeButtonState state = NativeButton(dlg, spec.id);
		if (!state.exists || (onlyVisible && !state.visible)) continue;
		Row row;
		row.id = spec.id;
		row.label = spec.label;
		row.enabled = state.enabled;
		row.strong = spec.strong;
		row.startsGroup = spec.startsGroup;
		rows.push_back(row);
	}
	return rows;
}

// A screen with no buttons would leave the player with nothing to press: the game's own takes over.
Screen CurrentScreen(void *&dlg, bool *nativeEnd = nullptr)
{
	dlg = nullptr;
	if (OtherScreenOwnsInput()) return kScreenNone;
	dlg = ConfirmOpen();
	if (dlg) return kScreenConfirm;
	if (OptionsDialogOpen() || SavesUiNeedsDraw()) return kScreenNone;
	dlg = StatisticsOpen();
	if (dlg && GetConfig().endFormat == EndFormat::Original) return kScreenNone;
	if (dlg) return NativeButton(dlg, kStatsClose).exists ? kScreenStats : kScreenNone;
	dlg = EndMenuVisible();
	if (dlg && GetConfig().endFormat == EndFormat::Original) {
		if (nativeEnd) *nativeEnd = true;
		return kScreenNone;
	}
	if (dlg) return ReadRows(dlg, kEndRows, true).empty() ? kScreenNone : kScreenEnd;
	dlg = GameMenuVisible();
	if (dlg) return ReadRows(dlg, kMenuRows, false).empty() ? kScreenNone : kScreenMenu;
	return kScreenNone;
}

void ReadRoster(View &v)
{
	v.statsData = GameStatsSnapshot();
	if (!v.statsData) return;
	const MatchSeatIds seats = ReadMatchSeats();
	v.statsRoster = v.statsData->players;
	for (StatsPlayerInfo &info : v.statsRoster) {
		if (info.human) info.name = ClanDisplayName(seats.For(info.index), info.name);
		MarkDepartedPlayer(info.index, info.name);
	}
}

void ReadStatistics(void *dlg, View &v)
{
	const int count = std::max(0, std::min(8, StatisticsPlayerCount(dlg)));
	for (int row = 0; row < count; row++) v.statsPlayers.push_back(StatisticsPlayerIndex(dlg, row));
	ReadRoster(v);
}

std::unique_ptr<WarCapture> FinalWarView(bool endMenu)
{
	static WarCaptureContext previous;
	const WarCaptureContext context = WarFinalState(endMenu, previous);
	if (!context.actor) return {};
	auto capture = std::make_unique<WarCapture>();
	capture->context = context;
	if (!ReadWarOverview(capture->map)) return {};
	std::vector<StatsLivePlayer> live;
	uint32_t clock = 0;
	if (GameStatsLive(live, clock)) {
		for (const StatsLivePlayer &player : live) {
			if (player.playable && capture->end.statsPlayers.size() < 8) capture->end.statsPlayers.push_back(player.info.index);
		}
	}
	GameStatsSampleNow();
	ReadRoster(capture->end);
	capture->end.stats.view = kViewPlayers;
	previous = context;
	return capture;
}

StatsFilters OpeningFilters()
{
	GameStatsSampleNow();
	return StatsFilters();
}

void ApplyStatsClick(StatsFilters &f, int action, int arg)
{
	switch (action) {
	case kActCategory:
		f.category = arg;
		f.metric = 0;
		f.sortAscending = false;
		break;
	case kActView: f.view = arg; break;
	case kActMetric:
		f.sortAscending = f.metric == arg && !f.sortAscending;
		f.metric = arg;
		break;
	case kActZoomOut: f.zoom = StatsWindow(); break;
	case kActGroup: f.group = arg; break;
	case kActPlayer: f.hidden ^= 1u << arg; break;
	default: break;
	}
}

#ifdef IMPERIVM_STEAM_LEAGUE
void ReadEndSummary(View &v)
{
	v.endFormat = GetConfig().endFormat;
	std::vector<StatsLivePlayer> live;
	if (!GameStatsLive(live, v.end.clockMs)) return;
	const bool watching = SpectatorViewing() || GameStatsIsReplay();
	const auto result = endstats::LocalResult(live, watching);
	if (result == endstats::Result::Victory) v.title = Tr("YOU WON");
	else if (result == endstats::Result::Defeat) v.title = Tr("YOU LOST");
	else if (watching) v.title = Tr("Summary");

	StatSample samples[kStatMaxPlayers];
	StatsHealth health[kStatMaxPlayers];
	bool recorded[kStatMaxPlayers] = {};
	if (!GameStatsReadAll(samples, recorded, health)) return;
	v.end.title = EndGameTitle();
	if (v.end.title.empty()) v.end.title = Tr("Summary");
	const MatchSeatIds seats = ReadMatchSeats();
	for (const auto &player : live) {
		const int i = player.info.index;
		if (!player.playable || i < 0 || i >= 8) continue;
		endstats::Row r;
		r.player = player.info;
		if (watching) r.player.local = false;
		if (r.player.human) r.player.name = ClanDisplayName(seats.For(i), r.player.name);
		if (r.player.name.empty()) r.player.name = TrFmt("Player %s", {std::to_string(i + 1)});
		MarkDepartedPlayer(i, r.player.name);
		r.result = endstats::Outcome(player.state);
		r.civilization = EndPlayerCivilization(i);
		r.recorded = recorded[i];
		if (r.recorded) {
			r.sample = samples[i];
			r.health = health[i];
			const std::string n = std::to_string(i + 1);
			if (ModVarsHas("EEE_kills" + n) && ModVarsHas("EEE_deaths" + n)) {
				r.sample.values[kStatKilled] = std::max(0, ModVarsGet("EEE_kills" + n));
				r.sample.values[kStatLost] = std::max(0, ModVarsGet("EEE_deaths" + n));
			}
		}
		r.settlements = GameSettlementsTaken(i);
		GameRecordFacts facts;
		if (v.endFormat == EndFormat::Table && GameStatsRecordOf(i, facts, true) && facts.mostUsedCount) {
			r.mostUsedUnit = ProfileUnitName(facts.mostUsedUnit);
			r.mostUsedCount = facts.mostUsedCount;
			r.portrait = EndPortrait(facts.mostUsedId);
			if (!r.portrait) r.portrait = EndPortrait(facts.mostUsedHelp);
			if (!r.portrait) r.portrait = EndPortrait(facts.mostUsedUnit);
		}
		v.end.rows.push_back(std::move(r));
	}
	v.end.GroupTeams();
	endstats::MarkMvp(v.end.rows);
	const auto *featured = v.end.Featured();
	GameHeroFacts hero;
	if (v.ShowBoard() && featured && GameStatsStrongestHero(featured->player.index, hero)) {
		v.end.heroName = ProfileUnitName(hero.name.empty() ? hero.id : hero.name);
		v.end.heroLevel = hero.level;
		v.end.heroPortrait = EndHeroPortrait(hero.id);
		if (!v.end.heroPortrait) v.end.heroPortrait = EndPortrait(hero.id);
		if (!v.end.heroPortrait) v.end.heroPortrait = EndPortrait(hero.help);
		if (!v.end.heroPortrait) v.end.heroPortrait = EndPortrait(hero.name);
	}
}
#endif

void ReadEndMenu(void *dlg, View &v)
{
	v.title = NativeText(dlg, kTitleId);
	if (v.title.empty()) v.title = "MENU";
	v.titleSpacing = 1;
	v.rows = ReadRows(dlg, kEndRows, true);
#ifdef IMPERIVM_STEAM_LEAGUE
	Guard("match summary", [&] { ReadEndSummary(v); });
#endif
	if (GameHasSeveralHumans()) {
		for (Row &row : v.rows) {
			if (row.id == kNativeLoad) row.enabled = false;
		}
	}
	const std::string message = NativeText(dlg, kEndMessageId);
	if (!message.empty()) v.notes.push_back(message);
	for (int id : kRatingIds) {
		const std::string rating = NativeText(dlg, id);
		if (!rating.empty()) v.notes.push_back(rating);
	}
}

int HitAt(const State &st, POINT at, int &arg, RECT *rect = nullptr)
{
	const Hit *hit = TopHitAt(st.hits, at);
	if (!hit) return kActNone;
	arg = hit->arg;
	if (rect) *rect = hit->r;
	return hit->action;
}

int EscapeButton(Screen screen, void *dlg)
{
	switch (screen) {
	case kScreenConfirm: return kNativeNo;
	case kScreenStats: return kStatsClose;
	case kScreenEnd: return NativeButton(dlg, kNativeBack).visible ? kNativeBack : 0;
	default: return kNativeBack;
	}
}

}

void GameMenuUiGameTick(bool rendererAvailable)
{
	GameStatsTick();
	void *dlg = nullptr;
	bool nativeEnd = false;
	Screen screen = CurrentScreen(dlg, &nativeEnd);
	if (!rendererAvailable && screen == kScreenStats) {
		dlg = nullptr;
		screen = kScreenNone;
	}
	bool opened = false, covered = false, refresh = false;
	{
		std::lock_guard<std::mutex> lock(g_lock);
		const bool changed = screen != g_s.screen || dlg != g_s.dlg;
		covered = !changed && screen == kScreenStats && !g_s.hits.empty();
		refresh = changed || GetTickCount() - g_s.lastRead >= kReadEveryMs;
		if (changed) {
			LogD("ui", "game menu screen: %d -> %d", static_cast<int>(g_s.screen), static_cast<int>(screen));
			g_s.hits.clear();
			g_s.mouseDown = false;
			g_s.statsShown = false;
			opened = screen == kScreenStats;
		}
	}
	if (rendererAvailable && (screen == kScreenMenu || screen == kScreenConfirm)) HideNativeDialog(dlg, false);
#ifdef IMPERIVM_STEAM_LEAGUE
	if (rendererAvailable && screen == kScreenEnd) covered = true;
#else
	if (rendererAvailable && screen == kScreenEnd) HideNativeDialog(dlg, true);
#endif
	SetCoveredStatistics(covered ? dlg : nullptr);
	if (!refresh) return;
	const StatsFilters opening = opened ? OpeningFilters() : StatsFilters();
	View fresh;
	if (screen == kScreenMenu) fresh.rows = ReadRows(dlg, kMenuRows, false);
	else if (screen == kScreenEnd) ReadEndMenu(dlg, fresh);
	else if (screen == kScreenConfirm) fresh.question = ConfirmText();
	else if (screen == kScreenStats) ReadStatistics(dlg, fresh);
	std::unique_ptr<WarCapture> capture;
	Guard("WAR CLANS final map", [&] { capture = FinalWarView(nativeEnd || screen == kScreenEnd); });
	std::lock_guard<std::mutex> lock(g_lock);
	if (capture) g_s.pending = std::move(capture);
	fresh.mouseX = g_s.view.mouseX;
	fresh.mouseY = g_s.view.mouseY;
	fresh.stats = opened ? opening : g_s.view.stats;
	if (screen == kScreenEnd && screen == g_s.screen && g_s.dlg == dlg) {
		fresh.endMenu = g_s.view.endMenu;
		fresh.endMap = g_s.view.endMap;
	}
	g_s.screen = screen;
	g_s.dlg = dlg;
	g_s.view = std::move(fresh);
	g_s.lastRead = GetTickCount();
}

bool GameMenuUiNeedsDraw()
{
	std::lock_guard<std::mutex> lock(g_lock);
	return g_s.screen != kScreenNone || g_s.pending;
}

bool GameMenuUiKeepsMap()
{
	std::lock_guard<std::mutex> lock(g_lock);
	return g_s.screen == kScreenEnd && (g_s.view.ShowEndTable() || g_s.view.endMap);
}

void GameMenuUiSyncStatisticsControls()
{
	void *ready = nullptr;
	{
		std::lock_guard<std::mutex> lock(g_lock);
		if (g_s.screen == kScreenEnd) return;
		if (g_s.screen == kScreenStats && !g_s.hits.empty()) ready = g_s.dlg;
	}
	if (ready) {
		void *live = nullptr;
		if (CurrentScreen(live) != kScreenStats || live != ready) ready = nullptr;
	}
	SetCoveredStatistics(ready);
}

void GameMenuUiDraw(uint32_t *buf, int w, int h, void *coveredStats)
{
	Screen screen = kScreenNone;
	void *dlg = nullptr;
	View view;
	std::vector<Hit> previous;
	std::unique_ptr<WarCapture> capture;
	bool mouseDown = false;
	{
		std::lock_guard<std::mutex> lock(g_lock);
		screen = g_s.screen;
		dlg = g_s.dlg;
		view = g_s.view;
		previous = g_s.hits;
		capture = std::move(g_s.pending);
		mouseDown = g_s.mouseDown;
	}
	if (capture) CaptureWarFinal(*capture);
	if (screen == kScreenNone) return;
	const int designW = screen == kScreenConfirm ? kConfirmW : screen == kScreenStats ? kStatsW : kMenuW;
	const int designH = screen == kScreenConfirm ? kConfirmH : screen == kScreenStats ? kStatsH : MenuHeight(view);
	PanelRender r(g_canvas, buf, w, h);
	const bool began = view.endMap ? r.Begin(236, 42, 0, false, std::min(w / 640.0f, std::clamp(h / 960.0f, 0.8f, 2.0f))) :
		view.ShowBoard() ? BeginEndBoard(r, static_cast<int>(view.end.rows.size())) :
		screen == kScreenEnd && view.ShowEndTable() ? BeginEndTable(r, view, coveredStats == dlg) :
		screen == kScreenEnd ? r.Begin(designW, designH, 16) :
		screen == kScreenStats ? BeginStatisticsWindow(r, view) : BeginWindow(r, designW, designH, 16);
	if (!began) {
		std::lock_guard<std::mutex> lock(g_lock);
		if (screen == kScreenStats && g_s.dlg == dlg && !g_s.hits.empty()) {
			g_s.hits.clear();
			g_s.statsShown = false;
			MpUiWakeGameThread();
		}
		return;
	}
	r.Press(previous, mouseDown, {view.mouseX, view.mouseY});
	if (view.endMap) {
		r.p.oy = r.oy = h - r.ph - 8;
		r.p.Button(0, 0, 236, 42, Tr("Back to summary"), kActEndMap, 0, view.mouseX, view.mouseY);
	}
	else if (view.ShowBoard()) PaintEndBoard(r.p, view);
	else if (screen == kScreenConfirm) PaintConfirm(r.p, view);
	else if (screen == kScreenStats) PaintStatistics(r.p, view);
	else PaintMenu(r.p, view);
	// Only blend over a game frame captured after the native statistics controls were hidden.
	const bool present = screen != kScreenStats || coveredStats == dlg;
	if (present) {
		if (view.ShowEndTable()) FinishEndTable(r);
		else r.End();
	}
	std::lock_guard<std::mutex> lock(g_lock);
	if (g_s.screen == screen && g_s.dlg == dlg && view.endMap == g_s.view.endMap && view.endMenu == g_s.view.endMenu) {
		if (screen == kScreenStats && g_s.hits.empty() && !r.hits.empty()) MpUiWakeGameThread();
		g_s.hits = std::move(r.hits);
		g_s.statsShown = screen == kScreenStats && present;
	}
}

bool GameMenuUiHandleMessage(UINT msg, WPARAM wp, LPARAM lp)
{
	// The click that closes a screen must not reach the map when the button comes up.
	if (msg == WM_LBUTTONUP && g_swallowUp) {
		g_swallowUp = false;
		std::lock_guard<std::mutex> lock(g_lock);
		g_s.mouseDown = false;
		FinishChartDrag(g_s.view, static_cast<short>(LOWORD(lp)));
		return true;
	}
	// A release another screen took leaves the flag up: it must not eat the release of a later click.
	if (msg == WM_LBUTTONDOWN || msg == WM_LBUTTONDBLCLK) g_swallowUp = false;
	void *dlg = nullptr;
	const Screen screen = CurrentScreen(dlg);
	// A mouse click can replace a dialog between key-down and key-up. Never accept a new confirmation with an earlier key press.
	KeyOwner *key = wp == VK_ESCAPE ? &g_escArmed : wp == VK_RETURN ? &g_enterArmed : nullptr;
	bool released = false;
	if (msg == WM_KEYUP && key && key->screen != kScreenNone) {
		released = key->screen == screen && key->dlg == dlg;
		*key = {};
		if (!released) return true;
	}
#ifdef IMPERIVM_STEAM_LEAGUE
	// If the renderer is unavailable, the game's visible end menu still owns the input.
	if (screen == kScreenEnd && !EndMenuCovered()) return false;
#endif
	if (screen == kScreenStats) {
		std::lock_guard<std::mutex> lock(g_lock);
		if (g_s.dlg != dlg || !g_s.statsShown) return false;
	}
	if (screen == kScreenNone) return false;
	const POINT at = {static_cast<short>(LOWORD(lp)), static_cast<short>(HIWORD(lp))};
	if (screen == kScreenEnd && msg != WM_MOUSEMOVE) {
		bool pass = false;
		{
			std::lock_guard<std::mutex> lock(g_lock);
			if (g_s.screen == screen && g_s.dlg == dlg && (g_s.view.ShowEndTable() || g_s.view.endMap)) {
				// Let the game handle its own scoreboard, including a player's custom bindings.
				if ((msg == WM_KEYDOWN || msg == WM_KEYUP) && ControlsScoreboardKey(static_cast<unsigned>(wp))) {
					if (msg == WM_KEYDOWN && !g_s.view.endMap) {
						g_s.view.endMap = true;
						g_s.hits.clear();
					}
					return false;
				}
				pass = EndTablePasses(msg, wp, TopHitAt(g_s.hits, at) != nullptr);
			}
		}
		const bool press = msg == WM_LBUTTONDOWN || msg == WM_LBUTTONDBLCLK;
		if (pass && (!press || EndMenuCanSelect(at.x, at.y))) return false;
	}
	int clickId = 0;
	bool consumed = true;
	switch (msg) {
	case WM_MOUSEMOVE: {
		std::lock_guard<std::mutex> lock(g_lock);
		g_s.view.mouseX = at.x;
		g_s.view.mouseY = at.y;
		consumed = false;
		break;
	}
	case WM_LBUTTONDOWN:
	case WM_LBUTTONDBLCLK: {
		std::lock_guard<std::mutex> lock(g_lock);
		if (g_s.screen != screen || g_s.dlg != dlg) break;
		g_s.mouseDown = true;
		g_swallowUp = true;
		int arg = 0;
		RECT rect = {};
		const int action = HitAt(g_s, at, arg, &rect);
		if (action == kActChartArea) {
			g_s.view.stats.dragStartX = at.x;
			g_s.view.stats.dragLeft = rect.left;
			g_s.view.stats.dragRight = rect.right;
		}
		else if (action == kActEndMap && screen == kScreenEnd) {
			g_s.view.endMap = !g_s.view.endMap;
			g_s.hits.clear();
		}
		else if (action == kActEndToggle && screen == kScreenEnd) {
			g_s.view.endMenu = !g_s.view.endMenu;
			g_s.hits.clear();
		}
		else if (action == kActButton) clickId = arg;
		else if (action == kActYes) clickId = kNativeYes;
		else if (action == kActNo) clickId = kNativeNo;
		else if (screen == kScreenStats) ApplyStatsClick(g_s.view.stats, action, arg);
		break;
	}
	case WM_RBUTTONDOWN: {
		std::lock_guard<std::mutex> lock(g_lock);
		if (screen == kScreenStats) g_s.view.stats.zoom = StatsWindow();
		break;
	}
	case WM_KEYDOWN:
		if (key && !(lp & (1L << 30))) *key = {screen, dlg};
		break;
	// On the release, as the game does: closing on the press would leave it the release, and it would open its menu again.
	case WM_KEYUP:
		if (wp == VK_ESCAPE && released) {
			if (screen == kScreenEnd) {
				std::lock_guard<std::mutex> lock(g_lock);
				if (g_s.view.endMap) {
					g_s.view.endMap = false;
					g_s.hits.clear();
					break;
				}
				if (g_s.view.ShowEndTable()) {
					g_s.view.endMenu = true;
					g_s.hits.clear();
					break;
				}
			}
			clickId = EscapeButton(screen, dlg);
		}
		else if (wp == VK_RETURN && released) {
			if (screen == kScreenConfirm) clickId = kNativeYes;
		}
		break;
	case WM_CHAR:
		break;
	default:
		consumed = msg >= WM_MOUSEFIRST && msg <= WM_MOUSELAST;
		break;
	}
	// The game's dialog can close itself and call back into the mod: no lock here.
	if (screen == kScreenEnd && clickId) {
		if (dlg != EndMenuVisible()) return consumed;
		const auto button = NativeButton(dlg, clickId);
		if (!button.exists || !button.visible || !button.enabled) return consumed;
	}
	if ((screen == kScreenStats && clickId == kStatsClose) || (screen == kScreenEnd && clickId)) SetCoveredStatistics(nullptr);
	if (clickId == kNativeLoad && screen == kScreenEnd) EndMenuLoadGame(dlg);
	else if (clickId) NativeButtonClick(dlg, clickId);
	// The game closed the end menu to open the statistics, and this is the way back to it.
	if (screen == kScreenStats && clickId == kStatsClose) ToggleGameMenu();
	return consumed;
}
