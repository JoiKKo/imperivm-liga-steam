// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 THIONG
// Part of Imperivm Resurrected. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#include "core/warhistory.h"

#include <algorithm>
#include <utility>

namespace {
bool Integer(const Json &item, const char *key, int64_t low, int64_t high)
{
	const Json *v = item.Get(key);
	return v && v->type == Json::Number && v->num >= static_cast<double>(low) && v->num <= static_cast<double>(high) &&
		static_cast<double>(static_cast<int64_t>(v->num)) == v->num;
}

bool Text(const Json &item, const char *key, size_t limit)
{
	const Json *v = item.Get(key);
	return v && v->type == Json::String && v->str.size() <= limit &&
		std::none_of(v->str.begin(), v->str.end(), [](unsigned char c) { return c < 32 || c == 127; });
}

bool Flag(const Json &item, const char *key)
{
	const Json *v = item.Get(key);
	return v && v->type == Json::Bool;
}

bool ReadFileInfo(const Json *v, int limit, WarFile &file)
{
	// A result can be saved before either recording is ready.
	if (!v || v->type == Json::Null) return true;
	if (!Text(*v, "sha256", 64) || !Integer(*v, "bytes", 1, limit) || !Flag(*v, "freeUnitAttachment")) return false;
	file.sha256 = v->GetString("sha256");
	file.bytes = v->GetInt("bytes");
	file.freeUnitAttachment = v->GetBool("freeUnitAttachment");
	return file.sha256.size() == 64 && file.sha256.find_first_not_of("0123456789abcdef") == std::string::npos;
}

bool ReadGame(const Json &item, WarGame &g)
{
	if (!ReadFileInfo(item.Get("screenshot"), kWarPngLimit, g.screenshot) || !ReadFileInfo(item.Get("replay"), kWarReplayLimit, g.replay)) return false;
	if (!Integer(item, "id", 1, 9007199254740991LL) || !Integer(item, "at", 1000000000000LL, 9999999999999LL) ||
		!Integer(item, "durationMs", 0, UINT32_MAX) || !Text(item, "map", 512)) return false;
	g.id = item.GetInt64("id");
	g.at = item.GetInt64("at");
	g.durationMs = static_cast<uint32_t>(item.GetInt64("durationMs"));
	g.map = item.GetString("map");
	g.tag = item.GetString("tag");
	g.result = item.GetString("result");
	g.endedBy = item.GetString("endedBy");
	if (!ClanTagValid(g.tag) || (g.result != "win" && g.result != "loss" && g.result != "mixed" &&
			g.result != "void" && g.result != "disputed")) return false;
	if (g.endedBy != "victory" && g.endedBy != "surrender" && g.endedBy != "disconnect" && g.endedBy != "desync") return false;
	const Json *list = item.Get("players");
	if (!list || list->type != Json::Array || list->arr.empty() || list->arr.size() > 8) return false;
	bool represented = false;
	for (const Json &v : list->arr) {
		if (!Text(v, "name", 256) || !Text(v, "civ", 128) || !Integer(v, "team", 1, 8) ||
			!Flag(v, "own") || !Flag(v, "academy")) return false;
		WarPlayer player;
		player.tag = v.GetString("tag");
		player.own = v.GetBool("own");
		player.academy = v.GetBool("academy");
		player.result = v.GetString("result");
		if (!ClanTagValid(player.tag) || (player.tag == g.tag) != player.own ||
			(player.result != "win" && player.result != "loss" && player.result != "left")) return false;
		player.name = v.GetString("name");
		player.civ = v.GetString("civ");
		player.team = v.GetInt("team");
		represented = represented || player.own;
		g.players.push_back(std::move(player));
	}
	std::stable_sort(g.players.begin(), g.players.end(), [](const WarPlayer &a, const WarPlayer &b) { return a.team < b.team; });
	return represented;
}
}

bool WarHistory::Read(const Json &data, int64_t before)
{
	const Json *list = data.Get("games");
	if (data.GetNumber("version") != 1 || !Flag(data, "more") || !list || list->type != Json::Array || list->arr.size() > 10) return false;
	WarHistory next;
	next.more = data.GetBool("more");
	if (next.more && list->arr.empty()) return false;
	for (const Json &item : list->arr) {
		WarGame g;
		if (!ReadGame(item, g) || (before && g.id >= before)) return false;
		before = g.id;
		next.games.push_back(std::move(g));
	}
	*this = std::move(next);
	return true;
}

bool ReadWarTicket(const Json &value, ClanRoster &roster, std::string &ticket)
{
	const std::string id = value.GetString("ticket");
	const Json *list = value.Get("clans");
	if (value.obj.size() != 3 || value.GetNumber("version") != 1 || !list || id.size() != 32 ||
		id.find_first_not_of("0123456789abcdef") != std::string::npos) return false;
	Json snapshot = Json::MakeObject();
	snapshot.Set("version", Json::MakeNumber(1));
	snapshot.Set("clans", *list);
	if (!roster.FromJson(snapshot)) return false;
	ticket = id;
	return true;
}
