// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 THIONG
// Part of Imperivm Liga Steam. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#include "check.h"

#include <initializer_list>

#include "core/playeralert.h"

namespace {

void MatchAlertsShareTheChime()
{
	for (PlayerAlert kind : {PlayerAlert::MatchFound, PlayerAlert::CupMatchReady, PlayerAlert::Countdown}) {
		const PlayerAlertPlan back = PlayerAlertPlanFor(kind, false, PlayerAlertOptions());
		CHECK(back.chime && back.flash && back.front);
		const PlayerAlertPlan fore = PlayerAlertPlanFor(kind, true, PlayerAlertOptions());
		CHECK(fore.chime && !fore.flash && !fore.front);
	}
}

void GameStartsOnlyInTheBackground()
{
	const PlayerAlertPlan fore = PlayerAlertPlanFor(PlayerAlert::GameStarts, true, PlayerAlertOptions());
	CHECK(!fore.chime && !fore.flash && !fore.front);
	const PlayerAlertPlan back = PlayerAlertPlanFor(PlayerAlert::GameStarts, false, PlayerAlertOptions());
	CHECK(back.chime && back.flash && back.front);
}

void OptionsAreRespected()
{
	PlayerAlertOptions o;
	o.matchSound = false;
	CHECK(!PlayerAlertPlanFor(PlayerAlert::MatchFound, false, o).chime);
	CHECK(!PlayerAlertPlanFor(PlayerAlert::CupMatchReady, false, o).chime);
	CHECK(PlayerAlertPlanFor(PlayerAlert::Countdown, false, o).chime);
	CHECK(PlayerAlertPlanFor(PlayerAlert::GameStarts, false, o).chime);
	o = PlayerAlertOptions();
	o.sound = false;
	for (PlayerAlert kind : {PlayerAlert::MatchFound, PlayerAlert::CupMatchReady, PlayerAlert::Countdown, PlayerAlert::GameStarts}) {
		const PlayerAlertPlan muted = PlayerAlertPlanFor(kind, false, o);
		CHECK(!muted.chime && muted.flash && muted.front);
		CHECK(!PlayerAlertPlanFor(kind, true, o).chime);
	}
	o = PlayerAlertOptions();
	o.front = false;
	const PlayerAlertPlan p = PlayerAlertPlanFor(PlayerAlert::MatchFound, false, o);
	CHECK(p.chime && p.flash && !p.front);
}

void GateQuietsARestartedCountdown()
{
	PlayerAlertGate g;
	CHECK(g.Allow(7, 1000, 20000));
	CHECK(!g.Allow(7, 6000, 20000));
	CHECK(!g.Allow(7, 20999, 20000));
	CHECK(g.Allow(7, 21000, 20000));
	// Another room calls at once.
	CHECK(g.Allow(8, 21500, 20000));
	CHECK(!g.Allow(8, 22000, 20000));
	// Across the tick count's wrap.
	PlayerAlertGate w;
	CHECK(w.Allow(1, 0xFFFFF000u, 20000));
	CHECK(!w.Allow(1, 0x00000100u, 20000));
	CHECK(w.Allow(1, 0x00010000u, 20000));
}

}

int main()
{
	MatchAlertsShareTheChime();
	GameStartsOnlyInTheBackground();
	OptionsAreRespected();
	GateQuietsARestartedCountdown();
	return test::Summary("playeralert");
}
