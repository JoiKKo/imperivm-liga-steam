// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 THIONG
// Part of Imperivm Resurrected. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#include "net/steamleague_rules.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <set>
#include <string>
#include <vector>
#include "core/json.h"
#include "core/league.h"
#include "core/leagueteam.h"
#include "net/steamleague.h"

namespace steamleague {

// CM12 names the script "2 [CM] COMPETITIVE CONQUEST.VS". The room stores the stem and the language table omits the order.
bool IsConquest(const std::string &key)
{
	std::string name = key;
	for (char &c : name) if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
	if (name.size() >= 3 && name.compare(name.size() - 3, 3, ".vs") == 0) name.resize(name.size() - 3);
	size_t start = 0;
	while (start < name.size() && name[start] >= '0' && name[start] <= '9') ++start;
	if (start && (start == name.size() || name[start] != ' ')) return false;
	while (start < name.size() && name[start] == ' ') ++start;
	return name.compare(start, std::string::npos, kConquest) == 0;
}

ConquestChoice ConquestItem(const std::vector<std::string> &items, const std::vector<char> &disabled, const std::string &shown,
	int selected, const std::string &mode)
{
	ConquestChoice choice;
	for (size_t i = 0; i < items.size(); ++i) {
		if (i < disabled.size() && disabled[i]) continue;
		const auto &item = items[i];
		if (!IsConquest(item) && (shown.empty() || item != shown) && item != "Competitivo" && item != "Competitive") continue;
		if (choice.item >= 0) return {};
		choice.item = static_cast<int>(i);
	}
	// A predicted selection is not confirmation from the engine.
	choice.held = choice.item >= 0 && choice.item == selected && IsConquest(mode);
	return choice;
}

LeagueSeason Season()
{
	LeagueSeason s;
	s.active = true;
	s.number = 1;
	s.name = "Steam";
	s.queues = {"1v1", "2v2"};
	s.settings.preset = "competitive";
	s.settings.gameType = kConquest;
	s.settings.cheats = 0;
	s.settings.specDelay = 0;
	for (const char *name : {"continent", "coastal", "mountain_passes", "tournament"}) {
		s.maps.push_back({name, "random", "medium"});
		s.maps2v2.push_back({name, "random", "large"});
	}
	return s;
}

LeagueMatchTicket Ticket(const SteamQueueView &q, const std::string &own, const std::string &content)
{
	const bool team = q.queue == "2v2";
	const bool ready = q.phase == SteamQueuePhase::Ready;
	if ((!ready && q.phase != SteamQueuePhase::Found && q.phase != SteamQueuePhase::Accepted) ||
		(!team && q.queue != "1v1") || q.matchId <= 0 || q.matchId > 999999999999999LL ||
		q.players.size() != (team ? 4u : 2u) || own.empty()) return {};
	LeagueMatchTicket t;
	t.id = q.matchId;
	t.queue = q.queue;
	t.status = ready ? LeagueMatchStatus::Ready : LeagueMatchStatus::Accepting;
	t.acceptBy = q.acceptBy;
	t.readyAt = q.readyAt;
	t.roomDueAt = q.readyAt ? q.readyAt + kSteamRoomMs : 0;
	t.startBy = q.roomAt ? q.roomAt + kSteamReadyMs : 0;
	t.contentKey = content;
	if (q.room) t.lobby = std::to_string(q.room);
	const LeagueSeason season = Season();
	const auto &maps = team ? season.maps2v2 : season.maps;
	t.map = maps[static_cast<size_t>(q.matchId % maps.size())];
	t.settings = season.settings;
	std::set<std::string> seen;
	for (LeaguePlayerCard p : q.players) {
		if (!steamqueue::Number(p.steamId) || !seen.insert(p.steamId).second || p.glory < 0 || p.glory > 1000000 ||
			p.wins < 0 || p.wins > 10000000 || p.losses < 0 || p.losses > 10000000 ||
			(team ? (p.team != 1 && p.team != 2) : p.team != 0)) return {};
		if (p.host) {
			if (!t.host.empty()) return {};
			t.host = p.steamId;
		}
		if (p.steamId == own) t.mySide = p.team;
		const int index = LeagueDivisionIndex(p.glory);
		p.tier = LeagueIndexTier(index);
		p.division = LeagueIndexDivision(index);
		p.standing = true;
		t.players.push_back(p);
	}
	if (t.host.empty() || !seen.count(own)) return {};
	if (team) {
		t.teams = LeagueTicketTeams(t);
		if (t.teams.size() != 2 || t.teams[0].players.size() != 2 || t.teams[1].players.size() != 2) return {};
	}
	for (const auto &p : t.players) {
		if (p.steamId != own && (!team || p.team != t.mySide)) {
			t.opponent = p;
			break;
		}
	}
	return t;
}

// Only the result of the Steam room that this account accepted can change its score.
LeagueRankedResult Score(const LeagueMatchTicket &t, const LeagueReport &r, const std::string &own)
{
	const bool team = t.queue == "2v2";
	if (!t.id || t.startedAt <= 0 || r.startedAt <= 0 || r.kind != LeagueMatchKind::Ranked || r.matchId != t.id ||
		r.contentKey != t.contentKey || !LeagueTicketLobby(t) || r.key != LeagueMatchKey(LeagueTicketLobby(t), r.startedAt) ||
		(r.endedBy != "victory" && r.endedBy != "surrender" && r.endedBy != "opponent_left") ||
		r.players.size() != t.players.size() || t.players.size() != (team ? 4u : 2u)) return {};
	const auto *me = LeagueTicketCard(t, own);
	if (!me) return {};
	std::set<std::string> seen;
	int allies = 0, rivals = 0, winner = 0, myResult = 0;
	for (const auto &p : r.players) {
		const auto *card = LeagueTicketCard(t, p.steamId);
		if (!card || !seen.insert(p.steamId).second || (team && p.team != card->team)) return {};
		const bool mine = p.steamId == own;
		const int side = (mine || (team && p.team == me->team)) ? 1 : 2;
		(side == 1 ? allies : rivals) += card->glory;
		if (p.result == "win") {
			if (winner && winner != side) return {};
			winner = side;
			if (mine) myResult = 1;
		}
		else if (p.result == "left" || p.result == "loss") {
			if (mine) myResult = -1;
		}
		else return {};
	}
	if (!winner || !myResult) return {};
	for (const auto &p : r.players) {
		const int side = p.steamId == own || (team && p.team == me->team) ? 1 : 2;
		if (side == winner && p.result == "loss") return {};
	}
	const double diff = (rivals - allies) / (team ? 2.0 : 1.0);
	const double expected = 1.0 / (1.0 + std::pow(10.0, std::clamp(diff / 400.0, -10.0, 10.0)));
	const int change = static_cast<int>(std::lround(32.0 * ((myResult > 0 ? 1.0 : 0.0) - expected)));
	LeagueRankedResult result;
	result.present = true;
	result.gloryBefore = me->glory;
	result.gloryAfter = std::clamp(me->glory + change, 0, 1000000);
	result.delta = result.gloryAfter - result.gloryBefore;
	const int before = LeagueDivisionIndex(result.gloryBefore), after = LeagueDivisionIndex(result.gloryAfter);
	result.tierBefore = LeagueIndexTier(before);
	result.tierAfter = LeagueIndexTier(after);
	result.divisionBefore = LeagueIndexDivision(before);
	result.divisionAfter = LeagueIndexDivision(after);
	result.promoted = after > before;
	result.demoted = after < before;
	return result;
}

namespace {
Json Card(const LeaguePlayerCard &p)
{
	Json j = Json::MakeObject();
	j.Set("steamId", Json::MakeString(p.steamId));
	j.Set("name", Json::MakeString(p.name));
	j.Set("team", Json::MakeNumber(p.team));
	j.Set("host", Json::MakeBool(p.host));
	j.Set("glory", Json::MakeNumber(p.glory));
	j.Set("wins", Json::MakeNumber(p.wins));
	j.Set("losses", Json::MakeNumber(p.losses));
	j.Set("tier", Json::MakeString(LeagueTierServerId(p.tier)));
	j.Set("division", Json::MakeNumber(p.division));
	return j;
}
}

Json SaveTicket(const LeagueMatchTicket &t)
{
	Json j = Json::MakeObject(), cards = Json::MakeArray();
	j.Set("id", Json::MakeString(std::to_string(t.id)));
	j.Set("lobby", Json::MakeString(t.lobby));
	j.Set("content", Json::MakeString(t.contentKey));
	j.Set("queue", Json::MakeString(t.queue));
	j.Set("started", Json::MakeNumber(static_cast<double>(t.startedAt)));
	for (const auto &p : t.players) cards.arr.push_back(Card(p));
	j.Set("players", cards);
	return j;
}

LeagueMatchTicket RestoreTicket(const Json &j, const std::string &own, const std::string &content)
{
	SteamQueueView q;
	q.phase = SteamQueuePhase::Ready;
	q.matchId = static_cast<int64_t>(steamqueue::Number(j.GetString("id")));
	q.queue = j.GetString("queue");
	q.room = steamqueue::Number(j.GetString("lobby"));
	const Json *cards = j.Get("players");
	if (!cards || !q.room || content != j.GetString("content") || cards->arr.size() > 4 || j.GetInt64("started") <= 0) return {};
	for (const auto &entry : cards->arr) {
		LeaguePlayerCard p;
		p.steamId = entry.GetString("steamId");
		p.name = entry.GetString("name");
		p.glory = entry.GetInt("glory", -1);
		p.wins = entry.GetInt("wins", -1);
		p.losses = entry.GetInt("losses", -1);
		p.host = entry.GetBool("host");
		p.team = entry.GetInt("team");
		p.accepted = true;
		q.players.push_back(p);
	}
	auto t = Ticket(q, own, content);
	if (!t.id) return {};
	t.startedAt = j.GetInt64("started");
	t.status = LeagueMatchStatus::Playing;
	return t;
}

Json HistoryEntry(const LeagueMatchTicket &t, const LeagueReport &r, const std::string &own, int64_t at)
{
	Json j = Json::MakeObject(), rivals = Json::MakeArray();
	j.Set("id", Json::MakeString(std::to_string(t.id)));
	j.Set("playedAt", Json::MakeNumber(static_cast<double>(at)));
	j.Set("durationMs", Json::MakeNumber(r.durationMs));
	j.Set("map", Json::MakeString(t.map.name));
	j.Set("endedBy", Json::MakeString(r.endedBy));
	for (const auto &p : r.players) {
		const auto *card = LeagueTicketCard(t, p.steamId);
		if (!card) continue;
		if (p.steamId == own) {
			j.Set("myCiv", Json::MakeString(p.civ));
			continue;
		}
		if (t.mySide && t.mySide == card->team) {
			j.Set("partner", Card(*card)).Set("civ", Json::MakeString(p.civ));
		}
		else {
			if (rivals.arr.empty()) j.Set("opponentCiv", Json::MakeString(p.civ));
			rivals.arr.push_back(Card(*card));
			rivals.arr.back().Set("civ", Json::MakeString(p.civ));
		}
	}
	j.Set("opponents", rivals);
	return j;
}

}
