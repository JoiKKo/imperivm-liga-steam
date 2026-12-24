// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Imperivm Resurrected contributors
// Part of Imperivm Liga Steam. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#pragma once
#include "net/turnqueue.h"

#include <array>
#include <cstdint>
#include <cstring>
#include <string>

namespace turns {
enum class ReturnStatus { Allow, Wait, UnknownSeat, Excluded, Ended };

// The active session drops retired seats. Keep the original assignments across
// a shared reload so a second player can still reclaim their own army.
struct ReturnRoster {
	uint64_t lobby = 0, match = 0;
	std::array<uint64_t, kSeats> players{};
	uint32_t generation = 0, excluded = 0;

	unsigned Absent(unsigned active) const
	{
		unsigned missing = 0;
		for (unsigned i = 0; i < kSeats; ++i) {
			if (players[i] && !(active & (1u << i))) missing |= 1u << i;
		}
		return missing;
	}

	ReturnStatus Check(uint64_t peer, int slot, unsigned active, bool changing, bool ended) const
	{
		if (ended) return ReturnStatus::Ended;
		if (!peer || slot < 0 || slot >= static_cast<int>(kSeats) || players[slot] != peer) return ReturnStatus::UnknownSeat;
		if (excluded & (1u << slot)) return ReturnStatus::Excluded;
		if (changing || (active & (1u << slot))) return ReturnStatus::Wait;
		if (!(active & (active - 1))) return ReturnStatus::Ended;
		return ReturnStatus::Allow;
	}

	bool Valid(unsigned active) const
	{
		if (!lobby || !match || !generation || !SessionId() || !(active & (active - 1)) ||
			(active & excluded) || (active | excluded) >= (1u << kSeats)) return false;
		for (unsigned i = 0; i < kSeats; ++i) {
			if (!players[i] && ((active | excluded) & (1u << i))) return false;
			for (unsigned j = 0; j < i; ++j) {
				if (players[i] && players[i] == players[j]) return false;
			}
		}
		return true;
	}

	bool Follows(const ReturnRoster &previous, unsigned newlyExcluded) const
	{
		return generation && generation == previous.generation + 1 && match == previous.match &&
			lobby == previous.lobby && players == previous.players && excluded == (previous.excluded | newlyExcluded);
	}

	// Steam retains the start timestamp across a reload. Distinguish the new
	// turn stream from old packets still queued on the reliable channel.
	uint64_t SessionId() const { return match ^ (uint64_t(generation) << 32); }
};
static_assert(sizeof(ReturnRoster) == 88);

inline bool ReadReturnRoster(const std::string &wire, size_t offset, unsigned active, ReturnRoster &out)
{
	if (offset > wire.size()) return false;
	out = {};
	if (wire.size() == offset) return true;
	if (wire.size() - offset != sizeof(ReturnRoster)) return false;
	ReturnRoster roster;
	std::memcpy(&roster, wire.data() + offset, sizeof roster);
	if (!roster.Valid(active)) return false;
	out = roster;
	return true;
}

// Steam admits a returning player before the freeze order. They do not
// participate in the current turn stream or its migration.
inline bool PlayingMembers(unsigned &present, unsigned owner, unsigned local, unsigned active, unsigned excluded)
{
	const unsigned playing = present & (active | excluded);
	if (owner >= kSeats || local >= kSeats || !(playing & (1u << owner)) || !(playing & (1u << local))) return false;
	// A temporary visitor must never be mistaken for an empty room.
	if (playing == (1u << local) && present != playing) return false;
	present = playing;
	return true;
}
}
