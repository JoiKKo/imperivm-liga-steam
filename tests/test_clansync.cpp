// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Imperivm Liga Steam contributors
// Part of Imperivm Resurrected. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#define NOMINMAX
#include "check.h"

#include <algorithm>
#include <cstdint>
#include <map>
#include <string>
#include <vector>

#include "core/warreport.h"
#include "core/winpath.h"
#include "net/steamclans.h"
#include "net/steamnet.h"
#include "net/warlocal.h"
#include "net/warmedia.h"

namespace {
constexpr uint64_t a = 76561198000000001ULL, b = a + 1, c = b + 1;
uint64_t current = a;
std::map<uint64_t, steamclans::Row> board;
bool available = true, writable = true;
}

uint64_t SteamOwnId() { return current; }
std::string LocalWarMedia(const std::string &, bool, const Json &, std::string &, int &) { return {}; }

bool steamclans::Enabled() { return true; }
bool steamclans::Read(uint64_t actor, std::vector<steamclans::Row> &rows)
{
	if (!available || actor != current) return false;
	for (const auto &entry : board) rows.push_back(entry.second);
	return true;
}

bool steamclans::Write(const steamclans::Row &r)
{
	if (!writable || current != r.id || r.data.size() > 64 || r.score != 1000) return false;
	board[r.id] = r;
	return true;
}

namespace {
ClanResponse Do(ClanQuery q)
{
	current = q.actor;
	return ClanFetch(q);
}

ClanResponse Register(uint64_t actor, const std::string &tag)
{
	ClanQuery q{ClanOp::Tag, actor};
	q.tag = tag;
	return Do(q);
}

ClanResponse Invite(uint64_t actor, uint64_t target, ClanRole role)
{
	ClanQuery q{ClanOp::Role, actor, target};
	q.role = role;
	return Do(q);
}

void TestDirectory()
{
	CHECK(Do({ClanOp::Directory, a}).directory.clans.empty());
	CHECK(Register(a, "Roma").directory.mine.leader == a);
	CHECK(!Register(b, "ROMA").error.empty());
	CHECK(Register(b, "Galia").directory.clans.size() == 2);
	CHECK(!Invite(a, b, ClanRole::Member).error.empty());
	CHECK(Invite(a, c, ClanRole::Academy).directory.pending.count(c));
	CHECK(Do({ClanOp::Directory, c}).directory.invitations.count(a));
	CHECK(Do({ClanOp::Directory, a}).directory.mine.Role(c) == ClanRole::None);
	CHECK(!Do({ClanOp::Accept, c, b}).error.empty());
	CHECK(Do({ClanOp::Accept, c, a}).directory.mine.Role(c) == ClanRole::Academy);
	CHECK(!Register(c, "Persia").error.empty());
	CHECK(!Invite(c, a, ClanRole::None).error.empty());
	CHECK(Invite(a, c, ClanRole::Member).directory.mine.Role(c) == ClanRole::Member);
	CHECK(Do({ClanOp::Directory, c}).directory.mine.Role(c) == ClanRole::Member);
	ClanQuery query{ClanOp::Labels, b};
	query.ids = {c};
	auto labels = Do(query);
	CHECK_EQ(labels.names[c].tag, "Roma");
	CHECK(Invite(a, c, ClanRole::None).error.empty());
	CHECK(Invite(a, c, ClanRole::Member).directory.pending.count(c));
	CHECK(!Do({ClanOp::Directory, c}).directory.mine.leader);
	CHECK(Do({ClanOp::Accept, c, a}).directory.mine.leader == a);
	CHECK(Do({ClanOp::Leave, c, a}).error.empty());
	CHECK(!Do({ClanOp::Accept, c, a}).error.empty());
	CHECK(Do({ClanOp::Directory, a}).directory.mine.members.empty());
	CHECK(Invite(a, c, ClanRole::None).error.empty());
	CHECK(!Do({ClanOp::Accept, c, a}).error.empty());
	ClanQuery war{ClanOp::War, a};
	war.ids = {a, b};
	CHECK_EQ(Do(war).ticket, "WAR CLANS 0 Roma Galia");
	war.ids = {b};
	CHECK(!Do(war).error.empty());
	available = false;
	CHECK(!Do({ClanOp::Directory, b}).error.empty());
	available = true;
	writable = false;
	CHECK(!Register(a, "Persia").error.empty());
	writable = true;
	CHECK_EQ(Do({ClanOp::Directory, a}).directory.mine.tag, "Roma");
}

Json Body(int n, bool flip)
{
	Json body;
	CHECK(Json::Parse(R"({"map":"Rome","durationMs":61000,"endedBy":"victory","players":[
		{"steamId":"76561198000000001","team":1,"name":"A","civ":"Rome","result":"win"},
		{"steamId":"76561198000000002","team":2,"name":"B","civ":"Iberia","result":"loss"}]})", body));
	const Json *players = body.Get("players");
	if (flip && players) {
		Json other = *players;
		other.arr[0].Set("result", Json::MakeString("loss"));
		other.arr[1].Set("result", Json::MakeString("win"));
		body.Set("players", other);
	}
	body.Set("steamWar", Json::MakeString("WAR CLANS 0 Roma Galia"));
	body.Set("key", Json::MakeString(std::to_string(109775241900000001ULL + n) + ":" + std::to_string(1800000000000LL + n * 1200000LL)));
	return body;
}

WarDelivery Send(uint64_t actor, const Json &body, bool start = false)
{
	current = actor;
	return ClanSendWar(actor, start, body);
}

void Start(int n)
{
	Json body;
	CHECK(Json::Parse(R"({"ticket":"WAR CLANS 0 Roma Galia","ids":["76561198000000001","76561198000000002"]})", body));
	body.Set("steamWar", Json::MakeString("WAR CLANS 0 Roma Galia"));
	body.Set("key", *Body(n, false).Get("key"));
	CHECK(Send(a, body, true) == WarDelivery::Sent);
	CHECK(Send(b, body, true) == WarDelivery::Sent);
	CHECK(Send(c, body, true) == WarDelivery::Rejected);
}

int Points(uint64_t leader)
{
	for (const auto &s : Do({ClanOp::Directory, c}).directory.clans) if (s.leader == leader) return s.points;
	return -999;
}

void TestReports()
{
	CHECK(Send(a, Body(0, false)) == WarDelivery::Rejected);
	Start(0);
	CHECK(Send(a, Body(0, false)) == WarDelivery::Retry);
	CHECK(Points(a) == 1000 && Points(b) == 1000);
	CHECK(Send(b, Body(0, true)) == WarDelivery::Retry);
	CHECK(Points(a) == 1000 && Points(b) == 1000);
	for (int n = 1; n <= 7; ++n) {
		Start(n);
		const auto result = Body(n, false);
		CHECK(Send(a, result) == WarDelivery::Retry);
		CHECK(Send(b, result) == WarDelivery::Sent);
		CHECK(Points(a) == 1000 + (n - 1) * 20);
		CHECK(Points(b) == 1000 - (n - 1) * 20);
		CHECK(Send(a, result) == WarDelivery::Sent);
		CHECK(Send(b, result) == WarDelivery::Sent);
		CHECK(Points(a) == 1000 + n * 20);
		CHECK(Points(b) == 1000 - n * 20);
	}
	CHECK(Send(a, Body(1, false)) == WarDelivery::Sent);
	CHECK(Points(a) == 1140);
	const auto other = Do({ClanOp::History, c, a});
	CHECK(other.error.empty() && other.history.games.size() == 4);
	if (!other.history.games.empty()) {
		const auto &game = other.history.games.front();
		CHECK(game.publicSummary && game.durationMs == 61000 && game.result == "win");
		CHECK(game.players.size() == 2 && game.players[1].tag == "Galia");
	}
	const auto own = Do({ClanOp::History, b, b});
	CHECK(own.error.empty() && own.history.games.size() == 8);
	if (!own.history.games.empty()) CHECK(!own.history.games.front().publicSummary);
	const auto losing = Do({ClanOp::History, c, b});
	CHECK(!losing.history.games.empty() && losing.history.games.front().result == "loss");
}

void TestLimits()
{
	CHECK(Register(a, "😀😀😀😀😀😀😀😀😀😀").error.empty());
	for (int i = 1; i <= 16; ++i) CHECK(Invite(a, c + i, ClanRole::Member).error.empty());
	CHECK(!Invite(a, c + 17, ClanRole::Member).error.empty());
	CHECK(board[a].data.size() <= 64 && board[a].data.size() >= 60);
	CHECK(Do({ClanOp::Directory, a}).directory.pending.size() == 16);
	const auto old = board[a];
	board[a].data.pop_back();
	CHECK(!Do({ClanOp::Directory, a}).error.empty());
	CHECK(Do({ClanOp::Directory, b}).directory.clans.size() == 1);
	board[a] = old;
	CHECK(Do({ClanOp::Directory, b}).directory.clans.size() == 2);
}
}

int main()
{
	const std::string mod = winpath::GameDir() + "\\imperivm-resurrected";
	const std::string base = mod + "\\Clans";
	if (GetFileAttributesA((winpath::GameDir() + "\\gbr.exe").c_str()) != INVALID_FILE_ATTRIBUTES ||
		GetFileAttributesA(base.c_str()) != INVALID_FILE_ATTRIBUTES) return 1;
	const bool created = CreateDirectoryA(mod.c_str(), nullptr) != FALSE;
	TestDirectory();
	TestReports();
	TestLimits();
	for (const auto id : {a, b, c}) {
		const std::string dir = base + "\\" + std::to_string(id);
		if (id != c) {
			for (int i = 0; i <= 7; ++i) {
				const std::string file = dir + "\\war-" + std::to_string((1800000000000LL + i * 1200000LL) * 100) + ".json";
				CHECK(DeleteFileA(file.c_str()));
			}
		}
		CHECK(RemoveDirectoryA(dir.c_str()));
	}
	CHECK(RemoveDirectoryA(base.c_str()));
	if (created) RemoveDirectoryA(mod.c_str());
	return test::Summary("clansync");
}
