// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 THIONG
// Part of Imperivm Liga Steam. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#include "check.h"
#include <string>
#include "game/playerpov_sample.h"

static void CrossMapPov()
{
	using namespace povcapture;
	alignas(int) char dialog[0x14] = {}, visible[0x638] = {};
	At<int>(dialog, 4) = 80;
	At<int>(dialog, 8) = 40;
	At<int>(dialog, 0xc) = 880;
	At<int>(dialog, 0x10) = 640;
	At<int>(visible, 0x628) = -80;
	At<int>(visible, 0x62c) = -40;
	At<int>(visible, 0x630) = 15920;
	At<int>(visible, 0x634) = 7960;
	Rect classic, map;
	CHECK(!ClassicMapRects(nullptr, visible, classic, map));
	CHECK(!ClassicMapRects(dialog, nullptr, classic, map));
	CHECK(ClassicMapRects(dialog, visible, classic, map));

	// A click on a 4:3 classic bitmap seen from a 16:9 animated overview, then the reverse.
	const Rect animated{0, 0, 1600, 900};
	PlayerPovView view;
	view.wholeMap = view.strategicMap = true;
	CHECK(view.CanProject(PovSpace::Map, false));
	CHECK(!view.CanProject(PovSpace::Hud, false));
	CHECK(view.CanProject(PovSpace::Hud, true));
	int px = 0, py = 0, x = 0, y = 0;
	CHECK(Project(classic, map, 280, 490, px, py));
	CHECK(px == 3920 && py == 5960);
	CHECK(Project(map, animated, px, py, x, y));
	CHECK(x == 400 && y == 675);
	view.strategicMap = false;
	CHECK(view.CanProject(PovSpace::Map, true));
	CHECK(!view.CanProject(PovSpace::Hud, true));
	CHECK(!view.CanProject(PovSpace::Bar, true));
	CHECK(Project(animated, map, x, y, px, py));
	CHECK(Project(map, classic, px, py, x, y));
	CHECK(x == 280 && y == 490);
	CHECK(Project(classic, map, 880, 640, px, py) && px == 15920 && py == 7960);
	CHECK(Project(map, classic, -80, -40, x, y) && x == 80 && y == 40);
	CHECK(!Project(classic, map, 79, 40, px, py));
	CHECK(!Project(map, classic, 15921, 100, x, y));
	At<int>(dialog, 0xc) = 80;
	CHECK(!ClassicMapRects(dialog, visible, classic, map));
}

int main()
{
	using namespace povcapture;
	CrossMapPov();
	alignas(void *) char object[0x158] = {};
	const char player = 1, opponent = 2;
	using Kind = PovSelectionKind;
	At<const char *>(object, 0x70) = &player;
	At<int>(object, 0xc0) = 100;
	At<int>(object, 0xc8) = 200;
	auto kind = [&] { return SelectedObject(object, &player).kind; };
	CHECK(SelectedObject(nullptr, &player).kind == Kind::None);
	At<unsigned>(object, 0x2c) = 0x80800001; // Outpost, town hall and barracks have no unit holder field.
	CHECK(kind() == Kind::Building);
	CHECK(SelectedObject(object, &player).maximum == 200);
	CHECK(SelectedObject(object, &opponent).kind == Kind::None);
	CHECK(SelectedObject(object, nullptr).kind == Kind::None);
	auto building = [](const std::string &base) {
		return BuildingKind([&](const char *name) { return name == base; });
	};
	CHECK(building("Outpost") == Kind::Fort);
	CHECK(building("BaseTownhall") == Kind::Forum);
	CHECK(building("BaseBarracks") == Kind::Barracks);
	CHECK(building("BaseVillage") == Kind::Village);
	CHECK(building("Tower") == Kind::Building);
	At<unsigned>(object, 0x2c) |= 0x200000;
	CHECK(kind() == Kind::None);
	At<unsigned>(object, 0x2c) = 0x400001;
	At<uint16_t>(object, 0x154) = 0xffff;
	CHECK(kind() == Kind::Unit);
	CHECK(SelectedObject(object, &opponent).kind == Kind::None);
	At<uint16_t>(object, 0x154) = 12;
	CHECK(kind() == Kind::None);
	At<unsigned>(object, 0x2c) = 0x81420001;
	CHECK(kind() == Kind::Hero && SelectedObject(object, &player).held);
	At<uint16_t>(object, 0x154) = 0xffff;
	CHECK(kind() == Kind::Hero && !SelectedObject(object, &player).held);
	At<unsigned>(object, 0x2c) = 0x1000000;
	CHECK(kind() == Kind::Hero);
	At<unsigned>(object, 0x2c) |= 0x200000;
	CHECK(kind() == Kind::None);
	At<unsigned>(object, 0x2c) = 0x8400001;
	CHECK(kind() == Kind::None);
	At<unsigned>(object, 0x2c) = 0x400001;
	At<int>(object, 0xc0) = 0;
	CHECK(kind() == Kind::None);
	At<unsigned>(object, 0x2c) = 0x80800001;
	CHECK(kind() == Kind::None);

	const Rect fraction{0, 0, 65535, 65535};
	const Rect source{0, 0, 2559, 1439}, viewer{0, 0, 1279, 719};
	int fx = 0, fy = 0, x = 0, y = 0;
	CHECK(Project(source, fraction, 2559, 1439, fx, fy));
	CHECK(Project(fraction, viewer, fx, fy, x, y));
	CHECK_EQ(x, 1279);
	CHECK_EQ(y, 719);
	CHECK(!Project(source, fraction, 2560, 0, fx, fy));
	CHECK(!Project(source, fraction, 100, -1, fx, fy));

	const Rect sourceBar{40, 900, 439, 999}, viewerBar{50, 700, 849, 799};
	CHECK(Project(sourceBar, fraction, 240, 950, fx, fy));
	CHECK(Project(fraction, viewerBar, fx, fy, x, y));
	CHECK_EQ(x, 451);
	CHECK_EQ(y, 750);
	AnchorCommand({445, 730, 465, 770}, x, y);
	CHECK_EQ(x, 451);
	CHECK_EQ(y, 750);
	AnchorCommand({500, 710, 524, 740}, x, y);
	CHECK_EQ(x, 512);
	CHECK_EQ(y, 725);

	const Rect sourceMap{-100, 400, 2459, 1839}, viewerMap{540, 760, 1819, 1479};
	CHECK(Project(source, sourceMap, 1300, 600, fx, fy));
	CHECK(Project(viewerMap, viewer, fx, fy, x, y));
	CHECK_EQ(x, 660);
	CHECK_EQ(y, 240);
	CHECK(!Project(viewerMap, viewer, sourceMap.left, sourceMap.top, x, y));

	Samples samples;
	std::vector<PlayerPovFrame> out;
	PlayerPovFrame state;
	state.clock = 10000;
	state.cursor = {PovSpace::Map, 1200, 1000};
	uint16_t handles[] = {15, 2, 3, 2};
	CHECK(samples.PollDue(100));
	samples.Observe(state, handles, 4, out);
	CHECK_EQ(out.size(), size_t{1});
	CHECK(out.back().hasSelection);
	CHECK((out.back().selection == std::vector<uint16_t>{2, 3, 15}));
	CHECK(!samples.PollDue(164));
	CHECK(samples.PollDue(165));
	out.clear();
	uint16_t rearranged[] = {3, 15, 2};
	samples.Observe(state, rearranged, 3, out);
	CHECK(out.empty());

	// The game clock is paused. Native clicks and selection changes still get recorded in order.
	PlayerPovFrame click = state;
	click.cursor = {PovSpace::Bar, 6000, 500, 11};
	click.click = PovClick::Left;
	samples.Click(click);
	click.click = PovClick::Right;
	click.cursor.command = 12;
	samples.Click(click);
	samples.TakeClicks(out);
	samples.Observe(state, handles, 0, out);
	CHECK_EQ(out.size(), size_t{3});
	CHECK(out[0].click == PovClick::Left && out[1].click == PovClick::Right);
	CHECK(out[0].clock == state.clock && out[1].clock == state.clock);
	CHECK(out[2].cursor.space == PovSpace::Map && out[2].hasSelection && out[2].selection.empty());
	out.clear();
	state.cursor = click.cursor;
	samples.Observe(state, handles, 0, out);
	state.cursor.command = 13;
	samples.Observe(state, handles, 0, out);
	CHECK_EQ(out.size(), size_t{2});
	CHECK_EQ(out.back().cursor.command, 13);

	out.clear();
	state.clock += 1999;
	samples.Observe(state, handles, 0, out);
	CHECK(out.empty());
	state.clock++;
	samples.Observe(state, handles, 0, out);
	CHECK_EQ(out.size(), size_t{1});
	CHECK(out.back().hasSelection);
	state.cursor = {};
	samples.Observe(state, handles, 0, out);
	CHECK(out.back().cursor.space == PovSpace::Hidden);
	out.clear();
	state.strategicMap = true;
	samples.Observe(state, handles, 0, out);
	CHECK_EQ(out.size(), size_t{1});
	CHECK(out.back().strategicMap && !out.back().hasSelection);
	samples.Observe(state, handles, 0, out);
	CHECK_EQ(out.size(), size_t{1});
	state.strategicMap = false;
	samples.Observe(state, handles, 0, out);
	CHECK_EQ(out.size(), size_t{2});
	CHECK(!out.back().strategicMap);
	return test::Summary("playerpovcapture");
}
