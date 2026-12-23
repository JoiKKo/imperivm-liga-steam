// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 THIONG
// Part of Imperivm Liga Steam. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#include "ui/matchseats.h"

#include <cstdint>
#include <string>
#include <vector>

#include "game/roomseat.h"
#include "i18n/tr.h"
#include "net/rejoin.h"
#include "net/steamnet.h"

MatchSeatIds ReadMatchSeats()
{
	const uint64_t ownId = SteamOwnId();
	if (!ownId) return {};
	const MatchSeatNumbers seats = GameMatchSeatNumbers();
	if (seats.local < 0) return {};
	const OnlineRoom room = SteamCurrentRoom();
	if (!room.id || !room.info.playing || room.info.lan || room.info.spectate) return {};
	std::vector<SeatMember> members;
	for (const OnlineMember &m : room.members) members.push_back({m.id, {}, m.number});
	return MatchSeatSteamIds(seats, members, ownId);
}

void MarkDepartedPlayer(int seat, std::string &displayName)
{
	if (seat >= 0 && seat < 8 && (RejoinDepartedSeats() & (1u << seat))) displayName += Tr(" (left)");
}
