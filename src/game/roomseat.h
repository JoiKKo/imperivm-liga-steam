// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 THIONG
// Part of Imperivm Resurrected. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#pragma once
#include "core/leagueseats.h"

// On the game thread. A player's index in the match can differ from their place in the setup screen.
int SeatNumberAt(int player);
MatchSeatNumbers GameMatchSeatNumbers();
