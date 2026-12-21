// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 THIONG
// Part of Imperivm Resurrected. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#pragma once
#include <cstdint>
#include <string>
#include "core/leagueranked.h"
#include "net/steamleague_queue.h"

namespace steamleague {

LeagueSeason Season();
LeagueMatchTicket Ticket(const SteamQueueView &q, const std::string &own, const std::string &content);
LeagueRankedResult Score(const LeagueMatchTicket &t, const LeagueReport &r, const std::string &own);
Json SaveTicket(const LeagueMatchTicket &t);
LeagueMatchTicket RestoreTicket(const Json &j, const std::string &own, const std::string &content);
Json HistoryEntry(const LeagueMatchTicket &t, const LeagueReport &r, const std::string &own, int64_t at);

}
