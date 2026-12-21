// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 THIONG
// Part of Imperivm Resurrected. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#pragma once
#include <array>
#include <cstdint>
#include <string>
#include <vector>

struct SteamLeagueRow {
	uint64_t id = 0;
	std::string name;
	int score = 1000, wins = 0, losses = 0, rank = 0;
	int64_t lastMatch = 0;
	std::array<uint64_t, 2> lastOpponents{};
};

struct SteamLeagueBoardView {
	bool loaded = false, loading = false, failed = false;
	SteamLeagueRow me;
	int total = 0;
	std::vector<SteamLeagueRow> top, around, page;
	bool pageLoading = false, pageLoaded = false, pageFailed = false;
	int pageTotal = 0;
	bool uploading = false, uploadFailed = false;
	int64_t uploadedMatch = 0;
};

SteamLeagueBoardView SteamLeagueBoardState(bool team);
std::array<std::string, 2> SteamLeagueOpponentNames(const std::array<uint64_t, 2> &ids);
void SteamLeagueBoardRefresh(bool team, bool force = false);
void SteamLeagueBoardPage(bool team, int offset, int limit, bool aroundMe, bool friends = false);
// Absolute totals including this game. The Steam thread checks the previous entry again before replacing it.
bool SteamLeagueBoardUpload(bool team, const SteamLeagueRow &result);

void SteamLeagueBoardTick();
bool SteamLeagueBoardCallback(uint64_t call, int callback, const void *data, unsigned bytes);

namespace steamleague_board {

inline const char *BoardName(bool team)
{
	return team ? "IR_S1_2v2" : "IR_S1_1v1";
}

// Keep the original five fields. Only public individual Steam accounts can be represented by their low 32 bits.
constexpr uint64_t kIndividual = 0x0110000100000000ULL;
using Details = std::array<int32_t, 7>;
inline bool OpponentsValid(const SteamLeagueRow &row, bool team)
{
	const auto valid = [&](uint64_t id) {
		return (id >> 32) == (kIndividual >> 32) && static_cast<uint32_t>(id) != 0 && id != row.id;
	};
	const auto &ids = row.lastOpponents;
	return valid(ids[0]) && (team ? valid(ids[1]) && ids[1] != ids[0] : !ids[1]);
}

inline int DetailCount(const SteamLeagueRow &row, bool team)
{
	return OpponentsValid(row, team) ? (team ? 7 : 6) : 5;
}

inline Details Encode(const SteamLeagueRow &row)
{
	return {1, row.wins, row.losses, static_cast<int32_t>(row.lastMatch), static_cast<int32_t>(row.lastMatch >> 32),
		static_cast<int32_t>(row.lastOpponents[0]), static_cast<int32_t>(row.lastOpponents[1])};
}

inline bool Valid(const SteamLeagueRow &row)
{
	return row.id && row.score >= 0 && row.score <= 1000000 && row.wins >= 0 && row.wins <= 10000000 &&
		row.losses >= 0 && row.losses <= 10000000 && row.lastMatch > 0;
}

inline bool Decode(SteamLeagueRow &row, const Details &details, int count, bool team = false)
{
	if (count < 5 || count > static_cast<int>(details.size()) || details[0] != 1 || details[4] < 0) return false;
	row.wins = details[1];
	row.losses = details[2];
	row.lastMatch = (static_cast<int64_t>(details[4]) << 32) | static_cast<uint32_t>(details[3]);
	row.lastOpponents = {};
	if (count == (team ? 7 : 6)) {
		row.lastOpponents[0] = kIndividual | static_cast<uint32_t>(details[5]);
		if (team) row.lastOpponents[1] = kIndividual | static_cast<uint32_t>(details[6]);
		if (!OpponentsValid(row, team)) row.lastOpponents = {};
	}
	return Valid(row);
}

enum class Update { Reject, AlreadyApplied, Write };

inline Update Compare(const SteamLeagueRow &current, const SteamLeagueRow &next)
{
	if (!Valid(next) || current.id != next.id) return Update::Reject;
	if (next.lastMatch == current.lastMatch) {
		return current.wins == next.wins && current.losses == next.losses && current.score == next.score ?
			Update::AlreadyApplied : Update::Reject;
	}
	const bool won = next.wins == current.wins + 1 && next.losses == current.losses && next.score >= current.score;
	const bool lost = next.losses == current.losses + 1 && next.wins == current.wins && next.score <= current.score;
	return won || lost ? Update::Write : Update::Reject;
}
}
