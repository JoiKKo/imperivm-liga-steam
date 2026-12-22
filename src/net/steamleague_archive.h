// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 THIONG
// Part of Imperivm Liga Steam. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#pragma once
#include <cstdint>
#include <map>
#include <string>
#include <utility>
#include <vector>

#include "core/json.h"
#include "net/steamleague_board.h"

namespace steamleague_board {

// Local observations for display only. Each queue has its own archive.
using Archive = std::map<uint64_t, std::vector<LeagueMatchEntry>>;

namespace archive_detail {

inline bool ValidEntry(uint64_t id, const LeagueMatchEntry &entry, bool team)
{
	SteamLeagueRow row;
	if (!OtherAccount(row, id) || entry.matchId <= 0 || entry.matchId > 999999999999999LL) return false;
	row.id = id;
	row.lastOpponents = entry.opponents;
	const auto &g = entry.game;
	if (!OpponentsValid(row, team) || (g.partnerId && (!team || !PartnerValid(row, g.partnerId)))) return false;
	if ((!g.partnerId && !g.partnerCiv.empty()) || (!team && !g.opponentCivs[1].empty())) return false;
	if (g.durationMs > kDayMs || (!g.known && g.won) || (!g.map.empty() && !Token(kMaps, g.map)) ||
		(!g.endedBy.empty() && !Token(kEndings, g.endedBy))) return false;
	for (const auto *civ : {&g.myCiv, &g.opponentCivs[0], &g.opponentCivs[1], &g.partnerCiv})
		if (!civ->empty() && !CivValid(*civ)) return false;
	return true;
}

inline bool Merge(LeagueMatchEntry &saved, const LeagueMatchEntry &entry)
{
	auto &a = saved.game;
	const auto &b = entry.game;
	const bool reversed = saved.opponents != entry.opponents;
	if (reversed && (saved.opponents[0] != entry.opponents[1] || saved.opponents[1] != entry.opponents[0])) return false;
	if (a.partnerId && b.partnerId && a.partnerId != b.partnerId) return false;
	if (a.known && b.known && a.won != b.won) return false;
	bool changed = false;
	if (!a.known && b.known) {
		a.known = true;
		a.won = b.won;
		changed = true;
	}
	if (!a.partnerId && b.partnerId) {
		a.partnerId = b.partnerId;
		changed = true;
	}
	if (!a.durationMs && b.durationMs) {
		a.durationMs = b.durationMs;
		changed = true;
	}
	auto fill = [&](std::string &field, const std::string &value) {
		if (field.empty() && !value.empty()) {
			field = value;
			changed = true;
		}
	};
	fill(a.myCiv, b.myCiv);
	fill(a.partnerCiv, b.partnerCiv);
	fill(a.opponentCivs[0], b.opponentCivs[reversed ? 1 : 0]);
	fill(a.opponentCivs[1], b.opponentCivs[reversed ? 0 : 1]);
	fill(a.map, b.map);
	fill(a.endedBy, b.endedBy);
	return changed;
}

inline bool Integer(const Json &v, double upper)
{
	return v.type == Json::Number && v.num >= 0 && v.num <= upper && static_cast<double>(static_cast<int64_t>(v.num)) == v.num;
}

inline bool Account(const Json &v, uint64_t &id)
{
	if (!Integer(v, 0xffffffffu)) return false;
	id = v.num != 0 ? kIndividual | static_cast<uint32_t>(v.num) : 0;
	return true;
}

inline bool ReadEntry(const Json &data, LeagueMatchEntry &entry)
{
	const auto &v = data.arr;
	if (data.type != Json::Array || (v.size() != 7 && v.size() != 12)) return false;
	auto &g = entry.game;
	if (!Integer(v[0], 999999999999999.0) || !Account(v[1], entry.opponents[0]) || !Account(v[2], entry.opponents[1]) ||
		!Account(v[3], g.partnerId) || !Integer(v[4], 2) || !Integer(v[5], static_cast<double>(kMaps.size() - 1)) ||
		!Integer(v[6], static_cast<double>(kEndings.size() - 1))) return false;
	entry.matchId = static_cast<int64_t>(v[0].num);
	g.known = v[4].num != 0;
	g.won = v[4].num == 1;
	g.map = kMaps[static_cast<size_t>(v[5].num)];
	g.endedBy = kEndings[static_cast<size_t>(v[6].num)];
	if (v.size() == 7) return true;
	if (!Integer(v[7], kDayMs)) return false;
	for (size_t i = 8; i < v.size(); ++i)
		if (v[i].type != Json::String || v[i].str.size() > kCivWords * 4) return false;
	g.durationMs = static_cast<uint32_t>(v[7].num);
	g.myCiv = v[8].str;
	g.opponentCivs = {v[9].str, v[10].str};
	g.partnerCiv = v[11].str;
	return true;
}
}

inline bool Remember(Archive &archive, uint64_t id, const LeagueMatchEntry &entry, bool team)
{
	if (!archive_detail::ValidEntry(id, entry, team)) return false;
	auto &games = archive[id];
	for (auto &saved : games)
		if (saved.matchId == entry.matchId) return archive_detail::Merge(saved, entry);
	games.push_back(entry);
	return true;
}

// Each group starts with the player's account number. SteamIDs lose precision in JSON numbers,
// but their low 32 bits and the 15-digit ticket IDs survive Json::Dump exactly.
inline Json SaveArchive(const Archive &archive)
{
	Json data = Json::MakeArray();
	for (const auto &[id, games] : archive) {
		if (games.empty()) continue;
		Json group = Json::MakeArray();
		group.arr.reserve(games.size() + 1);
		group.arr.push_back(Json::MakeNumber(static_cast<uint32_t>(id)));
		for (const auto &entry : games) {
			const auto &g = entry.game;
			const bool full = g.durationMs || !g.myCiv.empty() || !g.partnerCiv.empty() ||
				!g.opponentCivs[0].empty() || !g.opponentCivs[1].empty();
			Json item = Json::MakeArray();
			auto &v = item.arr;
			v.reserve(full ? 12 : 7);
			v.push_back(Json::MakeNumber(static_cast<double>(entry.matchId)));
			v.push_back(Json::MakeNumber(static_cast<uint32_t>(entry.opponents[0])));
			v.push_back(Json::MakeNumber(static_cast<uint32_t>(entry.opponents[1])));
			v.push_back(Json::MakeNumber(static_cast<uint32_t>(g.partnerId)));
			v.push_back(Json::MakeNumber(!g.known ? 0 : g.won ? 1 : 2));
			v.push_back(Json::MakeNumber(Token(kMaps, g.map)));
			v.push_back(Json::MakeNumber(Token(kEndings, g.endedBy)));
			if (full) {
				v.push_back(Json::MakeNumber(g.durationMs));
				v.push_back(Json::MakeString(g.myCiv));
				v.push_back(Json::MakeString(g.opponentCivs[0]));
				v.push_back(Json::MakeString(g.opponentCivs[1]));
				v.push_back(Json::MakeString(g.partnerCiv));
			}
			group.arr.push_back(std::move(item));
		}
		data.arr.push_back(std::move(group));
	}
	return data;
}

inline void LoadArchive(Archive &archive, const Json &data, bool team)
{
	archive.clear();
	if (data.type != Json::Array) return;
	for (const auto &group : data.arr) {
		uint64_t id = 0;
		if (group.type != Json::Array || group.arr.size() < 2 || !archive_detail::Account(group.arr[0], id) ||
			!id || archive.count(id)) continue;
		std::map<int64_t, size_t> index;
		std::vector<LeagueMatchEntry> games;
		for (size_t i = 1; i < group.arr.size(); ++i) {
			LeagueMatchEntry entry;
			if (!archive_detail::ReadEntry(group.arr[i], entry) || !archive_detail::ValidEntry(id, entry, team)) continue;
			const auto [it, added] = index.emplace(entry.matchId, games.size());
			if (added) games.push_back(std::move(entry));
			else archive_detail::Merge(games[it->second], entry);
		}
		if (!games.empty()) archive.emplace(id, std::move(games));
	}
}
}
