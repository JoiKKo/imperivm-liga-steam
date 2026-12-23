// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 THIONG
// Part of Imperivm Liga Steam. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#pragma once
#include <cstdint>

// The native receiver queues packets for the next turn without stamping them.
// At high uptimes AdvanceTick can mistake zero for a time in the future.
// Unsigned distances also keep a genuine arrival at the clock wrap valid.
inline uint32_t NetTurnArrival(uint32_t start, uint32_t now, uint32_t arrival)
{
	const uint32_t elapsed = arrival - start;
	if (elapsed > now - start) return start;

	// AdvanceTick subtracts the peer delay, takes the latest arrival and adds
	// one. BuildLocalTick sends only 16 bits of that 32-bit suggestion.
	constexpr uint32_t kLastArrival = UINT16_MAX - 1u;
	return elapsed > kLastArrival ? start + kLastArrival : arrival;
}
