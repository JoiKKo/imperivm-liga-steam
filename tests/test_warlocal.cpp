// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Imperivm Resurrected contributors
// Part of Imperivm Resurrected. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#define NOMINMAX
#include "check.h"

#include "net/warlocal.h"
#include "net/warmedia.h"

std::string LocalWarMedia(const std::string &, bool replay, const Json &file, std::string &relative, int &length)
{
	relative = replay ? "test.dmo" : "test.png";
	if (file.GetString("sha256") != std::string(64, 'a') ||
		file.GetString("path", file.GetString("relative")) != relative) return {};
	length = 100;
	return "verified-" + relative;
}

namespace {
constexpr uint64_t me = 76561198000000001ULL, other = me + 1;
constexpr int64_t at = 1800000000000LL;
std::string Key(int index = 0)
{
	return std::to_string(109775241900000001ULL + index) + ":" + std::to_string(at + index / 2);
}

Json Report(int index, const char *end)
{
	Json body;
	CHECK(Json::Parse(R"({"map":"Rome","durationMs":61000,"players":[
		{"steamId":"76561198000000001","team":1,"name":"A","civ":"Rome","result":"win"},
		{"steamId":"76561198000000002","team":2,"name":"B","civ":"Iberia","result":"loss"}]})", body));
	body.Set("key", Json::MakeString(Key(index)));
	body.Set("endedBy", Json::MakeString(end));
	return body;
}

void CheckLocal(const std::string &dir)
{
	ClanRoster roster;
	const auto send = [&](const Json &body, bool start = false) { return LocalWarSend(dir, me, roster, start, body); };
	const auto sent = WarDelivery::Sent, rejected = WarDelivery::Rejected;
	ClanQuery query{ClanOp::History, me, me};
	CHECK(send(Report(0, "victory")) == rejected);
	CHECK(roster.SetTag(me, "Roma") == ClanResult::Ok);
	CHECK(roster.SetRole(me, other, ClanRole::Academy) == ClanResult::Ok);
	Json start;
	CHECK(Json::Parse(R"({"ticket":"local","ids":["76561198000000001","76561198000000002"]})", start));
	start.Set("key", Json::MakeString(Key()));
	CHECK(send(start, true) == sent);
	CHECK(send(start, true) == sent);
	CHECK(LocalWarHistory(dir, query).history.games.empty());
	CHECK(roster.SetTag(me, "New") == ClanResult::Ok);
	CHECK(roster.SetRole(me, other, ClanRole::None) == ClanResult::Ok);
	CHECK(send(Report(0, "disconnect")) == sent);
	auto page = LocalWarHistory(dir, query);
	CHECK(page.error.empty() && page.history.games.size() == 1);
	if (page.history.games.empty()) return;
	CHECK_EQ(page.history.games[0].result, "void");
	CHECK(send(Report(0, "victory")) == sent);
	CHECK(send(Report(0, "victory")) == sent);
	CHECK(send(Report(0, "disconnect")) == sent);
	CHECK(send(Report(1, "victory")) == sent);
	page = LocalWarHistory(dir, query);
	CHECK(page.history.games.size() == 2);
	if (page.history.games.size() != 2) return;
	const auto &guest = page.history.games[0], &practice = page.history.games[1];
	CHECK(guest.at == practice.at && guest.id > practice.id);
	CHECK(guest.tag == "New" && guest.result == "win" && !guest.players[1].own);
	CHECK(practice.tag == "Roma" && practice.result == "mixed" && practice.players[1].academy);
	ClanQuery foreign{ClanOp::History, me, other};
	CHECK(LocalWarHistory(dir, foreign).history.games.empty());
	foreign.actor = other;
	CHECK(LocalWarHistory(dir, foreign).history.games.empty());

	for (bool replay : {false, true}) {
		Json body = Json::MakeObject();
		body.Set("key", Json::MakeString(Key(1)));
		body.Set("media", Json::MakeString(replay ? "replay" : "screenshot"));
		body.Set("freeUnitAttachment", Json::MakeBool(replay));
		body.Set("sha256", Json::MakeString(std::string(64, 'a')));
		body.Set("path", Json::MakeString("../escape"));
		CHECK(send(body) == rejected);
		body.Set("path", Json::MakeString(replay ? "test.dmo" : "test.png"));
		CHECK(send(body) == sent);
		auto saved = LocalWarHistory(dir, query);
		CHECK(saved.history.games.size() == 2);
		if (saved.history.games.empty()) return;
		ClanQuery get{replay ? ClanOp::Replay : ClanOp::Screenshot, me};
		get.game = guest.id;
		const auto &game = saved.history.games.front();
		get.file = replay ? game.replay : game.screenshot;
		CHECK(get.file.bytes == 100 && get.file.freeUnitAttachment == replay);
		CHECK(!LocalWarHistory(dir, get).savedFile.empty());
		get.file.bytes++;
		CHECK(!LocalWarHistory(dir, get).error.empty());
		get.file.bytes--;
		get.actor = other;
		CHECK(LocalWarHistory(dir, get).savedFile.empty());
	}

	auto invalid = Report(2, "victory");
	invalid.Set("key", Json::MakeString("../bad:1800000000000"));
	CHECK(send(invalid) == rejected);
	invalid = Report(2, "victory");
	invalid.Set("durationMs", Json::MakeNumber(-1));
	CHECK(send(invalid) == rejected);
	for (int i = 2; i < 13; ++i) CHECK(send(Report(i, i == 12 ? "desync" : "surrender")) == sent);
	page = LocalWarHistory(dir, query);
	CHECK(page.history.more && page.history.games.size() == 10);
	if (page.history.games.empty()) return;
	CHECK_EQ(page.history.games.front().result, "void");
	query.before = page.history.games.back().id;
	const auto next = LocalWarHistory(dir, query);
	CHECK(!next.history.more && next.history.games.size() == 3);
	if (!next.history.games.empty()) CHECK(next.history.games.front().id < query.before);
}
}

int main()
{
	const auto dir = test::TempDir("warlocal");
	CheckLocal(dir);
	test::RemoveTree(dir);
	return test::Summary("warlocal");
}
