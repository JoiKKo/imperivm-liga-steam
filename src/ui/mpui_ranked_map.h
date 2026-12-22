// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 THIONG
// Part of Imperivm Resurrected. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#pragma once
#include <string>

#include "core/leaguemaps.h"
#include "core/leagueroomoptions.h"
#include "game/gameroom.h"

namespace mpui_impl {

inline constexpr int kRankedMapType = 0x1000, kRankedMapSize = 0x01000008;

inline LeagueRoomOptions RankedRoomOptionsFor(const LeagueMatchTicket &ticket, bool steam)
{
	LeagueRoomOptions options = LeagueRoomOptionsFor(LeagueRoomRequestOf(ticket.settings, steam));
	options.noNeutralStrongholds = steam && ticket.queue == "2v2";
	return options;
}

inline unsigned LeagueRemovedSites(const LeagueRoomOptions &options)
{
	return options.noNeutralStrongholds ? kSiteStrongholds : 0u;
}

// Check the host's actual selection again at countdown, after any changes caused by switching map templates.
inline bool RankedTeamMapHeld(const GameRoomSnapshot &g, const LeagueMapFacts &map)
{
	if (!g.randomMap || (g.siteFlags & kSiteMask) != kSiteStrongholds) return false;
	auto selected = [&](int id, const std::string &wanted) {
		for (const GameRoomOption &o : g.options) {
			if (o.id != id || o.checkbox || o.sel < 0) continue;
			bool byText = false;
			return o.sel == LeagueMapItemFor(o.keys, o.items, o.itemDisabled, wanted, byText);
		}
		return false;
	};
	return selected(kRankedMapType, map.name) && selected(kRankedMapSize, map.size);
}

}
