// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 THIONG
// Part of Imperivm Liga Steam. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#pragma once
#include <array>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "core/leaguelastmatch.h"
#include "net/steamleague.h"

struct SteamLeagueRow {
	uint64_t id = 0;
	std::string name;
	int score = kSteamInitialGlory, wins = 0, losses = 0, rank = 0;
	int64_t lastMatch = 0;
	std::array<uint64_t, 2> lastOpponents{};
	LeagueLastMatch lastGame;
	std::vector<LeagueMatchEntry> prior;
	int scoreBefore = -1;
};

struct SteamLeagueBoardView {
	bool loaded = false, loading = false, failed = false;
	bool ownRejected = false, awaitingOpponent = false;
	std::shared_ptr<const std::vector<SteamLeagueRow>> reports;
	SteamLeagueRow me;
	// Keep the raw upload for verification while showing the last confirmed result.
	SteamLeagueRow confirmed;
	bool HasConfirmed() const { return awaitingOpponent && confirmed.id == me.id && confirmed.rank > 0; }
	const SteamLeagueRow &Standing() const { return HasConfirmed() ? confirmed : me; }
	int total = 0;
	std::vector<SteamLeagueRow> top, around, page;
	bool pageLoading = false, pageLoaded = false, pageFailed = false;
	int pageTotal = 0;
	bool uploading = false, uploadFailed = false;
	int64_t uploadedMatch = 0;
};

SteamLeagueBoardView SteamLeagueBoardState(bool team);
std::array<std::string, 3> SteamLeagueMatchNames(const std::array<uint64_t, 3> &ids);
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
using Details = std::array<int32_t, 64>; // Steam's k_cLeaderboardDetailsMax.

inline bool OtherAccount(const SteamLeagueRow &row, uint64_t id)
{
	return (id >> 32) == (kIndividual >> 32) && static_cast<uint32_t>(id) != 0 && id != row.id;
}

inline bool OpponentsValid(const SteamLeagueRow &row, bool team)
{
	const auto &ids = row.lastOpponents;
	return OtherAccount(row, ids[0]) && (team ? OtherAccount(row, ids[1]) && ids[1] != ids[0] : !ids[1]);
}

inline bool PartnerValid(const SteamLeagueRow &row, uint64_t id)
{
	return OtherAccount(row, id) && id != row.lastOpponents[0] && id != row.lastOpponents[1];
}

// Slots 0..6 retain the score and rivals. The extension has its own version and zero-padded
// civilization IDs (24 ASCII bytes like game/civs.cpp), independent of the installed language.
constexpr int kSummaryVersion = 1, kCivWords = 6;
constexpr int kMyCiv = 12, kFirstCiv = kMyCiv + kCivWords, kDuelCount = kFirstCiv + kCivWords;
constexpr int kPartnerId = kDuelCount, kPartnerCiv = kPartnerId + 1, kSecondCiv = kPartnerCiv + kCivWords;
constexpr int kTeamCount = kSecondCiv + kCivWords;
static_assert(kTeamCount <= static_cast<int>(Details{}.size()));
constexpr int kDayMs = 24 * 60 * 60 * 1000;
// Older readers treat an out-of-range time as unknown. Keep all 64 words and the original match IDs.
constexpr uint32_t kScoreTimeBase = 0x40000000u;
constexpr uint32_t kTimeValues = kDayMs + 1;
constexpr std::array<const char *, 5> kMaps = {"", "continent", "coastal", "mountain_passes", "tournament"};
constexpr std::array<const char *, 4> kEndings = {"", "victory", "surrender", "opponent_left"};

template <size_t N>
inline int Token(const std::array<const char *, N> &names, const std::string &name)
{
	for (size_t i = 1; i < N; ++i) if (name == names[i]) return static_cast<int>(i);
	return 0;
}

inline bool CivChar(char c, bool first)
{
	return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (!first && (c == '_' || (c >= '0' && c <= '9')));
}

inline bool CivValid(const std::string &id)
{
	if (id.empty() || id.size() > kCivWords * 4) return false;
	for (size_t i = 0; i < id.size(); ++i) if (!CivChar(id[i], i == 0)) return false;
	return true;
}

inline void PutCiv(Details &d, int word, const std::string &id)
{
	if (!CivValid(id)) return;
	for (size_t i = 0; i < id.size(); ++i) d[word + i / 4] |= static_cast<int32_t>(id[i]) << (8 * (i % 4));
}

inline std::string GetCiv(const Details &d, int word)
{
	std::string id;
	for (int i = 0; i < kCivWords * 4; ++i) {
		const char c = static_cast<char>(static_cast<uint32_t>(d[word + i / 4]) >> (8 * (i % 4)));
		if (!c) continue;
		if (static_cast<int>(id.size()) != i || !CivChar(c, i == 0)) return {};
		id += c;
	}
	return id;
}

// After the complete last game, "IR", version 1 and a count in the low byte.
constexpr int kPriorMarker = 0x49520100;
inline constexpr int PriorWords(bool team) { return team ? 5 : 3; }
inline constexpr int PriorLimit(bool team)
{
	return (static_cast<int>(Details{}.size()) - (team ? kTeamCount : kDuelCount) - 1) / PriorWords(team);
}

inline bool CanAppendPrior(const SteamLeagueRow &row, const LeagueMatchEntry &entry, bool team, size_t count)
{
	if (entry.matchId <= 0 || entry.matchId > 999999999999999LL || entry.matchId == row.lastMatch ||
		count >= static_cast<size_t>(PriorLimit(team)) ||
		static_cast<int64_t>(row.wins) + row.losses < static_cast<int64_t>(count) + 2) return false;
	const auto &ids = entry.opponents;
	const auto partner = entry.game.partnerId;
	if (!OtherAccount(row, ids[0]) || (team ? !OtherAccount(row, ids[1]) || ids[0] == ids[1] : ids[1] != 0)) return false;
	if (partner && (!team || !OtherAccount(row, partner) || partner == ids[0] || partner == ids[1])) return false;
	int wins = 0, losses = 0;
	auto tally = [&](const LeagueLastMatch &game) {
		if (game.known) ++(game.won ? wins : losses);
	};
	tally(row.lastGame);
	tally(entry.game);
	for (size_t i = 0; i < count; ++i) {
		if (row.prior[i].matchId == entry.matchId) return false;
		tally(row.prior[i].game);
	}
	return wins <= row.wins && losses <= row.losses;
}

inline void AppendPrior(SteamLeagueRow &row, const LeagueMatchEntry &entry, bool team)
{
	if (CanAppendPrior(row, entry, team, row.prior.size())) row.prior.push_back(entry);
}

inline int PriorCount(const SteamLeagueRow &row, bool team)
{
	size_t count = 0;
	while (count < row.prior.size() && CanAppendPrior(row, row.prior[count], team, count)) ++count;
	return static_cast<int>(count);
}

inline int DetailCount(const SteamLeagueRow &row, bool team)
{
	if (!OpponentsValid(row, team)) return 5;
	if (!row.lastGame.known) return team ? 7 : 6;
	const int count = PriorCount(row, team);
	return (team ? kTeamCount : kDuelCount) + (count ? 1 + count * PriorWords(team) : 0);
}

// Steam tickets use at most 50 bits. The next 7 bits hold the result, map and ending.
inline void PutPrior(Details &d, const SteamLeagueRow &row, bool team)
{
	const int count = PriorCount(row, team);
	if (!count) return;
	int word = team ? kTeamCount : kDuelCount;
	d[word++] = kPriorMarker | count;
	for (int i = 0; i < count; ++i) {
		const auto &entry = row.prior[i];
		const auto &game = entry.game;
		const int result = !game.known ? 0 : game.won ? 1 : 2;
		d[word++] = static_cast<int32_t>(entry.matchId);
		d[word++] = static_cast<int32_t>(entry.matchId >> 32) | (result << 18) |
			(Token(kMaps, game.map) << 20) | (Token(kEndings, game.endedBy) << 23);
		d[word++] = static_cast<int32_t>(entry.opponents[0]);
		if (team) {
			d[word++] = static_cast<int32_t>(entry.opponents[1]);
			d[word++] = static_cast<int32_t>(game.partnerId);
		}
	}
}

inline void ReadPrior(SteamLeagueRow &row, const Details &d, int count, bool team)
{
	int word = team ? kTeamCount : kDuelCount;
	const int entries = d[word++] & 0xff;
	if (entries > PriorLimit(team) || count != word + entries * PriorWords(team)) return;
	for (int i = 0; i < entries; ++i) {
		LeagueMatchEntry entry;
		const uint32_t low = static_cast<uint32_t>(d[word++]);
		const uint32_t high = static_cast<uint32_t>(d[word++]);
		entry.matchId = (static_cast<int64_t>(high & 0x3ffffu) << 32) | low;
		entry.opponents[0] = kIndividual | static_cast<uint32_t>(d[word++]);
		auto &game = entry.game;
		if (team) {
			entry.opponents[1] = kIndividual | static_cast<uint32_t>(d[word++]);
			const uint32_t partner = static_cast<uint32_t>(d[word++]);
			if (partner) game.partnerId = kIndividual | partner;
		}
		const unsigned result = (high >> 18) & 3, map = (high >> 20) & 7, ending = (high >> 23) & 3;
		if ((high >> 25) || result == 3 || map >= kMaps.size()) continue;
		game.known = result != 0;
		game.won = result == 1;
		game.map = kMaps[map];
		game.endedBy = kEndings[ending];
		AppendPrior(row, entry, team);
	}
}

inline Details Encode(const SteamLeagueRow &row)
{
	Details d = {1, row.wins, row.losses, static_cast<int32_t>(row.lastMatch), static_cast<int32_t>(row.lastMatch >> 32),
		static_cast<int32_t>(row.lastOpponents[0]), static_cast<int32_t>(row.lastOpponents[1])};
	const auto &g = row.lastGame;
	if (!g.known) return d;
	d[7] = kSummaryVersion;
	d[8] = g.won ? 1 : 0;
	d[9] = g.durationMs <= kDayMs ? static_cast<int32_t>(g.durationMs) : 0;
	if (row.scoreBefore >= 0 && row.scoreBefore <= 1000000 && !row.prior.empty()) {
		const int points = g.won ? row.score - row.scoreBefore : row.scoreBefore - row.score;
		if (points >= 0 && points <= kSteamEloFactor)
			d[9] = static_cast<int32_t>(kScoreTimeBase + points * kTimeValues + d[9]);
	}
	d[10] = Token(kMaps, g.map);
	d[11] = Token(kEndings, g.endedBy);
	PutCiv(d, kMyCiv, g.myCiv);
	PutCiv(d, kFirstCiv, g.opponentCivs[0]);
	if (row.lastOpponents[1]) {
		if (PartnerValid(row, g.partnerId)) {
			d[kPartnerId] = static_cast<int32_t>(g.partnerId);
			PutCiv(d, kPartnerCiv, g.partnerCiv);
		}
		PutCiv(d, kSecondCiv, g.opponentCivs[1]);
	}
	PutPrior(d, row, row.lastOpponents[1] != 0);
	return d;
}

inline void ReadSummary(SteamLeagueRow &row, const Details &d, bool team)
{
	if (d[7] != kSummaryVersion || (d[8] != 0 && d[8] != 1)) return;
	auto &g = row.lastGame;
	g.known = true;
	g.won = d[8] == 1;
	const uint32_t time = static_cast<uint32_t>(d[9]);
	if (time <= kDayMs) g.durationMs = time;
	else if (time >= kScoreTimeBase && time - kScoreTimeBase < (kSteamEloFactor + 1) * kTimeValues) {
		const int points = static_cast<int>((time - kScoreTimeBase) / kTimeValues);
		row.scoreBefore = row.score + (g.won ? -points : points);
		g.durationMs = (time - kScoreTimeBase) % kTimeValues;
	}
	if (d[10] > 0 && d[10] < static_cast<int>(kMaps.size())) g.map = kMaps[d[10]];
	if (d[11] > 0 && d[11] < static_cast<int>(kEndings.size())) g.endedBy = kEndings[d[11]];
	g.myCiv = GetCiv(d, kMyCiv);
	g.opponentCivs[0] = GetCiv(d, kFirstCiv);
	if (team) {
		const uint64_t partner = kIndividual | static_cast<uint32_t>(d[kPartnerId]);
		if (PartnerValid(row, partner)) {
			g.partnerId = partner;
			g.partnerCiv = GetCiv(d, kPartnerCiv);
		}
		g.opponentCivs[1] = GetCiv(d, kSecondCiv);
	}
}

inline bool Valid(const SteamLeagueRow &row, bool team = false)
{
	if (!team && SteamDuelExcluded(row.id)) return false;
	if (!row.id || row.score < 0 || row.score > 1000000 || row.wins < 0 || row.wins > 10000000 ||
		row.losses < 0 || row.losses > 10000000 || row.lastMatch <= 0) return false;
	// Steam stores client-supplied totals. Even against an extreme favourite, a win cannot earn more than K.
	return team || (row.score <= kSteamInitialGlory + kSteamEloFactor * row.wins &&
		row.score >= kSteamInitialGlory - kSteamEloFactor * row.losses);
}

inline bool Decode(SteamLeagueRow &row, const Details &details, int count, bool team = false)
{
	if (count < 5 || count > static_cast<int>(details.size()) || details[0] != 1 || details[4] < 0) return false;
	row.wins = details[1];
	row.losses = details[2];
	row.lastMatch = (static_cast<int64_t>(details[4]) << 32) | static_cast<uint32_t>(details[3]);
	row.lastOpponents = {};
	row.lastGame = {};
	row.prior.clear();
	row.scoreBefore = -1;
	const int summary = team ? kTeamCount : kDuelCount;
	if (count == (team ? 7 : 6) || (count > 7 && (team || !details[6]))) {
		row.lastOpponents[0] = kIndividual | static_cast<uint32_t>(details[5]);
		if (team) row.lastOpponents[1] = kIndividual | static_cast<uint32_t>(details[6]);
		if (!OpponentsValid(row, team)) row.lastOpponents = {};
		else if (count == summary) ReadSummary(row, details, team);
		else if (count > summary && (details[summary] & ~0xff) == kPriorMarker) {
			ReadSummary(row, details, team);
			if (row.lastGame.known) ReadPrior(row, details, count, team);
		}
	}
	return Valid(row, team);
}

enum class Update { Reject, AlreadyApplied, Write };

inline Update Compare(const SteamLeagueRow &current, const SteamLeagueRow &next, bool team = false)
{
	if (!Valid(next, team) || current.id != next.id) return Update::Reject;
	if (next.lastMatch == current.lastMatch) {
		return current.wins == next.wins && current.losses == next.losses && current.score == next.score ?
			Update::AlreadyApplied : Update::Reject;
	}
	if (!team && (next.score > current.score + kSteamEloFactor || next.score < current.score - kSteamEloFactor)) return Update::Reject;
	const bool won = next.wins == current.wins + 1 && next.losses == current.losses && next.score >= current.score;
	const bool lost = next.losses == current.losses + 1 && next.wins == current.wins && next.score <= current.score;
	return won || lost ? Update::Write : Update::Reject;
}

// A new match can replace a pending report only while Steam still holds exactly the row we checked.
inline Update CompareUpload(const SteamLeagueBoardView &board, const SteamLeagueRow &current, const SteamLeagueRow &next, bool team)
{
	if (next.lastMatch == current.lastMatch || !board.HasConfirmed()) return Compare(current, next, team);
	if (board.ownRejected || current.id != board.me.id || current.score != board.me.score || Encode(current) != Encode(board.me) ||
		next.lastMatch == board.confirmed.lastMatch) return Update::Reject;
	return Compare(board.confirmed, next, team);
}
}
