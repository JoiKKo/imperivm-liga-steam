// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 THIONG
// Part of Imperivm Resurrected. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

#include "core/league.h"

// The existing profile and chat renderers accept this adornment. Liga Steam uses the league badge only.
enum class PatronTier { None, Gold, Silver, Bronze, Top10, Patron, Dev };

struct PatronInfo {
	int place = 0;
	PatronTier tier = PatronTier::None;
};

inline PatronInfo PatronOf(uint64_t) { return {}; }

LeagueBadge PlayerBadgeOf(uint64_t id);
LeagueFrame PlayerFrameOf(uint64_t id);
bool PlayerLinkedOf(uint64_t id);
// Only the web league requests its player's badge and frame. Steam never queries a web service here.
void PatronsWatch(const std::vector<uint64_t> &ids);
void PatronsForget(uint64_t id);
