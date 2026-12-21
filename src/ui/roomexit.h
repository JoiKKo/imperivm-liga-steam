// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 THIONG
// Part of Imperivm Resurrected. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#pragma once
#include <cstdint>

namespace mpui_impl {
// The engine posts a menu switch. Its room can still be active after Leave returns.
struct SteamRoomExit {
	enum class Step { Wait, Retry, LeaveSteam, Superseded, Failed };

	uint64_t epoch = 0;
	uint32_t membership = 0;
	uint32_t sentAt = 0;
	unsigned attempts = 0;

	bool Pending() const { return epoch != 0; }

	bool Begin(uint64_t nativeRoom, uint32_t generation, uint32_t now)
	{
		if (Pending() || !nativeRoom || !generation) return false;
		*this = {nativeRoom, generation, now, 1};
		return true;
	}

	Step Tick(uint64_t activeEpoch, uint32_t generation, uint32_t now)
	{
		if (!Pending()) return Step::Wait;
		if (generation != membership || (activeEpoch && activeEpoch != epoch)) {
			*this = {};
			return Step::Superseded;
		}
		if (!activeEpoch) {
			epoch = 0;
			return Step::LeaveSteam;
		}
		if (now - sentAt < 1000) return Step::Wait;
		if (attempts == 3) {
			*this = {};
			return Step::Failed;
		}
		++attempts;
		sentAt = now;
		return Step::Retry;
	}

	// Until the Steam thread processes the leave, an old snapshot would trigger auto-entry.
	bool HideClosed(uint32_t generation) const
	{
		return !Pending() && membership && membership == generation;
	}
};
}
