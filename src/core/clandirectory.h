// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 THIONG
// Part of Imperivm Resurrected. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#pragma once
#include <cstdint>
#include <map>
#include <set>
#include <string>
#include <vector>

#include "core/clanroster.h"

struct ClanSummary {
	uint64_t leader = 0;
	std::string tag;
	int members = 0, academy = 0;
	int points = 1000, wins = 0, losses = 0;
};

struct ClanDirectory {
	std::vector<ClanSummary> clans;
	Clan mine;
	std::map<uint64_t, ClanRole> invitations, pending;
	bool Read(const Json &value, uint64_t me);
	bool Matches(const ClanRoster &roster, const std::set<uint64_t> &leaders) const;
};

struct ClanName {
	std::string tag;
	bool academy = false;
};
using ClanNames = std::map<uint64_t, ClanName>;

bool ReadClanNames(const Json &value, const std::set<uint64_t> &requested, ClanNames &names);
