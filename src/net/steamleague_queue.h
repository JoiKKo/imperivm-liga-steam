// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 THIONG
// Part of Imperivm Liga Steam. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#pragma once
#include <algorithm>
#include <charconv>
#include <cstdint>
#include <string>
#include <vector>
#include "core/leagueranked.h"

enum class SteamQueuePhase { Idle, Searching, Found, Accepted, Ready, Failed };

struct SteamQueueView {
	SteamQueuePhase phase = SteamQueuePhase::Idle;
	std::string queue, error;
	int searching = 0;
	LeagueSearchWindow window;
	// The Steam timestamp at monotonic tick zero, fixed for the duration of a search and its room.
	int64_t clockBase = 0;
	int64_t since = 0, matchId = 0, acceptBy = 0, readyAt = 0, roomAt = 0;
	uint64_t room = 0;
	std::vector<LeaguePlayerCard> players;
};

SteamQueueView SteamQueueState();
void SteamQueueJoin(const std::string &queue, int glory, int wins, int losses);
void SteamQueueLeave(bool started = false);
void SteamQueueAnswer(bool accept);
void SteamQueueRoom(uint64_t lobby);
void SteamQueueReady(bool ready);

// Steam thread. The queue lives in a searchable invisible lobby alongside the actual game room.
void SteamQueueTick();
bool SteamQueueCallback(uint64_t call, int callback, const void *data, unsigned bytes);
bool SteamQueueDelayLobbySearch();
bool SteamQueueRoomMatches(uint64_t lobby);
bool SteamQueueOwnsLobby(uint64_t lobby);
void SteamQueueDisconnected();

namespace steamqueue {

inline uint64_t Number(const std::string &s, uint64_t invalid = 0)
{
	uint64_t n = 0;
	const auto result = std::from_chars(s.data(), s.data() + s.size(), n);
	return result.ec == std::errc() && result.ptr == s.data() + s.size() ? n : invalid;
}

// The invisible queue lobby, the Steam game room and the engine's slots can change on different frames.
inline bool CanStart(const SteamQueueView &q, int64_t match, uint64_t room, uint64_t host, bool team,
	int humans, std::vector<uint64_t> members)
{
	const size_t seats = team ? 4 : 2;
	if (!room || !host || match <= 0 || q.phase != SteamQueuePhase::Ready || q.matchId != match || q.room != room ||
		q.queue != (team ? "2v2" : "1v1") || q.players.size() != seats || members.size() != seats || humans != static_cast<int>(seats)) return false;
	if (std::count(members.begin(), members.end(), host) != 1) return false;
	for (const auto &card : q.players) {
		const auto id = Number(card.steamId);
		const auto found = std::find(members.begin(), members.end(), id);
		if (!id || card.host != (id == host) || !card.accepted || !card.inRoom || !card.ready || found == members.end()) return false;
		members.erase(found);
	}
	return true;
}

inline LeagueSearchWindow Window(int glory, int64_t waited)
{
	if (waited >= 120000) return {true, -1, -1};
	const int radius = 200 + static_cast<int>((std::max)(int64_t(0), waited) / 20000) * 100;
	return {true, (std::max)(0, glory - radius), glory + radius};
}

inline bool InWindow(const LeagueSearchWindow &window, int glory)
{
	return glory >= window.from && (window.to < 0 || glory <= window.to);
}

// A simultaneous search must never send two lobbies to one another. Only move down in lobby id.
inline bool BetterLobby(uint64_t current, uint64_t candidate, uint64_t best, int gap, int bestGap)
{
	return candidate && (!current || candidate < current) &&
		(!best || gap < bestGap || (gap == bestGap && candidate < best));
}

// Room tags and the persistent match log accept at most 15 decimal digits. The Steam id itself is 17 or 18 digits.
inline int64_t MatchId(uint64_t lobby, int64_t acceptBy)
{
	return 1 + static_cast<int64_t>((lobby ^ (static_cast<uint64_t>(acceptBy / 1000) << 19)) & ((1ull << 49) - 1));
}

// Ordering by SteamID makes every peer see the same offer. For four players, pair the strongest with the weakest.
inline bool Arrange(std::vector<LeaguePlayerCard> &cards, const std::string &host, const std::string &own, int seats)
{
	if ((seats != 2 && seats != 4) || static_cast<int>(cards.size()) != seats) return false;
	std::sort(cards.begin(), cards.end(), [](const auto &a, const auto &b) { return a.steamId < b.steamId; });
	bool hasHost = false, hasOwn = false;
	std::string last;
	for (auto &card : cards) {
		if (!Number(card.steamId) || card.steamId == last) return false;
		last = card.steamId;
		card.team = 0;
		card.host = card.steamId == host;
		hasHost |= card.host;
		hasOwn |= card.steamId == own;
	}
	if (!hasHost || !hasOwn) return false;
	if (seats == 4) {
		const auto extremes = std::minmax_element(cards.begin(), cards.end(), [](const auto &a, const auto &b) { return a.glory < b.glory; });
		const bool ownerAtEnd = extremes.first->host || extremes.second->host;
		for (auto it = cards.begin(); it != cards.end(); ++it) {
			it->team = ((it == extremes.first || it == extremes.second) == ownerAtEnd) ? 1 : 2;
		}
	}
	return true;
}

inline std::string Roster(const std::vector<LeaguePlayerCard> &cards)
{
	std::string out;
	for (const auto &p : cards) {
		out += (p.host ? "H" : "P") + p.steamId + "/" + std::to_string(p.team) + "/" + std::to_string(p.glory) + "/";
		out += std::to_string(p.wins) + "/" + std::to_string(p.losses) + ";";
	}
	return out;
}

}
