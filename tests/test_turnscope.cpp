// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Imperivm Resurrected contributors
// Part of Imperivm Resurrected. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#include "check.h"
#include "net/turnscope.h"

namespace {
void CheckAccess(int visibility, bool password)
{
	OnlineRoom room;
	room.id = room.info.id = 42;
	room.info.visibility = visibility;
	room.info.password = password;
	CHECK(turns::CanChooseMode(room));
	CHECK(!turns::EligibleRoom(room));
	room.transfer.key = "switch";
	CHECK(!turns::CanChooseMode(room));
	room.transfer.key.clear();
	room.info.coordinatedTurns = true;
	CHECK(turns::EligibleRoom(room));
	room.info.specLobby = 77;
	room.info.specDelay = 30;
	CHECK(turns::EligibleRoom(room));
	room.info.watching = 3;
	room.info.spectators = 4;
	room.info.playing = true;
	CHECK(!turns::CanChooseMode(room));
	CHECK(turns::EligibleRoom(room));
	const auto excluded = [&](auto change) {
		auto r = room;
		change(r);
		CHECK(!turns::EligibleRoom(r));
		r.info.playing = false;
		CHECK(!turns::CanChooseMode(r));
	};
	excluded([](auto &r) { r.id = 0; });
	excluded([](auto &r) { r.info.visibility = 2; });
	excluded([](auto &r) { r.info.visibility = -1; });
	excluded([](auto &r) { r.info.lan = true; });
	excluded([](auto &r) { r.info.leagueTag = "ranked:123"; });
	excluded([](auto &r) { r.info.leagueTag = "tournament:123"; });
	excluded([](auto &r) { r.info.mode = "WAR CLANS 0 ж∑ΩŦж"; });
	excluded([](auto &r) { r.info.mode = "WAR CLANS 1 Alpha Beta"; });
	excluded([](auto &r) { r.info.dropAi = true; });
	excluded([](auto &r) { r.info.saveName = "save"; });
	excluded([](auto &r) { r.info.spectate = true; });
	excluded([](auto &r) { r.info.specLobby = r.id; });
	excluded([](auto &r) { r.info.specOnly = true; });
	excluded([](auto &r) { r.contentSync = true; });
	room.info.specLobby = 0;
	CHECK(turns::EligibleRoom(room));
	excluded([](auto &r) { r.info.spectate = true; });
	excluded([](auto &r) { r.info.specOnly = true; });
}
}

int main()
{
	for (unsigned local = 0; local < turns::kSeats; ++local) {
		const unsigned me = 1u << local;
		const unsigned other = 1u << ((local + 1) % turns::kSeats);
		CHECK(turns::OnlyLocalHuman(local, 0, me));
		CHECK(!turns::OnlyLocalHuman(local, other, me | other));
		CHECK(!turns::OnlyLocalHuman(local, 0, me | other));
		CHECK(!turns::OnlyLocalHuman(local, other, me));
		CHECK(!turns::OnlyLocalHuman(local, 0, 0));
	}
	CHECK(!turns::OnlyLocalHuman(turns::kSeats, 0, 0));
	const auto old = turns::ModeKey(false, 20, 1);
	const auto on = turns::ModeKey(true, 20, 2);
	const auto off = turns::ModeKey(false, 20, 3);
	CHECK(turns::ModeConfirmed("", nullptr));
	CHECK(!turns::ModeConfirmed(on, nullptr));
	CHECK(turns::ModeConfirmed(on, on.c_str()));
	CHECK(!turns::ModeConfirmed(off, old.c_str()));
	CHECK(!turns::ModeConfirmed(off, on.c_str()));
	CHECK(!turns::ModeConfirmed(off, turns::ModeKey(false, 90, 3).c_str()));
	CHECK(turns::ModeConfirmed(off, off.c_str()));
	CheckAccess(0, false);
	CheckAccess(0, true);
	CheckAccess(1, false);
	return test::Summary("turnscope");
}
