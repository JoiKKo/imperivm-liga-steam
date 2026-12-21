// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 THIONG
// Part of Imperivm Resurrected. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#include "check.h"
#include "game/settlementstats.h"

int main()
{
	int game = 0, map = 0, other = 0;
	SettlementStats stats;
	CHECK_EQ(stats.Taken(0), -1);
	stats.Start(&game, &map);
	CHECK_EQ(stats.Taken(0), 0);
	CHECK_EQ(stats.Taken(-1), -1);
	CHECK_EQ(stats.Taken(14), -1);
	CHECK_EQ(stats.Taken(16), -1);
	stats.Transfer(15, 0, 0, true);
	stats.Transfer(0, 0, 500, true);
	stats.Transfer(0, 15, 500, true);
	stats.Transfer(0, -1, 500, true);
	CHECK_EQ(stats.Taken(0), 0);
	stats.Transfer(14, 0, 500, true);
	stats.Transfer(0, 1, 500, true);
	stats.Transfer(1, 0, 600, true);
	CHECK_EQ(stats.Taken(0), 2);
	CHECK_EQ(stats.Taken(1), 1);
	CHECK(stats.Current(&game, &map, 600));
	CHECK(!stats.Current(&game, &map, 599));
	CHECK(!stats.Current(&other, &map, 700));
	CHECK(!stats.Current(&game, &other, 700));
	stats.Transfer(1, 0, 700, false);
	stats.Transfer(1, 0, 800, true);
	CHECK_EQ(stats.Taken(0), -1);
	CHECK_EQ(stats.Taken(1), 1);
	stats.Transfer(0, 1, 500, true);
	CHECK_EQ(stats.Taken(1), -1);
	stats.Start(&game, &map);
	CHECK_EQ(stats.Taken(1), 0);
	stats = {};
	stats.Transfer(15, 0, 1000, true);
	CHECK_EQ(stats.Taken(0), -1);
	return test::Summary("settlementstats");
}
