// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Imperivm Resurrected contributors
// Part of Imperivm Liga Steam. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#pragma once
#include "net/steamnet.h"
#include "net/turnsession.h"

#include <cstdint>
#include <string>

namespace turns {
// A transiently incomplete Steam member list cannot decide the transport.
// The native gate omits the local seat. AI slots have no remote connection.
inline bool OnlyLocalHuman(unsigned local, unsigned remoteMask, unsigned humans)
{
	return local < kSeats && !remoteMask && humans == (1u << local);
}

inline const char *GameExclusion(int visibility, bool league, const std::string &mode, bool savedGame)
{
	// Password-protected games use public visibility. Tournament rooms can also be public.
	if (league) return "league or tournament rules";
	if (mode.rfind("WAR CLANS ", 0) == 0) return "clan war";
	if (visibility != 0 && visibility != 1) return "unlisted room";
	if (savedGame) return "saved game";
	return nullptr;
}

inline const char *RoomExclusion(const OnlineRoom &room)
{
	const auto &info = room.info;
	if (!room.id) return "no Steam lobby";
	if (info.lan) return "LAN";
	// The player lobby advertises a different lobby for the broadcast.
	// Viewers join that second lobby and never take a native seat.
	if (info.spectate || info.specOnly || info.specLobby == room.id) return "spectator session";
	if (const auto why = GameExclusion(info.visibility, !info.leagueTag.empty() || info.dropAi, info.mode, !info.saveName.empty())) return why;
	if (room.contentSync) return "content sync";
	return nullptr;
}

inline bool CanChooseMode(const OnlineRoom &room)
{
	return !RoomExclusion(room) && !room.info.playing && !room.info.startedMs && room.transfer.key.empty();
}

// Steam publishes and acknowledges both settings atomically. The prefix also identifies returnable games.
constexpr char kPauseSuffix[] = "/pause";

inline std::string ModeKey(bool on, uint64_t owner, uint64_t revision, bool reconnectPause = false)
{
	return (on ? "1/" : "0/") + std::to_string(owner) + "/" + std::to_string(revision) +
		(on && reconnectPause ? kPauseSuffix : "");
}

inline std::string InitialModeKey(const OnlineCreateSettings &settings, uint64_t owner)
{
	// Save metadata arrives after creation. Publish revision zero only for fresh, eligible lobbies.
	if (GameExclusion(settings.visibility, !settings.leagueTag.empty(), settings.mode, settings.savedGame)) return {};
	return ModeKey(true, owner, 0);
}

inline bool ModeEnabled(const std::string &key)
{
	return key.compare(0, 2, "1/") == 0;
}

inline void ReadTurnMode(OnlineLobby &info, const std::string &key)
{
	constexpr size_t n = sizeof(kPauseSuffix) - 1;
	info.turnModeKey = key;
	info.coordinatedTurns = ModeEnabled(key);
	info.reconnectPause = info.coordinatedTurns && key.size() >= n && key.compare(key.size() - n, n, kPauseSuffix) == 0;
}

inline bool CanSetMode(const OnlineRoom &room, bool on, bool reconnectPause)
{
	return room.owner && CanChooseMode(room) && (!reconnectPause || (on && room.info.coordinatedTurns));
}

inline bool ModeSynced(const OnlineRoom &shown, const OnlineRoom &current, uint64_t pending)
{
	return shown.id && shown.id == current.id && current.id != pending && shown.owner == current.owner &&
		shown.turnModeReady && current.turnModeReady && shown.info.turnModeKey == current.info.turnModeKey;
}

inline bool ModeConfirmed(const std::string &key, const char *echo)
{
	return key.empty() || (echo && key == echo);
}

inline bool EligibleRoom(const OnlineRoom &room)
{
	return room.info.coordinatedTurns && !RoomExclusion(room);
}

// An acceptance from the current Steam owner is an invitation for the
// returning Steam account, limited to its reserved seat in this match.
inline bool ReturnInvitation(const OnlineLobby &info, uint64_t sender, uint64_t match, uint64_t owner)
{
	return sender && match && sender == owner && sender == info.owner && info.playing && info.startedMs > 0 &&
		static_cast<uint64_t>(info.startedMs) == match && info.myNumber > 0 && !info.kickedMe &&
		!info.spectate && !info.specOnly && info.coordinatedTurns &&
		!GameExclusion(info.visibility, !info.leagueTag.empty() || info.dropAi, info.mode, !info.saveName.empty());
}

inline bool Membership(const OnlineRoom &online, const Room &room, uint64_t me, unsigned &mask, unsigned &owner)
{
	if (!EligibleRoom(online) || !online.info.playing || online.id != room.lobby ||
		online.info.startedMs != static_cast<long long>(room.match) || room.local >= kSeats ||
		!room.roster[room.local] || me != room.roster[room.local]) return false;
	// Steam can change GetLobbyOwner before the new owner publishes hostid.
	// Wait for one consistent snapshot, keeping the original seat numbers.
	unsigned present = 0, host = kSeats;
	for (const auto &m : online.members) {
		if (!m.id) return false;
		unsigned seat = 0;
		while (seat < kSeats && room.roster[seat] != m.id) ++seat;
		if (seat == kSeats || (present & (1u << seat)) ||
			m.owner != (m.id == online.info.owner) || m.me != (seat == room.local)) return false;
		present |= 1u << seat;
		if (m.owner) host = seat;
	}
	if (!(present & (1u << room.local)) || host == kSeats || online.owner != (host == room.local)) return false;
	mask = present;
	owner = host;
	return true;
}
}
