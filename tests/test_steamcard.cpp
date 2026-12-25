// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Imperivm Liga Steam contributors
// Part of Imperivm Liga Steam. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#include "check.h"
#include "ui/steamcard.h"

int main()
{
	using namespace steamcard;
	LeagueLastMatch last;
	CHECK_EQ(Count(0, last, {}), 0);
	CHECK_EQ(Count(0, last, {34, 0}), 1);
	last.durationMs = 1000;
	CHECK_EQ(Count(0, last, {}), 1);
	CHECK_EQ(Count(7, last, {}), 7);
	CHECK_EQ(RowHeight(false), 56);
	CHECK_EQ(RowHeight(true), 94);
	CHECK(3 * RowHeight(false) < 184);
	CHECK(2 * RowHeight(true) < 248);
	// The panel ranges from 400 to 537, less margins and the optional scrollbar.
	for (int width = 312; width <= 489; ++width) {
		for (int chip : {86, 102, 124}) {
			for (int duration : {12, 42, 75, 96}) {
				const auto c = Header(width, chip, duration);
				CHECK(c.nameX > chip && c.nameW >= 60);
				CHECK(c.nameX + c.nameW < c.timeX);
				CHECK(c.timeW >= duration && c.timeX + c.timeW == width);
			}
		}
		for (int left : {12, 80, 145, 355}) for (int right : {12, 80, 145, 355}) {
			const auto pair = Civs(width, left, right, 22);
			CHECK(pair.left > 0 && pair.right > 0);
			CHECK(pair.left + pair.middle + pair.right <= width);
			CHECK(pair.left <= left && pair.right <= right);
			if (left + 38 + right <= width) CHECK(pair.left == left && pair.right == right);
		}
	}
	return test::Summary("steamcard");
}
