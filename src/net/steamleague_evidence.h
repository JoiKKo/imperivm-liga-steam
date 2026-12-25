// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 THIONG
// Part of Imperivm Liga Steam. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#pragma once
#include <algorithm>
#include <array>
#include <cstdint>
#include <unordered_map>
#include <utility>
#include <vector>
#include "net/steamleague_baseline.h"
#include "net/steamleague_board.h"

namespace steamleague_board {

inline LeagueMatchEntry Latest(const SteamLeagueRow &row)
{
	LeagueMatchEntry entry{row.lastMatch, row.lastOpponents, row.lastGame};
	if (!entry.game.known && ((row.wins > 0) != (row.losses > 0))) {
		entry.game.known = true;
		entry.game.won = row.wins > 0;
	}
	return entry;
}

inline bool HasOpposition(const SteamLeagueRow &row, bool team)
{
	return Valid(row, team) && row.wins + row.losses > 0 && OpponentsValid(row, team) &&
		(!team || PartnerValid(row, row.lastGame.partnerId)) &&
		(!row.lastGame.known || (row.lastGame.won ? row.wins : row.losses) > 0) &&
		row.score <= kSteamInitialGlory + kSteamEloFactor * row.wins &&
		row.score >= kSteamInitialGlory - kSteamEloFactor * row.losses;
}

// A report needs a different Steam account on the other side. The other player
// may have played again since then, so check the match id in their earlier games too.
inline bool Reciprocal(const SteamLeagueRow &row, const SteamLeagueRow &other, bool team)
{
	if (!HasOpposition(row, team) || !HasOpposition(other, team)) return false;
	const auto a = Latest(row);
	const auto latest = Latest(other);
	const LeagueMatchEntry *peer = latest.matchId == a.matchId ? &latest : nullptr;
	if (!peer) {
		for (const auto &prior : other.prior) {
			if (prior.matchId == a.matchId) {
				peer = &prior;
				break;
			}
		}
	}
	if (!peer) return false;
	const auto &b = *peer;
	if (!team) {
		return a.opponents[0] == other.id && b.opponents[0] == row.id && !b.opponents[1] &&
			(!a.game.known || !b.game.known || a.game.won != b.game.won);
	}
	const auto pair = [](uint64_t x, uint64_t y, const std::array<uint64_t, 2> &ids) {
		return (x == ids[0] && y == ids[1]) || (x == ids[1] && y == ids[0]);
	};
	// A leaver can lose even when their teammate wins. Opposing winners are impossible.
	return pair(row.id, a.game.partnerId, b.opponents) && pair(other.id, b.game.partnerId, a.opponents) &&
		!(a.game.known && a.game.won && b.game.known && b.game.won);
}

using Accounts = std::unordered_map<uint64_t, const SteamLeagueRow *>;

inline bool Confirmed(const SteamLeagueRow &row, const Accounts &accounts, bool team)
{
	for (const auto id : row.lastOpponents) {
		const auto it = accounts.find(id);
		if (id && it != accounts.end() && Reciprocal(row, *it->second, team)) return true;
	}
	return false;
}

namespace recovery {
struct Range {
	int low = 0, high = 1000000;
};

// Old receipts have no points. Work from the oldest game forward, bounding missing scores by K.
// The updated score is monotone in both ratings, so agreement of the two extremes gives an exact value.
inline Range Before(const SteamLeagueRow &row, size_t index, const Accounts &accounts, int depth, int &budget)
{
	if (depth > 14 || budget <= 0) return {};
	--budget;
	int wins = row.wins, losses = row.losses;
	auto remove = [&](const LeagueLastMatch &game) {
		if (!game.known) return false;
		return --(game.won ? wins : losses) >= 0;
	};
	if (!remove(row.lastGame)) return {};
	for (size_t i = 0; i < index; ++i) if (!remove(row.prior[i].game)) return {};
	Range result{(std::max)(0, kSteamInitialGlory - losses * kSteamEloFactor),
		(std::min)(1000000, kSteamInitialGlory + wins * kSteamEloFactor)};
	if (index == row.prior.size() || budget <= 0) return result;
	const auto &entry = row.prior[index];
	if (!entry.game.known) return result;
	const Range mine = Before(row, index + 1, accounts, depth + 1, budget);
	const auto it = accounts.find(entry.opponents[0]);
	if (it == accounts.end() || !HasOpposition(*it->second, false)) return result;
	const auto &peer = *it->second;
	size_t other = 0;
	if (peer.lastMatch != entry.matchId) {
		while (other < peer.prior.size() && peer.prior[other].matchId != entry.matchId) ++other;
		if (other == peer.prior.size()) return result;
		++other;
	}
	const auto &opponents = other ? peer.prior[other - 1].opponents : peer.lastOpponents;
	const auto &game = other ? peer.prior[other - 1].game : peer.lastGame;
	if (opponents[0] != row.id || !game.known || game.won == entry.game.won) return result;
	const Range rival = Before(peer, other, accounts, depth + 1, budget);
	return {SteamGloryAfter(mine.low, rival.low - mine.low, entry.game.won),
		SteamGloryAfter(mine.high, rival.high - mine.high, entry.game.won)};
}

inline bool Previous(const SteamLeagueRow &row, const Accounts &accounts, bool team, SteamLeagueRow &out)
{
	if (!HasOpposition(row, team) || !row.lastGame.known || row.prior.empty() ||
		PriorCount(row, team) != static_cast<int>(row.prior.size())) return false;
	const auto &last = row.prior.front();
	if (!last.game.known) return false;
	out = row;
	out.lastMatch = last.matchId;
	out.lastOpponents = last.opponents;
	out.lastGame = last.game;
	out.prior.erase(out.prior.begin());
	--(row.lastGame.won ? out.wins : out.losses);
	out.score = row.scoreBefore;
	out.scoreBefore = -1;
	if (out.score < 0 && !team) {
		int budget = 512;
		const auto range = Before(row, 0, accounts, 0, budget);
		if (range.low != range.high) return false;
		out.score = range.low;
	}
	const int delta = row.lastGame.won ? row.score - out.score : out.score - row.score;
	return delta >= 0 && delta <= kSteamEloFactor && HasOpposition(out, team) && Confirmed(out, accounts, team);
}
}

template <size_t N>
inline std::vector<SteamLeagueRow> Standings(const std::vector<SteamLeagueRow> &reports, bool team,
	const BaselineEntry (&baseline)[N])
{
	Accounts accounts;
	std::vector<Baseline> states;
	for (const auto &row : reports) {
		states.push_back(CheckBaseline(row, team, baseline));
		if (states.back() != Baseline::Altered) accounts.emplace(row.id, &row);
	}
	std::vector<SteamLeagueRow> ranked;
	for (size_t i = 0; i < reports.size(); ++i) {
		const auto &row = reports[i];
		if (states[i] == Baseline::Altered || !Valid(row, team) || row.wins + row.losses == 0) continue;
		if (states[i] == Baseline::Unchanged || Confirmed(row, accounts, team)) ranked.push_back(row);
		else {
			SteamLeagueRow previous;
			if (recovery::Previous(row, accounts, team, previous) && CheckBaseline(previous, team, baseline) != Baseline::Altered)
				ranked.push_back(std::move(previous));
		}
	}
	std::stable_sort(ranked.begin(), ranked.end(), [](const auto &a, const auto &b) { return a.score > b.score; });
	for (size_t i = 0; i < ranked.size(); ++i) ranked[i].rank = static_cast<int>(i + 1);
	return ranked;
}

}
