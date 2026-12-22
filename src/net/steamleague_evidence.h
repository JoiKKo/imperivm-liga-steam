// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 THIONG
// Part of Imperivm Liga Steam. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#pragma once
#include <array>
#include <cstdint>
#include <unordered_map>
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

template <size_t N>
inline std::vector<SteamLeagueRow> Standings(const std::vector<SteamLeagueRow> &reports, bool team,
	const BaselineEntry (&baseline)[N])
{
	std::unordered_map<uint64_t, const SteamLeagueRow *> accounts;
	std::vector<Baseline> states;
	for (const auto &row : reports) {
		states.push_back(CheckBaseline(row, team, baseline));
		if (states.back() != Baseline::Altered) accounts.emplace(row.id, &row);
	}
	std::vector<SteamLeagueRow> ranked;
	for (size_t i = 0; i < reports.size(); ++i) {
		const auto &row = reports[i];
		if (states[i] == Baseline::Altered || !Valid(row, team) || row.wins + row.losses == 0) continue;
		if (states[i] == Baseline::NewMatch) {
			bool confirmed = false;
			for (const auto id : row.lastOpponents) {
				const auto it = accounts.find(id);
				if (id && it != accounts.end() && Reciprocal(row, *it->second, team)) confirmed = true;
			}
			if (!confirmed) continue;
		}
		ranked.push_back(row);
		ranked.back().rank = static_cast<int>(ranked.size());
	}
	return ranked;
}

}
