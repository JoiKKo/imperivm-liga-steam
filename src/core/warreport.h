// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 THIONG
// Part of Imperivm Resurrected. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

#include "core/clanroster.h"
#include "core/league.h"

// The host's start timestamp, published by Steam, identifies the same game on every computer.
Json WarStartBody(uint64_t lobby, int64_t startedAt, uint64_t actor, const std::string &ticket, const std::vector<uint64_t> &members);
Json WarReportBody(uint64_t lobby, int64_t startedAt, uint64_t actor, const LeagueReport &report, bool decided);
// Only a leader playing an even, two-clan match may propose a ranked result against the other leader.
bool WarClanOutcome(const Json &body, const ClanRoster &roster, bool academy, uint64_t actor, uint64_t &opponent, bool &won);

// The start and the result use the same key. A later report after rejoining can replace a pending disconnect.
void WarQueueAdd(std::vector<LeagueQueuedReport> &items, const LeagueQueuedReport &item);
int WarQueueDue(const std::vector<LeagueQueuedReport> &items, uint64_t actor, int64_t now);
