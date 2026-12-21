// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 THIONG
// Part of Imperivm Resurrected. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#define NOMINMAX
#include "check.h"

#include "ui/warcapture_layout.h"

using namespace gamemenuui;

namespace {
void Visible(const WarOverview &map, int height)
{
	const WarMapLayout l = FitWarMap(map, 868, height);
	CHECK(l.w <= 1920 && l.h <= 1350);
	CHECK(l.w * l.h * 3 < 8 * 1024 * 1024);
	CHECK(std::abs(l.w * map.h - l.h * map.w) <= std::max(map.w, map.h));
	CHECK(l.x > 0 && l.y > 0 && l.panelW > 0 && l.panelH > 0);
	CHECK(l.x + l.panelW <= l.w && l.y + l.panelH <= l.h);
	for (const WarForum &f : map.forums) {
		const int x = l.X(f, map), y = l.Y(f, map);
		CHECK(x >= 0 && x < l.w && y >= 0 && y < l.h);
		CHECK(x + 36 < l.x || x - 36 >= l.x + l.panelW || y + 36 < l.y || y - 36 >= l.y + l.panelH);
	}
}
}

int main()
{
	WarOverview map;
	CHECK_EQ(FitWarMap(map, 868, 436).w, 0);
	map.w = 2048;
	map.h = 1448;
	map.forums = {{700, 555}, {682, 945}, {1373, 554}, {1391, 969}};
	Visible(map, 436);
	map.forums = {{1075, 670}, {1619, 863}, {208, 500}, {863, 212}};
	Visible(map, 436);
	map.w = 1920;
	map.h = 1000;
	map.forums = {{0, 0}, {1919, 999}, {950, 100}, {950, 820}, {20, 960}, {1850, 80}, {1350, 490}, {520, 490}};
	Visible(map, 552);
	const WarMapLayout plain = FitWarMap(map, 868, 0);
	CHECK(plain.w == 1920 && plain.h == 1000 && !plain.panelW && !plain.panelH);
	CHECK_EQ(plain.X(map.forums[1], map), 1919);
	CHECK_EQ(plain.Y(map.forums[1], map), 999);
	return test::Summary("warcapture_layout");
}
