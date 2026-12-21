// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 THIONG
// Part of Imperivm Resurrected. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

#include "core/clanroster.h"
#include "core/json.h"

struct WarPlayer {
	std::string tag, name, civ, result;
	int team = 0;
	bool own = false, academy = false;
};

struct WarFile {
	std::string sha256;
	int bytes = 0;
	bool freeUnitAttachment = false;
};
constexpr int kWarPngLimit = 8 * 1024 * 1024, kWarReplayLimit = 32 * 1024 * 1024;

struct WarGame {
	int64_t id = 0, at = 0;
	uint32_t durationMs = 0;
	std::string tag, map, endedBy, result;
	std::vector<WarPlayer> players;
	WarFile screenshot, replay;
	bool publicSummary = false;
};

struct WarHistory {
	std::vector<WarGame> games;
	bool more = false;
	bool Read(const Json &data, int64_t before);
};

// The private authorization for the host must never become part of the public Steam lobby mode.
bool ReadWarTicket(const Json &value, ClanRoster &roster, std::string &ticket);
