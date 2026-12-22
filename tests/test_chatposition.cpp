// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 JoiKKo
// Part of Imperivm Liga Steam. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#include "ui/chatposition.h"
#include "check.h"
#include <vector>

int main()
{
	using namespace mpui_impl;
	struct Row { int y; };
	std::vector<Row> rows{{0}, {20}, {40}, {60}, {80}};
	ChatPositions chats;
	auto &rooms = chats.Select(kRoomsChatLog);
	rooms.Place(rows, 100, 40, 5, 1, true);
	CHECK_EQ(rooms.readThrough, 5u);
	rooms.scroll = 35;
	rooms.wheelRest = 40;
	rooms.Place(rows, 100, 40, 5, 1, true);
	auto &league = chats.Select(kLeagueChatLog);
	league.Place(rows, 100, 40, 10, 1, false);
	CHECK_EQ(league.readThrough, 0u);
	CHECK_EQ(league.wheelRest, 0);
	league.Place(rows, 100, 40, 11, 1, true);
	CHECK_EQ(league.readThrough, 11u);
	CHECK_EQ(chats.Select(kRoomsChatLog).wheelRest, 40);
	CHECK_EQ(chats.Current().scroll, 35);

	// The first row expired, the new last row is taller. Keep row 2 five pixels above the viewport.
	rooms.Place(rows, 110, 40, 6, 1, true);
	CHECK_EQ(rooms.scroll, 65);
	CHECK_EQ(rooms.readThrough, 5u);
	rooms.Place(rows, 110, 40, 7, 1, true);
	CHECK_EQ(rooms.scroll, 70);
	rooms.Bottom();
	rooms.Place(rows, 110, 40, 8, 1, false);
	CHECK_EQ(rooms.readThrough, 5u);
	rooms.Place(rows, 110, 40, 8, 1, true);
	CHECK_EQ(rooms.readThrough, 8u);
	CHECK_EQ(rooms.wheelRest, 0);
	CHECK_EQ(league.readThrough, 11u);

	rows.clear();
	for (int i = 0; i < 60; ++i) rows.push_back({i * 20});
	const uint64_t tail = uint64_t{1} << 32;
	league.Place(rows, 1200, 200, tail, 1, true);
	league.scroll = 500;
	league.Place(rows, 1200, 200, tail, 1, true);
	league.Place(rows, 1200, 200, tail + 3, 1, true);
	CHECK_EQ(league.scroll, 560);
	CHECK_EQ(league.readThrough, tail);
	league.scroll -= 40;
	league.Place(rows, 1200, 180, tail + 4, 1, true);
	CHECK_EQ(league.scroll, 560);
	league.Place(rows, 1200, 180, tail + 70, 1, true);
	CHECK_EQ(league.scroll, 1020);
	league.Place(rows, 1200, 180, tail + 75, 2, false);
	CHECK_EQ(league.scroll, 0);
	CHECK_EQ(league.readThrough, 0u);
	league.Place(rows, 1200, 180, tail + 75, 2, true);
	CHECK_EQ(league.readThrough, tail + 75);

	auto &match = chats.Select(100);
	match.Place(rows, 1200, 200, 60, 0, true);
	match.scroll = 300;
	match.Place(rows, 1220, 200, 61, 0, true);
	CHECK_EQ(match.scroll, 320);
	CHECK_EQ(chats.Select(kRoomsChatLog).readThrough, 8u);
	CHECK_EQ(chats.Select(100).scroll, 320);
	CHECK_EQ(chats.Select(101).scroll, 0);
	CHECK_EQ(chats.Current().readThrough, 0u);
	return test::Summary("chatposition");
}
