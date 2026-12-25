// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 THIONG
// Part of Imperivm Liga Steam. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#pragma once

#include <string>

// Game thread. Empty when the game cannot confirm the information.
std::string EndGameTitle();
std::string EndGameModeKey();
std::string EndPlayerCivilization(int index);

struct EndRoomDetails {
	std::string mode, mapId, mapLabel;
};

const EndRoomDetails &EndRoomSelection();
