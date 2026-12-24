// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 THIONG
// Part of Imperivm Liga Steam. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#pragma once
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "core/endformat.h"
#include "game/gamestats.h"
#include "game/endstats.h"
#include "ui/uikit.h"

namespace ui { struct PanelRender; }

namespace gamemenuui {

enum Action { kActNone, kActButton, kActYes, kActNo, kActCategory, kActView, kActMetric, kActZoomOut, kActGroup, kActPlayer, kActChartArea, kActEndToggle, kActEndMap };
enum StatsViewKind { kViewSummary, kViewPlayers, kViewTeams };

struct Row {
	int id = 0;
	std::string label;
	bool enabled = true;
	bool strong = false;
	bool startsGroup = false;
};

struct StatsFilters {
	int view = kViewSummary, category = 0, metric = 0, group = 0;
	uint32_t hidden = 0;
	bool sortAscending = false;
	StatsWindow zoom;
	// While the mouse is selecting a part of the chart, in pixels of the screen.
	int dragStartX = -1, dragLeft = 0, dragRight = 0;
};

struct View {
	int mouseX = -1, mouseY = -1;
	std::string title = "MENU";
	int titleSpacing = 6;
	std::vector<std::string> notes;
	std::vector<Row> rows;
	endstats::Summary end;
	EndFormat endFormat = EndFormat::Table;
	bool endMenu = false, endMap = false;
	bool ShowEndTable() const { return endFormat != EndFormat::Original && !endMenu && !endMap && !end.rows.empty(); }
	bool ShowBoard() const { return endFormat == EndFormat::Board && ShowEndTable(); }
	std::string question;
	StatsFilters stats;
	std::vector<int> statsPlayers;
	std::shared_ptr<const StatsSnapshot> statsData;
	// Only the screen decorates names. The original players are also used when writing a save.
	std::vector<StatsPlayerInfo> statsRoster;
};

constexpr int kMenuW = 460, kConfirmW = 560, kConfirmH = 220, kStatsW = 1040, kStatsH = 680;
constexpr int kStatsClose = 8;
constexpr int kEndStatistics = 0x1005;
constexpr int kEndQuit = 0x1006, kEndQuitReplay = 0x100b;

// A release belonging to a summary button has already been consumed before this check.
inline bool EndTablePasses(UINT msg, WPARAM wp, bool overControl)
{
	switch (msg) {
	case WM_LBUTTONDOWN:
	case WM_LBUTTONDBLCLK: return !overControl;
	case WM_LBUTTONUP:
	case WM_MOUSEWHEEL:
	case WM_MBUTTONDOWN:
	case WM_MBUTTONDBLCLK:
	case WM_MBUTTONUP: return true;
	case WM_KEYDOWN:
	case WM_KEYUP: return wp == VK_SNAPSHOT;
	default: return false;
	}
}

bool BeginEndTable(ui::PanelRender &r, const View &v, bool cleanFrame = true);
void FinishEndTable(ui::PanelRender &r);
int MenuHeight(const View &v);
void PaintMenu(ui::Painter &p, const View &v);
void PaintConfirm(ui::Painter &p, const View &v);
bool BeginStatisticsWindow(ui::PanelRender &r, const View &v);
void PaintStatistics(ui::Painter &p, const View &v);
void FinishChartDrag(View &v, int mouseX);

}
