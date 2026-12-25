// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Imperivm Liga Steam contributors
// Part of Imperivm Liga Steam. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#pragma once

#include <cstdint>
#include <cstring>
#include <vector>

#include "core/leagueseats.h"

namespace transportstart {

constexpr unsigned kFirstTurn = 20;

// Steam keeps room numbers reserved for returning players even after they leave the room.
struct StartupRejoin {
	uint64_t started = 0, lobby = 0, owner = 0;
	uint32_t membership = 0;
	MatchSeatNumbers seats;
	std::vector<SeatMember> members;

	bool Active(uint64_t now, uint64_t room, uint32_t generation, bool playing, bool coordinated, unsigned tick) const
	{
		return lobby && lobby == room && membership == generation && playing && !coordinated && tick < kFirstTurn &&
			now >= started && now - started < 30000;
	}

	bool Connected(uint64_t peer, int number, int slot, int host, unsigned connected) const
	{
		if (!peer || peer == owner || number <= 0 || slot < 0 || slot >= 8 || slot == host || host < 0 || host >= 8 ||
			seats.number[slot] != number || !(connected & (1u << slot))) return false;
		auto original = seats;
		original.local = host;
		return MatchSeatSteamIds(original, members, owner).For(slot) == peer;
	}
};

// CNetTransport's constructor initializes the previous ticks but leaves the local request and its notice flag untouched.
struct PauseRequest {
	int32_t toggle;
	int32_t notice;
};

inline void SetRequest(void *transport, PauseRequest request)
{
	std::memcpy(static_cast<char *>(transport) + 0x3f8, &request, sizeof(request));
}

// The engine skips decoding remote inputs for packet 1. Defer a real request made during loading until packet 2.
template<typename Advance>
inline void *AdvanceFirst(void *transport, Advance advance)
{
	PauseRequest request;
	std::memcpy(&request, static_cast<char *>(transport) + 0x3f8, sizeof(request));
	SetRequest(transport, {});
	void *result = advance(transport);
	if (request.toggle) SetRequest(transport, request);
	return result;
}

inline unsigned ReloadMask(unsigned connected, int host, int returning)
{
	if (host < 0 || host >= 8 || returning < 0 || returning >= 8 || connected > 0xff ||
		!(connected & (1u << host)) || (connected & (1u << returning))) return 0;
	return connected | (1u << returning);
}

// The constructor builds both remote masks from all reserved addresses. Keep the addresses for subsequent rejoins.
inline void RestrictPeers(void *transport, void *gate, unsigned mask)
{
	if (!gate) return;
	uint8_t &remote = static_cast<uint8_t *>(gate)[0x108];
	remote &= static_cast<uint8_t>(mask);
	static_cast<uint8_t *>(transport)[0x400] = remote;
}

inline std::vector<uint64_t> ReloadPeers(unsigned connected, int host, int returning, const uint32_t *addresses,
	const std::vector<SeatMember> &room, uint64_t owner, uint64_t returningId)
{
	const unsigned mask = ReloadMask(connected, host, returning);
	if (!mask) return {};
	MatchSeatNumbers seats;
	seats.local = host;
	for (int i = 0; i < 8; ++i) seats.number[i] = RoomNumberOfAddress(addresses[i]);
	if (!seats.number[host]) return {};
	const MatchSeatIds ids = MatchSeatSteamIds(seats, room, owner);
	if (!returningId || ids.For(returning) != returningId) return {};
	std::vector<uint64_t> peers;
	for (int i = 0; i < 8; ++i) {
		if (!(mask & (1u << i)) || i == host) continue;
		if (!ids.For(i)) return {};
		peers.push_back(ids.For(i));
	}
	return peers;
}

}
