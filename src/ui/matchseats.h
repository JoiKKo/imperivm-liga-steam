// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 THIONG
// Part of Imperivm Liga Steam. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#pragma once
#include "core/leagueseats.h"

#include <string>

// Take a fresh snapshot on the game thread, before passing the view to the renderer.
MatchSeatIds ReadMatchSeats();

void MarkDepartedPlayer(int seat, std::string &displayName);
