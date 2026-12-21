// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 THIONG
// Part of Imperivm Resurrected. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#include "check.h"
#include "game/endstats.h"

int main()
{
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
