// SPDX-License-Identifier: GPL-3.0-or-later
// Part of Imperivm Liga Steam. See LICENSE and ADDITIONAL-PERMISSION.md.
#include "check.h"
#include "game/gamespeed.h"

int main()
{
	for (int step = 0; step <= 100; ++step) {
		const int pace = step * 0x8fd / 100 + 700;
		CHECK_EQ(gamespeed::Percent(pace), (pace / 10 + 2) / 5 * 5);
	}

	char time[128];
	for (const int pace : {700, 1000, 1400, 1699, 2000, 2500, 3000, 3001}) {
		strcpy_s(time, "Tiempo de juego: 00:00:01");
		gamespeed::AppendToClock(time, sizeof(time), pace);
		CHECK_EQ(std::string(time), "Tiempo de juego: 00:00:01  (" + std::to_string(gamespeed::Percent(pace)) + "%)");
	}
	CHECK_EQ(gamespeed::Percent(1699), 170);
	CHECK_EQ(gamespeed::Percent(3001), 300);
	char english[64] = "Game time: 01:23:59";
	gamespeed::AppendToClock(english, sizeof(english), 1000);
	CHECK_EQ(std::string(english), "Game time: 01:23:59  (100%)");
	char italian[64] = "Tempo di gioco: 00:03:21";
	gamespeed::AppendToClock(italian, sizeof(italian), 700);
	CHECK_EQ(std::string(italian), "Tempo di gioco: 00:03:21  (70%)");

	char exact[sizeof("00:00:00  (300%)")] = "00:00:00";
	for (int invalid : {-1, 0, 699, 3002}) gamespeed::AppendToClock(exact, sizeof(exact), invalid);
	gamespeed::AppendToClock(exact, sizeof(exact) - 1, 3000);
	CHECK_EQ(std::string(exact), "00:00:00");
	gamespeed::AppendToClock(exact, sizeof(exact), 3000);
	CHECK_EQ(std::string(exact), "00:00:00  (300%)");
	char empty[24] = {};
	gamespeed::AppendToClock(empty, sizeof(empty), 1700);
	CHECK_EQ(std::string(empty), "");
	return test::Summary("gamespeed");
}
