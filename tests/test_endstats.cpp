// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 THIONG
// Part of Imperivm Liga Steam. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#define NOMINMAX
#include "check.h"
#include "game/endstats.h"
#include "game/unitproduction.h"
#include "ui/gamemenuui_view.h"

static void TestSummary()
{
	using namespace gamemenuui;
	View v;
	CHECK(!v.ShowEndTable());
	v.end.rows.resize(4);
	for (int i = 0; i < 4; ++i) {
		v.end.rows[i].player.index = i;
		v.end.rows[i].player.team = i % 2;
	}
	v.end.GroupTeams();
	CHECK_EQ(v.end.rows[1].player.index, 2);
	CHECK_EQ(v.end.rows[2].player.index, 1);
	CHECK(!v.end.TeamBreak(0));
	CHECK(!v.end.TeamBreak(1));
	CHECK(v.end.TeamBreak(2));
	CHECK(!v.end.TeamBreak(3));
	CHECK(v.ShowEndTable());
	CHECK(EndTablePasses(WM_LBUTTONDOWN, 0, false));
	CHECK(EndTablePasses(WM_LBUTTONDBLCLK, 0, false));
	CHECK(!EndTablePasses(WM_LBUTTONDOWN, 0, true));
	CHECK(!EndTablePasses(WM_LBUTTONDBLCLK, 0, true));
	CHECK(EndTablePasses(WM_LBUTTONUP, 0, true));
	CHECK(EndTablePasses(WM_MOUSEWHEEL, 0, false));
	CHECK(EndTablePasses(WM_MOUSEWHEEL, MK_CONTROL, true));
	CHECK(EndTablePasses(WM_MBUTTONDOWN, 0, false));
	CHECK(EndTablePasses(WM_MBUTTONUP, 0, true));
	CHECK(!EndTablePasses(WM_RBUTTONDOWN, 0, false));
	CHECK(!EndTablePasses(WM_KEYUP, VK_ESCAPE, false));
	CHECK(EndTablePasses(WM_KEYUP, VK_SNAPSHOT, false));
	v.endMenu = true;
	CHECK(!v.ShowEndTable());
}

static void TestUnitProduction()
{
	int game = 0, other = 0;
	const char archers[] = "Archer", spears[] = "Spearman";
	UnitProduction p, rival;
	CHECK(!p.MostUsed(&game, 0).type);
	p.Observe(&game, archers, 0, 1);
	p.Observe(&game, spears, 1, 1);
	CHECK(p.MostUsed(&game, 1).type == archers);
	p.Observe(&game, spears, 1, 2);
	CHECK(p.MostUsed(&game, 2).type == archers);
	p.Observe(&game, spears, 2, 3);
	rival.Observe(&game, archers, 0, 1);
	CHECK(rival.MostUsed(&game, 1).type == archers);
	CHECK(p.MostUsed(&game, 3).type == spears);
	CHECK_EQ(p.MostUsed(&game, 3).count, 2u);
	CHECK(!p.MostUsed(&other, 3).type);
	CHECK(!p.MostUsed(&game, 4).type);
	p.Observe(&game, archers, 4, 5);
	CHECK(!p.MostUsed(&game, 5).type);
	p.Observe(&game, spears, 0, 1);
	p.Observe(&game, archers, 0, 1);
	CHECK(p.MostUsed(&game, 1).type == archers);
	p.Clear();
	p.Observe(&game, spears, 1, 2);
	CHECK(!p.MostUsed(&game, 2).type);
	p.Observe(&game, archers, 0, 2);
	CHECK(!p.MostUsed(&game, 2).type);
}

int main()
{
	TestSummary();
	TestUnitProduction();
	using namespace endstats;
	std::vector<StatsLivePlayer> live(4);
	live[0].state = 2;
	live[1].state = 3;
	live[2].info.local = true;
	live[2].state = 3;
	CHECK(LocalResult(live, false) == Result::Victory);
	CHECK(LocalResult(live, true) == Result::Unknown);
	live[2].state = 2;
	CHECK(LocalResult(live, false) == Result::Defeat);
	live[2].state = 1;
	CHECK(LocalResult(live, false) == Result::Unknown);
	live[2].state = 0;
	CHECK(LocalResult(live, false) == Result::Unknown);
	live[2].state = 3;
	live[2].playable = false;
	CHECK(LocalResult(live, false) == Result::Unknown);
	CHECK(LocalResult({}, false) == Result::Unknown);
	CHECK(Ratio(2, 3) == "0.67");
	CHECK(Ratio(401, 100) == "4.01");
	CHECK(Ratio(0, 0) == "—");
	CHECK(Ratio(4, 0) == "∞");
	std::vector<Row> rows(3);
	rows[0].recorded = rows[1].recorded = true;
	rows[0].sample.values[kStatScore] = 100;
	rows[1].sample.values[kStatScore] = 81;
	rows[2].sample.values[kStatScore] = 400;
	MarkMvp(rows);
	CHECK(!rows[0].mvp && !rows[1].mvp);
	rows[1].result = Result::Victory;
	MarkMvp(rows);
	CHECK(!rows[0].mvp && rows[1].mvp && !rows[2].mvp);
	CHECK_EQ(rows[1].sample.values[kStatScore], 81);
	rows[1].sample.values[kStatScore] = 80;
	MarkMvp(rows);
	CHECK(rows[0].mvp && rows[1].mvp);
	CHECK(Grouped(41612) == "41.612");
	CHECK(Grouped(117417) == "117.417");
	CHECK(Grouped(-1) == "—");
	CHECK(Grouped(1000000) == "1.000.000");
	CHECK(Ratio(95, 94) == "1.01");
	CHECK(Ratio(307, 62) == "4.95");
	rows[0].sample.values[kStatKilled] = 95;
	rows[1].sample.values[kStatKilled] = 307;
	rows[0].sample.values[kStatLost] = 94;
	rows[1].sample.values[kStatLost] = 62;
	rows[0].settlements = 9;
	rows[1].settlements = 21;
	CHECK(Leads(rows, rows[1], Kills));
	CHECK(Leads(rows, rows[0], Losses));
	CHECK(Leads(rows, rows[1], KillRatio));
	CHECK(Leads(rows, rows[1], Captures));
	CHECK(!Leads(rows, rows[1], Losses));
	CHECK(!Leads(rows, rows[2], Losses));
	CHECK(!Leads(rows, rows[1], Gold));
	return test::Summary("endstats");
}
