// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 THIONG
// Part of Imperivm Resurrected. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#include "check.h"

#include <string>

#include "core/warhistory.h"
#include "core/warfiles.h"

namespace {
Json Game(double id)
{
	Json game;
	CHECK(Json::Parse(R"({
		"at":1797323420000, "durationMs":1456000, "map":"m03_continent",
		"tag":"ж∑ΩŦж", "result":"win", "endedBy":"victory",
		"players":[
			{"own":false,"tag":"SPQR","academy":false,"name":"Cassia","civ":"rome","team":2,"result":"loss"},
			{"own":true,"tag":"ж∑ΩŦж","academy":true,"name":"Marco","civ":"iberia","team":1,"result":"win"}
		]})", game));
	game.Set("id", Json::MakeNumber(id));
	return game;
}

Json Page(const Json &match)
{
	Json page;
	page.Set("version", Json::MakeNumber(1));
	page.Set("more", Json::MakeBool(false));
	page.Set("games", Json::MakeArray()).arr.push_back(match);
	return page;
}

void ReadPages()
{
	WarHistory h;
	Json page = Page(Game(179732342000001.0));
	page.Set("more", Json::MakeBool(true));
	Json encoded;
	CHECK(Json::Parse(page.Dump(), encoded));
	CHECK(h.Read(encoded, 0));
	CHECK(h.more);
	CHECK_EQ(h.games.size(), 1u);
	const WarGame &g = h.games.front();
	CHECK(g.id == 179732342000001LL);
	CHECK(g.at == 1797323420000LL);
	CHECK_EQ(g.durationMs, 1456000u);
	CHECK_EQ(g.players.size(), 2u);
	CHECK(g.players.front().academy && g.players.front().own);
	CHECK_EQ(g.players.front().name, "Marco");
	CHECK_EQ(g.players.back().team, 2);
	CHECK(!h.Read(page, g.id));
	CHECK_EQ(h.games.front().players.front().tag, "ж∑ΩŦж");
	CHECK(h.Read(Page(Game(4)), 5));
	page.Set("games", Json::MakeArray()).arr = {Game(2), Game(2)};
	CHECK(!h.Read(page, 3));
	page.Set("games", Json::MakeArray()).arr = {Game(1), Game(2)};
	CHECK(!h.Read(page, 3));
	page.Set("games", Json::MakeArray());
	CHECK(!h.Read(page, 0));
	page.Set("more", Json::MakeBool(false));
	CHECK(h.Read(page, 0));
	CHECK(h.games.empty() && !h.more);
}

void Invalid()
{
	WarHistory h;
	Json g = Game(1);
	for (const char *field : {"result", "tag", "endedBy", "id", "durationMs", "at", "map", "players"}) {
		Json broken = g;
		broken.Set(field, Json());
		CHECK(!h.Read(Page(broken), 0));
	}
	for (const char *field : {"name", "own", "result", "team", "civ", "tag", "academy"}) {
		Json broken = g;
		Json players = *g.Get("players");
		players.arr[1].Set(field, Json());
		broken.Set("players", players);
		CHECK(!h.Read(Page(broken), 0));
	}
	g.Set("result", Json::MakeString("disputed"));
	CHECK(h.Read(Page(g), 0));
	g.Set("tag", Json::MakeString("SPQR"));
	CHECK(!h.Read(Page(g), 0));
	CHECK(!h.Read(Page(Game(2.5)), 0));
	g.Set("players", Json::MakeArray());
	CHECK(!h.Read(Page(g), 0));
}

void Files()
{
	WarHistory h;
	Json game = Game(8);
	game.Set("replay", Json());
	CHECK(h.Read(Page(game), 0));
	CHECK(!h.games.front().replay.bytes && !h.games.front().screenshot.bytes);
	Json file = Json::MakeObject();
	file.Set("sha256", Json::MakeString(std::string(64, 'b')));
	file.Set("bytes", Json::MakeNumber(kWarPngLimit));
	file.Set("freeUnitAttachment", Json::MakeBool(false));
	game.Set("screenshot", file);
	file.Set("bytes", Json::MakeNumber(kWarReplayLimit));
	file.Set("freeUnitAttachment", Json::MakeBool(true));
	game.Set("replay", file);
	CHECK(h.Read(Page(game), 0));
	CHECK(h.games.front().replay.freeUnitAttachment && !h.games.front().screenshot.freeUnitAttachment);
	CHECK_EQ(h.games.front().replay.bytes, kWarReplayLimit);
	game.Set("screenshot", file);
	CHECK(!h.Read(Page(game), 0));
	game.Set("screenshot", Json());
	file.Set("sha256", Json::MakeString(std::string(64, 'x')));
	game.Set("replay", file);
	CHECK(!h.Read(Page(game), 0));

	std::string dmo("LZIS\x80\0\0\0\0\0\x02\0\x02\x87\x12\0\0\0\0\0", 20);
	CHECK(WarMediaValid(dmo, true));
	CHECK(!WarMediaValid(dmo, false));
	CHECK(!WarReplayHeaderValid(dmo.substr(0, 17), 20));
	CHECK(!WarMediaValid(dmo.substr(0, 19), true));
	dmo[14] = 19;
	CHECK(!WarMediaValid(dmo, true));
	std::string png("\x89PNG\r\n\x1a\n\0\0\0\x0dIHDR", 16);
	png.resize(57);
	png[19] = png[23] = 1;
	png[24] = 8;
	png[25] = 6;
	png.replace(49, 4, "IEND");
	CHECK(WarMediaValid(png, false));
	CHECK(!WarMediaValid(png, true));
	png[18] = 16;
	CHECK(!WarMediaValid(png, false));
}

void Tickets()
{
	const std::string token(32, 'a');
	const ClanRoster snapshot{{{76561198000000001ULL, "ж∑ΩŦж"}}};
	Json reply = snapshot.ToJson();
	ClanRoster read;
	std::string ticket;
	CHECK(!ReadWarTicket(reply, read, ticket));
	reply.Set("ticket", Json::MakeString(token));
	CHECK(ReadWarTicket(reply, read, ticket));
	CHECK_EQ(ticket, token);
	CHECK_EQ(read.clans.front().tag, "ж∑ΩŦж");
	CHECK(!read.ToJson().Get("ticket"));
	reply.Set("ticket", Json::MakeString(std::string(32, 'x')));
	CHECK(!ReadWarTicket(reply, read, ticket));
	CHECK_EQ(ticket, token);
}
}

int main()
{
	ReadPages();
	Invalid();
	Files();
	Tickets();
	return test::Summary("warhistory");
}
