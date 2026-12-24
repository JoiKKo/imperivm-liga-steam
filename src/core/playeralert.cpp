// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 THIONG
// Part of Imperivm Liga Steam. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#include "core/playeralert.h"

PlayerAlertPlan PlayerAlertPlanFor(PlayerAlert kind, bool foreground, const PlayerAlertOptions &o)
{
	PlayerAlertPlan p;
	if (kind == PlayerAlert::GameStarts && foreground) return p;
	const bool league = kind == PlayerAlert::MatchFound || kind == PlayerAlert::CupMatchReady;
	p.chime = o.sound && (!league || o.matchSound);
	p.flash = !foreground;
	p.front = !foreground && o.front;
	return p;
}

bool PlayerAlertGate::Allow(uint64_t room, uint32_t now, uint32_t quietMs)
{
	if (any_ && room == room_ && now - at_ < quietMs) return false;
	any_ = true;
	room_ = room;
	at_ = now;
	return true;
}
