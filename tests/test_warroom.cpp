// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 THIONG
// Part of Imperivm Resurrected. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#include "check.h"

#include <map>
#include <vector>

#include "net/steamnet.h"
#include "net/warroom.h"

namespace {
constexpr uint64_t kMe = 76561198000000001ULL, kRival = kMe + 1, kJunior = kMe + 2, kOther = kMe + 3;
OnlineRoom current;
uint32_t generation = 2;
std::vector<uint64_t> kicks;

OnlineMember Member(uint64_t id, int n)
{
	OnlineMember m;
	m.id = id;
	m.me = m.owner = id == kMe;
	m.name = "ж∑ΩŦж Lucio"; // Same claimed name for every account.
	m.number = n;
	return m;
}

std::map<uint64_t, int> Peers()
{
	std::map<uint64_t, int> peers{{kRival, 2}, {kJunior, 3}, {kOther, 4}};
	WarRoomFilter(peers);
	return peers;
}

WarClans Policy(bool academy)
{
	ClanRoster r;
	r.clans = {{kMe, "ж∑ΩŦж", {}, {kJunior}}, {kRival, "SPQR"}, {kOther, "GA"}};
	WarClans policy;
	CHECK(policy.Configure(r, kMe, {kMe, kRival}, academy));
	return policy;
}

void StartSession()
{
	const WarClans policy = Policy(false);
	WarRoomPrepare(policy, "private-ticket");
	CHECK(WarRoomTicket(123).empty());
	CHECK_EQ(Peers().size(), 3u);
	++generation;
	// Steam installs the first peers before exposing lobby data, including for direct invites.
	const auto admitted = Peers();
	CHECK_EQ(admitted.size(), 1u);
	CHECK_EQ(admitted.count(kRival), 1u);
	current.id = 123;
	current.owner = true;
	current.info.mode = policy.Mode();
	current.members = {Member(kMe, 1), Member(kRival, 2), Member(kJunior, 3), Member(kOther, 4)};
	WarRoomTick();
	CHECK_EQ(WarRoomTicket(123), "private-ticket");
	CHECK(WarRoomTicket(456).empty());
	CHECK_EQ(kicks.size(), 2u);
	CHECK_EQ(kicks[0], kJunior);
	CHECK_EQ(kicks[1], kOther);
	CHECK(!WarRoomCanStart(current, 4));
	WarRoomTick();
	CHECK_EQ(kicks.size(), 2u);
	current.members.resize(2);
	current.bannedPresent = 1;
	CHECK(!WarRoomCanStart(current, 2));
	current.bannedPresent = 0;
	CHECK(WarRoomCanStart(current, 2));
}

void Recheck()
{
	const OnlineRoom shown = current;
	CHECK(!WarRoomCanStart(shown, 3));
	current.members.resize(1);
	CHECK(!WarRoomCanStart(current, 1));
	current = shown;
	current.members[1] = Member(kOther, 2);
	CHECK(!WarRoomCanStart(shown, 2));
	current.members[1] = Member(kRival, 0);
	CHECK(!WarRoomCanStart(shown, 2));
	current.members[1] = Member(kRival, 1);
	CHECK(!WarRoomCanStart(shown, 2));
	current.members[1] = Member(kMe, 2);
	CHECK(!WarRoomCanStart(shown, 2));
	current = shown;
	current.restarting.push_back(Member(kRival, 2));
	CHECK(!WarRoomCanStart(shown, 2));
	current = shown;
	current.info.mode = "Elimination";
	CHECK(!WarRoomCanStart(shown, 2));
	current = shown;
	current.owner = false;
	CHECK(!WarRoomCanStart(shown, 2));
	current = shown;
	current.id++;
	CHECK(!WarRoomCanStart(shown, 2));
	current = shown;
	CHECK(WarRoomCanStart(shown, 2));
}

void NextSession()
{
	++generation;
	CHECK(WarRoomTicket(123).empty());
	CHECK_EQ(Peers().size(), 3u);
	CHECK(!WarRoomCanStart(current, 2));
	current.info.mode = "Elimination";
	CHECK(WarRoomCanStart(current, 2));
	WarRoomPrepare(Policy(false));
	WarRoomCreateFailed();
	++generation;
	CHECK_EQ(Peers().size(), 3u);
	WarRoomPrepare(Policy(true));
	++generation;
	current.info.mode = Policy(true).Mode();
	current.members.push_back(Member(kJunior, 3));
	CHECK_EQ(Peers().size(), 2u);
	CHECK(WarRoomCanStart(current, 3));
	WarRoomTick();
	CHECK_EQ(kicks.size(), 2u);
	WarRoomPrepare({});
	++generation;
	current.info.mode = "Ranked 1v1";
	CHECK_EQ(Peers().size(), 3u);
	CHECK(WarRoomCanStart(current, 3));
	// If Steam cancelled the host request and connected us elsewhere, never kick guests of that room.
	for (bool league : {false, true}) {
		WarRoomPrepare(Policy(false));
		++generation;
		current.owner = league;
		current.info.leagueTag = league ? "ranked:123" : "";
		WarRoomTick();
		CHECK_EQ(Peers().size(), 3u);
		CHECK_EQ(kicks.size(), 2u);
	}
}
}

uint64_t SteamOwnId() { return kMe; }
uint32_t SteamMembership() { return generation; }
OnlineRoom SteamCurrentRoom() { return current; }
void SteamKick(uint64_t id) { kicks.push_back(id); }

int main()
{
	StartSession();
	Recheck();
	NextSession();
	return test::Summary("warroom");
}
