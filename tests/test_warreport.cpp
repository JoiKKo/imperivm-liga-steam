// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 THIONG
// Part of Imperivm Resurrected. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#include "check.h"

#include "core/warreport.h"

namespace {

constexpr uint64_t kMe = 76561198000000001ULL, kThem = kMe + 1;
constexpr int64_t kStart = 1763112345678LL;

LeagueReport Match()
{
	LeagueReport r;
	r.key = LeagueMatchKey(22, kStart);
	r.startedAt = kStart;
	r.map.name = "Península";
	r.endedBy = "victory";
	r.durationMs = 67000;
	r.players = {{std::to_string(kMe), "Livia", "Iberia", "win", 1}, {std::to_string(kThem), "Marco", "Rome", "loss", 2}};
	return r;
}

void Start()
{
	const auto start = [](const std::vector<uint64_t> &ids) { return WarStartBody(22, kStart, kMe, "proof", ids); };
	CHECK_EQ(start({kMe, kThem}).Dump(),
		std::string(R"({"ticket":"proof","key":"22:1763112345678","ids":["76561198000000001", "76561198000000002"]})"));
	CHECK(start({kMe}).type == Json::Object);
	CHECK(start({kThem}).type == Json::Null);
	CHECK(start({kMe, kMe}).type == Json::Null);
	CHECK(start({kMe, 123}).type == Json::Null);
	CHECK(start({kMe, kThem, kMe + 2, kMe + 3, kMe + 4, kMe + 5, kMe + 6, kMe + 7, kMe + 8}).type == Json::Null);
	CHECK(WarStartBody(22, 0, kMe, "proof", {kMe}).type == Json::Null);
	CHECK(WarStartBody(22, kStart, kMe, "", {kMe}).type == Json::Null);
}

void Report()
{
	LeagueReport r = Match();
	const auto body = [&](bool decided = true) { return WarReportBody(22, kStart, kMe, r, decided); };
	CHECK_EQ(body().Dump(),
		std::string(R"({"key":"22:1763112345678","map":"Península","durationMs":67000,"endedBy":"victory","players":[)"
					R"({"steamId":"76561198000000001","name":"Livia","team":1,"civ":"Iberia","result":"win"},)"
					R"({"steamId":"76561198000000002","name":"Marco","team":2,"civ":"Rome","result":"loss"}]})"));
	CHECK_EQ(body(false).GetString("endedBy"), std::string("disconnect"));
	r.endedBy = "disconnect";
	CHECK_EQ(body(false).GetString("endedBy"), std::string("disconnect"));
	CHECK_EQ(body().GetString("endedBy"), std::string("victory"));
	r.endedBy = "desync";
	CHECK_EQ(body().GetString("endedBy"), std::string("desync"));
	r.endedBy = "surrender";
	CHECK_EQ(body(false).GetString("endedBy"), std::string("surrender"));
	CHECK(WarReportBody(22, kStart + 1, kMe, r, true).type == Json::Null);
	CHECK(WarReportBody(22, 0, kMe, r, true).type == Json::Null);
	CHECK(WarReportBody(22, kStart, kMe + 2, r, true).type == Json::Null);
	r.kind = LeagueMatchKind::Ranked;
	CHECK(body().type == Json::Null);
	r.kind = LeagueMatchKind::Tournament;
	CHECK(body().type == Json::Null);
	r = Match();
	r.players.back().steamId = std::to_string(kMe);
	CHECK(body().type == Json::Null);
	r.players.pop_back();
	r.players.front().result = "loss";
	CHECK(body().type == Json::Object);
	r.players.front().team = 9;
	CHECK(body().type == Json::Null);
	r.players.front().team = 1;
	r.map.name = std::string(511, 'a') + "ж";
	CHECK_EQ(body().GetString("map"), std::string(511, 'a'));
	r.players.clear();
	CHECK(body().type == Json::Null);
}

void ClanOutcome()
{
	ClanRoster roster;
	roster.clans = {{kMe, "ROME", {kMe + 2, kMe + 4}, {kMe + 6}}, {kThem, "GAUL", {kMe + 3, kMe + 5}, {kMe + 7}}};
	LeagueReport r = Match();
	uint64_t opponent = 0;
	bool won = false;
	const auto body = [&] { return WarReportBody(22, kStart, kMe, r, true); };
	const auto ranked = [&](uint64_t actor, bool academy = false) { return WarClanOutcome(body(), roster, academy, actor, opponent, won); };
	CHECK(ranked(kMe) && won && opponent == kThem);
	CHECK(ranked(kThem) && !won && opponent == kMe);
	r.endedBy = "surrender";
	CHECK(ranked(kMe) && won);
	r.endedBy = "desync";
	CHECK(!ranked(kMe) && !won && !opponent);
	r = Match();
	CHECK(!WarClanOutcome(WarReportBody(22, kStart, kMe, r, false), roster, false, kMe, opponent, won));
	Json practice = body();
	practice.Set("unranked", Json::MakeBool(true));
	CHECK(!WarClanOutcome(practice, roster, false, kMe, opponent, won));
	r.players[1].team = 1;
	CHECK(!ranked(kMe));
	r.players[1].team = 2;
	for (const char *invalid : {"win", "left"}) {
		r.players[1].result = invalid;
		CHECK(!ranked(kMe));
	}
	r = Match();
	r.players[1].steamId = std::to_string(kMe + 3);
	CHECK(!ranked(kMe));
	r = Match();
	for (int i = 2; i < 8; ++i) {
		auto p = r.players[i % 2];
		p.steamId = std::to_string(kMe + i);
		r.players.push_back(p);
		CHECK(ranked(kMe, true) == (i % 2 == 1));
	}
	CHECK(!ranked(kMe));
	CHECK(!ranked(kMe + 2, true));
	CHECK(ranked(kThem, true) && !won && opponent == kMe);
	r.players[2].result = "loss";
	CHECK(!ranked(kMe, true));
	r.players[2].result = "win";
	r.players[2].team = 2;
	CHECK(!ranked(kMe, true));
	r.players[2].team = 1;
	r.players[2].steamId = std::to_string(kMe + 12);
	CHECK(!ranked(kMe, true));
	r = Match();
	roster.clans.pop_back();
	CHECK(!ranked(kMe));
}

void Queue()
{
	std::vector<LeagueQueuedReport> queue;
	const auto item = [&](const Json &body) { return LeagueQueuedReport{std::to_string(kMe), body, 0, kStart, 0}; };
	const auto start = item(WarStartBody(22, kStart, kMe, "proof", {kMe, kThem}));
	const auto pending = item(WarReportBody(22, kStart, kMe, Match(), false));
	const auto final = item(WarReportBody(22, kStart, kMe, Match(), true));
	WarQueueAdd(queue, start);
	WarQueueAdd(queue, pending);
	WarQueueAdd(queue, start);
	CHECK_EQ(queue.size(), 2u);
	CHECK_EQ(WarQueueDue(queue, kThem, kStart), -1);
	CHECK_EQ(WarQueueDue(queue, kMe, kStart), 0);
	queue[0].nextAt = kStart + 100;
	queue = LeagueQueueDecode(LeagueQueueEncode(queue));
	CHECK_EQ(WarQueueDue(queue, kMe, kStart), -1);
	CHECK_EQ(WarQueueDue(queue, kMe, kStart + 100), 0);
	WarQueueAdd(queue, final);
	WarQueueAdd(queue, pending);
	CHECK_EQ(queue.size(), 2u);
	CHECK_EQ(queue[1].body.GetString("endedBy"), std::string("victory"));
	WarQueueAdd(queue, item(WarStartBody(22, kStart + 1, kMe, "other", {kMe})));
	CHECK_EQ(WarQueueDue(queue, kMe, kStart), 2);
	queue.erase(queue.begin());
	CHECK_EQ(WarQueueDue(queue, kMe, kStart), 0);
	CHECK_EQ(LeagueQueuePrune(queue, kStart + kLeagueQueueKeepMs + 1), 2u);
	for (const char *kind : {"replay", "screenshot", "replay"}) {
		Json file = Json::MakeObject();
		file.Set("key", Json::MakeString(final.body.GetString("key")));
		file.Set("media", Json::MakeString(kind));
		WarQueueAdd(queue, item(file));
	}
	WarQueueAdd(queue, final);
	WarQueueAdd(queue, start);
	queue = LeagueQueueDecode(LeagueQueueEncode(queue));
	CHECK_EQ(queue.size(), 4u);
	CHECK_EQ(WarQueueDue(queue, kMe, kStart), 3);
	queue.pop_back();
	CHECK_EQ(WarQueueDue(queue, kMe, kStart), 2);
	queue.back().nextAt = kStart + 1;
	CHECK_EQ(WarQueueDue(queue, kMe, kStart), -1);
	queue.back().body.Set("steamWar", Json::MakeString("WAR CLANS 0 Roma Galia"));
	CHECK_EQ(WarQueueDue(queue, kMe, kStart), -1);
	queue.back().tries = 1;
	CHECK_EQ(WarQueueDue(queue, kMe, kStart), 0);
	queue.pop_back();
	CHECK_EQ(WarQueueDue(queue, kMe, kStart), 0);
}

}

int main()
{
	Start();
	Report();
	ClanOutcome();
	Queue();
	return test::Summary("warreport");
}
