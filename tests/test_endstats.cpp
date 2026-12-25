// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 THIONG
// Part of Imperivm Liga Steam. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#define NOMINMAX
#include "check.h"
#include "core/config.h"
#include "game/combatstats.h"
#include "game/endstats.h"
#include "game/heropeaks.h"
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

static void TestHeroLevels()
{
	alignas(8) char game[layout::kGamePlayers + layout::kPlayerSize * layout::kPlayerCount] = {};
	alignas(8) char map[0xc4] = {}, cells[128 * 0x1c] = {};
	alignas(8) char army[4][0x188] = {};
	const char first[] = "HeroOne", second[] = "HeroTwo", soldier[] = "Infantry", enemy[] = "Rival";
	const char *classes[] = {first, second, soldier, enemy};
	At<char *>(map, 0x24) = cells;
	At<int>(map, 0xc0) = 255;
	At<unsigned>(cells, 0x10) = 0x1400000;
	At<char *>(cells, 8) = army[0];
	for (int i = 0; i < 4; ++i) {
		char *owner = layout::PlayerAt(game, i == 3 ? 7 : 0);
		At<int>(owner, layout::kPlayerId) = i == 3 ? 7 : 0;
		At<char *>(army[i], 0x70) = owner;
		At<unsigned>(army[i], 0x2c) = i == 2 ? 0x400000 : 0x1400000;
		At<const char *>(army[i], 0x3c) = classes[i];
		At<int>(army[i], 0x184) = i < 2 ? 10 : 55;
		At<int>(army[i], 0x180) = 100 + i;
		if (i < 3) At<char *>(army[i], 0x34) = army[i + 1];
	}
	HeroPeaks peaks;
	peaks.Observe(game, map, 1000, false);
	CHECK(peaks.Best(0).type == second);
	CHECK_EQ(peaks.Best(0).level, 10);
	CHECK(peaks.Best(7).type == enemy);
	CHECK(!peaks.Best(1).type && !peaks.Best(-1).type && !peaks.Best(16).type);
	At<int>(army[0], 0x184) = 11;
	peaks.Observe(game, map, 1020, false);
	CHECK(peaks.Best(0).type == second);
	peaks.Observe(game, map, 1020, true);
	CHECK(peaks.Best(0).type == first);
	At<char *>(cells, 8) = army[1];
	peaks.Observe(game, map, 1550, false);
	CHECK_EQ(peaks.Best(0).level, 11);
	peaks.Observe(game, map, 200, false);
	CHECK_EQ(peaks.Best(0).level, 10);
	peaks.Clear();
	CHECK(!peaks.Best(0).type);
}

static void TestBoard()
{
	using namespace endstats;
	gamemenuui::View v;
	CHECK(Config{}.endFormat == EndFormat::Table);
	CHECK(v.endFormat == EndFormat::Table);
	CHECK(EndFormatFromIndex(-1) == EndFormat::Table);
	CHECK(EndFormatFromIndex(0) == EndFormat::Table);
	CHECK(EndFormatFromIndex(3) == EndFormat::Table);
	v.endFormat = EndFormatFromIndex(1);
	CHECK(!v.ShowBoard());
	CHECK(!v.end.Featured());
	v.end.rows.resize(8);
	for (int i = 0; i < 8; ++i) {
		auto &row = v.end.rows[i];
		row.player.index = i;
		row.player.team = i % 2 ? 7 : 2;
		row.player.local = i == 4;
		row.sample.values[kStatDamageDealt] = 1000000000;
		row.settlements = i;
		row.recorded = true;
	}
	CHECK(v.ShowBoard() && v.ShowEndTable());
	CHECK_EQ(v.end.Featured()->player.index, 4);
	v.endMap = true;
	CHECK(!v.ShowBoard() && !v.ShowEndTable());
	v.endMap = false;
	v.endFormat = EndFormatFromIndex(2);
	CHECK(!v.ShowBoard() && !v.ShowEndTable());
	v.end.rows[3].mvp = v.end.rows[6].mvp = true;
	v.end.GroupTeams();
	CHECK_EQ(v.end.Featured()->player.index, 3);
	auto groups = Teams(v.end);
	CHECK_EQ(groups.size(), 2u);
	CHECK(groups[1].local && !groups[0].local);
	CHECK_EQ(groups[0].id, 7);
	CHECK(groups[1].captures == 12);
	CHECK(groups[0].captures == 16);
	CHECK(Grouped(groups[0].damage) == "4.000.000.000");
	CHECK_EQ(ShareWidth(810, groups[0].damage, groups[1].damage), 405);
	CHECK_EQ(ShareWidth(810, 0, 0), 405);
	CHECK_EQ(ShareWidth(810, 1, 2), 270);
	CHECK_EQ(ShareWidth(810, 0, 2), 0);
	CHECK_EQ(ShareWidth(810, 2, 0), 810);
	v.end.rows[0].recorded = false;
	v.end.rows[0].settlements = -1;
	groups = Teams(v.end);
	CHECK(groups[1].captures == -1);
	CHECK(groups[1].damage == -1);
	CHECK_EQ(ShareWidth(810, -1, 3), 405);
	for (auto &row : v.end.rows) row.player.team = row.player.index;
	v.end.GroupTeams();
	CHECK_EQ(Teams(v.end).size(), 8u);
}

static endstats::Row ScoredPlayer(int damage, int kills, int killedHealth, int captures, int losses, int lostHealth)
{
	endstats::Row r;
	r.recorded = true;
	r.sample.values[kStatDamageDealt] = damage;
	r.sample.values[kStatKilled] = kills;
	r.health = {killedHealth, lostHealth};
	r.settlements = captures;
	r.sample.values[kStatLost] = losses;
	return r;
}

static void TestIRResumenCounters()
{
	using namespace combatstats;
	using namespace endstats;
	CHECK(Classify("2 [CM] COMPETITIVE CONQUEST.VS") == Mode::Competitive);
	CHECK(Classify("3 [CM] competitive tempo") == Mode::Competitive);
	CHECK(Classify("1 Elimination") == Mode::Other);
	CHECK(Classify("") == Mode::Unknown && Classify("**Invalid**") == Mode::Unknown);
	std::vector<Row> rows = {ScoredPlayer(100, 50, 100, 2, 1, 100), ScoredPlayer(100, 1, 100, 2, 50, 100)};
	MarkMvp(rows);
	CHECK(rows[0].mvp && !rows[1].mvp);
	const auto lookup = [](const std::string &key) {
		if (key == "/game/Player8/EEE_TotUnitsKilled") return 0;
		if (key == "/game/Player8/EEE_TotUnitsDeath") return 15;
		if (key == "/game/Player1/EEE_TotUnitsKilled") return 18;
		if (key == "/game/Player1/EEE_TotUnitsDeath") return 0;
		return -1;
	};
	auto &a = rows[0].sample.values;
	auto &b = rows[1].sample.values;
	CHECK(ReadPair("game", 4, 7, lookup, a[kStatKilled], a[kStatLost]));
	CHECK(ReadPair("game", 4, 0, lookup, b[kStatKilled], b[kStatLost]));
	CHECK(a[kStatKilled] == 0 && a[kStatLost] == 15 && b[kStatKilled] == 18 && b[kStatLost] == 0);
	CHECK(Ratio(a[kStatKilled], a[kStatLost]) == "0.00" && Ratio(b[kStatKilled], b[kStatLost]) == "∞");
	MarkMvp(rows);
	CHECK(!rows[0].mvp && rows[1].mvp && rows[1].mvpHundredths == 10000);
	int kills = 9, deaths = 5;
	CHECK(!ReadPair("game", 4, 0, [](const char *) { return 0; }, kills, deaths));
	CHECK(!ReadPair("game", 4, 0, [](const std::string &key) { return key.back() == 'd' ? 8 : -1; }, kills, deaths));
	CHECK(!ReadPair("game", 4, -1, lookup, kills, deaths));
	CHECK(!ReadPair("game", 4, 16, lookup, kills, deaths));
	CHECK(!ReadPair(nullptr, 4, 0, lookup, kills, deaths));
	CHECK(!ReadPair("game", 201, 0, lookup, kills, deaths));
	CHECK(!ReadPair("ga\nm", 4, 0, lookup, kills, deaths));
	CHECK(kills == 9 && deaths == 5);
}

static void TestMvp()
{
	using namespace endstats;
	// Five-way match at 157438 ms. The local player lost while the four AI players were still playing.
	Summary match;
	match.rows = {ScoredPlayer(3095, 15, 2800, 1, 0, 0), ScoredPlayer(1740, 4, 500, 2, 0, 0),
		ScoredPlayer(1536, 1, 400, 0, 15, 3080), ScoredPlayer(777, 2, 400, 1, 1, 200),
		ScoredPlayer(2157, 2, 800, 1, 1, 200)};
	auto &rows = match.rows;
	rows[0].result = Result::Defeat;
	rows[0].player.local = true;
	rows[0].mostUsedCount = 100;
	rows[2].sample.values[kStatScore] = 9000;
	rows[2].mostUsedCount = 300;
	MarkMvp(rows);
	const int scores[] = {8500, 7570, 2567, 5049, 6083};
	const char *labels[] = {"85", "76", "26", "50", "61"};
	for (int i = 0; i < 5; ++i) {
		CHECK_EQ(rows[i].mvpHundredths, scores[i]);
		CHECK(MvpNumber(rows[i]) == labels[i]);
		CHECK(rows[i].mvp == (i == 0));
	}
	CHECK(match.Featured() == &rows[0]);
	CHECK_EQ(rows[2].sample.values[kStatScore], 9000);
	CHECK_EQ(rows[0].mostUsedCount, 100u);

	rows.assign(2, ScoredPlayer(74000, 50, 50000, 6, 40, 30000));
	rows[0].result = Result::Victory;
	rows[1].result = Result::Defeat;
	MarkMvp(rows);
	CHECK_EQ(rows[0].mvpHundredths, 10000);
	CHECK_EQ(rows[1].mvpHundredths, 8104);
	CHECK(rows[0].mvp && !rows[1].mvp);
	rows[1].result = Result::Victory;
	MarkMvp(rows);
	CHECK(rows[0].mvp && rows[1].mvp);

	rows = {ScoredPlayer(100, 0, 0, 0, 0, 0), ScoredPlayer(50, 10, 0, 0, 0, 0)};
	MarkMvp(rows);
	CHECK_EQ(rows[0].mvpHundredths, 5000);
	CHECK_EQ(rows[1].mvpHundredths, 5000);
	CHECK(rows[0].mvp && !rows[1].mvp);
	rows[1] = ScoredPlayer(80, 0, 0, 0, 0, 0);
	rows[1].result = Result::Victory;
	MarkMvp(rows);
	CHECK(rows[0].mvp && rows[1].mvp);
	rows.assign(2, ScoredPlayer(1000, 10, 1000, 1, 0, 0));
	rows[0].sample.values[kStatDamageDealt] = 999;
	MarkMvp(rows);
	CHECK(MvpNumber(rows[0]) == "100" && MvpNumber(rows[1]) == "100");
	CHECK(!rows[0].mvp && rows[1].mvp);
	rows[0].settlements = -1;
	MarkMvp(rows);
	CHECK(!rows[0].mvp && !rows[1].mvp);
	CHECK(MvpNumber(rows[0]) == "—" && MvpNumber(rows[1]) == "—");
	rows.assign(2, ScoredPlayer(0, 0, 0, 0, 0, 0));
	rows.emplace_back();
	MarkMvp(rows);
	CHECK(rows[0].mvp && rows[1].mvp && !rows[2].mvp);
	CHECK_EQ(rows[0].mvpHundredths, 3000);
	CHECK(MvpNumber(rows[2]) == "—");
	rows.resize(1);
	MarkMvp(rows);
	CHECK(!rows[0].mvp && MvpNumber(rows[0]) == "0");
}

int main()
{
	TestIRResumenCounters();
	TestMvp();
	TestBoard();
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
	CHECK(!Leads(rows, rows[0], Losses));
	CHECK(Leads(rows, rows[1], KillRatio));
	CHECK(Leads(rows, rows[1], Captures));
	CHECK(Leads(rows, rows[1], Losses));
	rows[0].sample.values[kStatLost] = 62;
	CHECK(!Leads(rows, rows[1], Losses));
	CHECK(!Leads(rows, rows[2], Losses));
	CHECK(!Leads(rows, rows[1], Gold));
	TestHeroLevels();
	return test::Summary("endstats");
}
