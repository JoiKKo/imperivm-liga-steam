// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 THIONG
// Part of Imperivm Resurrected. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#include "check.h"

#include <cstdint>
#include <set>
#include <string>
#include <vector>

#include "core/warclans.h"

namespace {

constexpr uint64_t kLeader = 76561198000000001ULL, kPlayer = kLeader + 1, kJunior = kLeader + 2;
constexpr uint64_t kRival = kLeader + 3, kReserve = kLeader + 4, kThird = kLeader + 5, kUnknown = kLeader + 6;

ClanRoster Roster()
{
	ClanRoster r;
	r.clans = {{kRival, "SPQR", {}, {kReserve}}, {kLeader, "ж∑ΩŦж", {kPlayer}, {kJunior}}, {kThird, "GA"}};
	return r;
}

void Admission()
{
	ClanRoster r = Roster();
	WarClans room;
	CHECK(!room.Allows(kPlayer));
	CHECK(room.Mode().empty());
	CHECK(room.Configure(r, kPlayer, {kLeader, kRival}, false));
	CHECK_EQ(room.Mode(), "WAR CLANS 0 ж∑ΩŦж SPQR");
	CHECK(IsWarClans(room.Mode()));
	CHECK_EQ(WarClansTags(room.Mode()), "ж∑ΩŦж · SPQR");
	CHECK(!WarClansAcademy(room.Mode()));
	CHECK(!room.HasLeaders({kLeader, kPlayer}));
	CHECK(!room.HasLeaders({kPlayer, kRival}));
	CHECK(room.HasLeaders({kLeader, kPlayer, kRival}));
	for (uint64_t id : {kLeader, kPlayer, kRival}) CHECK(room.Allows(id));
	for (uint64_t id : {kJunior, kReserve, kThird, kUnknown}) CHECK(!room.Allows(id));
	CHECK(!room.Allows(0));
	CHECK(!room.Allows(static_cast<uint32_t>(kPlayer)));

	CHECK(room.Configure(r, kJunior, {kLeader, kRival}, true));
	CHECK(WarClansAcademy(room.Mode()));
	CHECK(room.Allows(kJunior));
	CHECK(room.Allows(kReserve));
	CHECK(!room.Allows(kThird));
	const WarClans original = room;
	CHECK(r.SetRole(kLeader, kPlayer, ClanRole::None) == ClanResult::Ok);
	CHECK(r.SetRole(kLeader, kUnknown, ClanRole::Member) == ClanResult::Ok);
	CHECK(room.Configure(r, kLeader, {kLeader}, false));
	CHECK_EQ(WarClansTags(room.Mode()), "ж∑ΩŦж");
	CHECK(room.HasLeaders({kLeader}));
	CHECK(!room.Allows(kRival));
	CHECK(!room.Allows(kPlayer));
	CHECK(room.Allows(kUnknown));
	CHECK(original.Allows(kPlayer));
	CHECK(!original.Allows(kUnknown));
	CHECK_EQ(original.Mode(), "WAR CLANS 1 ж∑ΩŦж SPQR");
}

void InvalidSelection()
{
	ClanRoster r = Roster();
	WarClans room;
	CHECK(room.Configure(r, kLeader, {kLeader}, true));
	CHECK(!room.Configure(r, kJunior, {kLeader}, false));
	CHECK(!room.Allows(kLeader));
	CHECK(room.Mode().empty());
	CHECK(!room.Configure(r, 0, {kLeader}, true));
	CHECK(!room.Configure(r, kUnknown, {kLeader}, true));
	CHECK(!room.Configure(r, kLeader, {}, true));
	CHECK(!room.Configure(r, kLeader, {kRival}, true));
	CHECK(!room.Configure(r, kLeader, {kLeader, kPlayer}, true));
	CHECK(!room.Configure(r, kLeader, {kLeader, kUnknown}, true));
	r.clans.front().tag = "Ж∑ΩŦЖ";
	CHECK(!room.Configure(r, kLeader, {kLeader, kRival}, true));
	r = Roster();
	r.clans.front().academy.push_back(kPlayer);
	CHECK(!room.Configure(r, kLeader, {kLeader, kRival}, false));
	r = Roster();
	r.clans.front().members.push_back(123);
	CHECK(!room.Configure(r, kLeader, {kLeader, kRival}, true));
}

void TagsAndModes()
{
	WarClans room;
	ClanRoster r = Roster();
	const std::vector<std::string> bad = {"", "A B", "A\nB", std::string("A\0B", 3), "\xc0\xaf", "\u202e", "\u200b", "12345678901"};
	for (const std::string &tag : bad) {
		r.clans.front().tag = tag;
		CHECK(!room.Configure(r, kLeader, {kLeader, kRival}, true));
	}
	r.clans.front().tag = "X|,:·";
	CHECK(room.Configure(r, kRival, {kLeader, kRival}, false));
	CHECK_EQ(WarClansTags(room.Mode()), "X|,:· · ж∑ΩŦж");
	const std::vector<std::string> malformed = {"", "Elimination", "WAR CLANS", "WAR CLANS 1", "WAR CLANS 1 ", "WAR CLANS 1  ROM",
		"WAR CLANS 1 ROM ", "WAR CLANS 1 ROM  GA", "WAR CLANS 1 ROM ROM", "WAR CLANS 2 ROM", "WAR CLANS 10 ROM", "WAR CLANS 1 ROM\nGA",
		"WAR CLANS 1 ROM \u202e", "WAR CLANS 1 76561198000000001", "WAR CLANS 1 ROM \xff", "WAR CLANS 1 A B C D E F G H I",
		std::string("WAR CLANS 1 ROM") + '\0' + "GA", "WAR CLANS 1 " + std::string(1000, 'A')};
	for (const auto &mode : malformed) {
		CHECK(!IsWarClans(mode));
		CHECK(WarClansTags(mode).empty());
		CHECK(!WarClansAcademy(mode));
	}
}

void Limits()
{
	WarClans room;
	ClanRoster r;
	std::set<uint64_t> leaders;
	std::string tags;
	for (const char *symbol : {"😀", "😁", "😂", "😃", "😄", "😅", "😆", "😇"}) {
		std::string tag;
		for (int i = 0; i < 10; ++i) tag += symbol;
		const uint64_t leader = kLeader + leaders.size();
		leaders.insert(leader);
		r.clans.push_back({leader, tag});
		tags += (tags.empty() ? "" : " · ") + tag;
	}
	CHECK(room.Configure(r, kLeader, leaders, true));
	CHECK(IsWarClans(room.Mode()));
	CHECK_EQ(WarClansTags(room.Mode()), tags);
	r.clans.push_back({kLeader + 8, "GA"});
	leaders.insert(kLeader + 8);
	CHECK(!room.Configure(r, kLeader, leaders, true));
}

}

int main()
{
	Admission();
	InvalidSelection();
	TagsAndModes();
	Limits();
	return test::Summary("warclans");
}
