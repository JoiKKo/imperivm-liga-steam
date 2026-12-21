// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 THIONG
// Part of Imperivm Resurrected. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#include "core/warreport.h"

#include <algorithm>
#include <cstdint>
#include <set>
#include <string>
#include <vector>

#include "core/clanroster.h"

namespace {

std::string ShortText(const std::string &text, size_t limit)
{
	if (text.size() <= limit) return text;
	while (limit && (static_cast<unsigned char>(text[limit]) & 0xc0) == 0x80) --limit;
	return text.substr(0, limit);
}

}

Json WarStartBody(uint64_t lobby, int64_t startedAt, uint64_t actor, const std::string &ticket, const std::vector<uint64_t> &members)
{
	if (!lobby || startedAt <= 0 || ticket.empty() || members.empty() || members.size() > 8) return {};
	std::set<uint64_t> seen;
	Json ids = Json::MakeArray();
	for (uint64_t id : members) {
		const std::string text = std::to_string(id);
		if (!ClanParseSteamId(text) || !seen.insert(id).second) return {};
		ids.arr.push_back(Json::MakeString(text));
	}
	if (!seen.count(actor)) return {};
	Json body = Json::MakeObject();
	body.Set("ticket", Json::MakeString(ticket));
	body.Set("key", Json::MakeString(LeagueMatchKey(lobby, startedAt)));
	body.Set("ids", ids);
	return body;
}

Json WarReportBody(uint64_t lobby, int64_t startedAt, uint64_t actor, const LeagueReport &report, bool decided)
{
	if (!lobby || startedAt <= 0 || report.kind != LeagueMatchKind::Normal || report.key != LeagueMatchKey(lobby, startedAt) ||
		report.players.empty() || report.players.size() > 8) return {};
	// LeagueResolve can infer a winner from the last team still connected when this player quits. That is not a win in a WAR.
	const char *end = report.endedBy == "desync" ? "desync" : report.endedBy == "surrender" ? "surrender" : decided ? "victory" : "disconnect";
	std::set<uint64_t> seen;
	Json players = Json::MakeArray();
	for (const LeagueReportPlayer &p : report.players) {
		const uint64_t id = ClanParseSteamId(p.steamId);
		if (!id || !seen.insert(id).second || p.team < 1 || p.team > 8 ||
			(p.result != "win" && p.result != "loss" && p.result != "left")) return {};
		Json e = Json::MakeObject();
		e.Set("steamId", Json::MakeString(p.steamId));
		e.Set("name", Json::MakeString(ShortText(p.name, 256)));
		e.Set("team", Json::MakeNumber(p.team));
		e.Set("civ", Json::MakeString(ShortText(p.civ, 128)));
		e.Set("result", Json::MakeString(p.result));
		players.arr.push_back(e);
	}
	if (!seen.count(actor)) return {};
	Json body = Json::MakeObject();
	body.Set("key", Json::MakeString(report.key));
	body.Set("map", Json::MakeString(ShortText(report.map.name, 512)));
	body.Set("durationMs", Json::MakeNumber(report.durationMs));
	body.Set("endedBy", Json::MakeString(end));
	body.Set("players", players);
	return body;
}

bool WarClanOutcome(const Json &body, const ClanRoster &roster, bool academy, uint64_t actor, uint64_t &opponent, bool &won)
{
	opponent = 0;
	won = false;
	const auto end = body.GetString("endedBy");
	if (body.Get("unranked") || body.Get("ticket") || body.Get("media") || (end != "victory" && end != "surrender")) return false;
	if (roster.clans.size() != 2 || roster.clans[0].leader == roster.clans[1].leader) return false;
	const Clan &home = roster.clans[roster.clans[0].leader == actor ? 0 : 1];
	const Clan &away = roster.clans[roster.clans[0].leader == actor ? 1 : 0];
	if (home.leader != actor) return false;
	const Json *players = body.Get("players");
	if (!players || players->type != Json::Array || players->arr.size() < 2 || players->arr.size() > 8 || players->arr.size() % 2) return false;
	struct Side {
		int team = 0, count = 0;
		bool won = false;
	};
	Side ours, theirs;
	std::set<uint64_t> seen;
	for (const Json &p : players->arr) {
		const uint64_t id = ClanParseSteamId(p.GetString("steamId"));
		if (!id || !seen.insert(id).second) return false;
		const ClanRole a = home.Role(id), b = away.Role(id);
		if ((a == ClanRole::None) == (b == ClanRole::None)) return false;
		if (!academy && (a == ClanRole::Academy || b == ClanRole::Academy)) return false;
		const double team = p.GetNumber("team");
		const auto result = p.GetString("result");
		if (!(team >= 1 && team <= 8) || team != static_cast<int>(team) || (result != "win" && result != "loss")) return false;
		Side &side = a != ClanRole::None ? ours : theirs;
		if (side.count && (side.team != team || side.won != (result == "win"))) return false;
		side.team = static_cast<int>(team);
		side.won = result == "win";
		++side.count;
	}
	if (!seen.count(actor) || !seen.count(away.leader) || ours.team == theirs.team || ours.won == theirs.won || ours.count != theirs.count) return false;
	opponent = away.leader;
	won = ours.won;
	return true;
}

void WarQueueAdd(std::vector<LeagueQueuedReport> &items, const LeagueQueuedReport &item)
{
	const bool start = item.body.Get("ticket") != nullptr;
	const std::string key = item.body.GetString("key");
	for (LeagueQueuedReport &q : items) {
		if (q.steamId != item.steamId || q.body.GetString("key") != key || (q.body.Get("ticket") != nullptr) != start ||
			q.body.GetString("media") != item.body.GetString("media")) continue;
		if (!start && q.body.GetString("endedBy") == "disconnect") q = item;
		return;
	}
	items.push_back(item);
	if (items.size() > kLeagueQueueMax) {
		const std::string oldest = items.front().body.GetString("key"), owner = items.front().steamId;
		items.erase(std::remove_if(items.begin(), items.end(), [&](const LeagueQueuedReport &q) {
			return q.steamId == owner && q.body.GetString("key") == oldest;
		}), items.end());
	}
}

int WarQueueDue(const std::vector<LeagueQueuedReport> &items, uint64_t actor, int64_t now)
{
	const std::string id = std::to_string(actor);
	std::set<std::string> pending, reporting;
	for (const LeagueQueuedReport &q : items) {
		if (q.steamId != id) continue;
		if (q.body.Get("ticket")) pending.insert(q.body.GetString("key"));
		// Once the first shared report is stored locally, its files need not wait for the opposing leader.
		else if (!q.body.Get("media") && (!q.body.Get("steamWar") || !q.tries)) reporting.insert(q.body.GetString("key"));
	}
	for (size_t i = 0; i < items.size(); ++i) {
		const LeagueQueuedReport &q = items[i];
		if (q.steamId != id || q.nextAt > now) continue;
		if (q.body.Get("media") && reporting.count(q.body.GetString("key"))) continue;
		if (q.body.Get("ticket") || !pending.count(q.body.GetString("key"))) return static_cast<int>(i);
	}
	return -1;
}
