// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Imperivm Liga Steam contributors
// Part of Imperivm Liga Steam. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#pragma once
#include "net/steamnet.h"
#include <string>

namespace roomspectators {
// The saved values predate the 300 s option, so Live is still index 4.
inline int InitialChoice(int saved)
{
	return saved >= 1 && saved <= 5 ? saved : 1;
}

inline int Delay(int choice)
{
	static constexpr int delays[] = {0, 30, 60, 120, 0, 300};
	return choice == 0 ? 0 : delays[InitialChoice(choice)];
}

// An unlisted room can request a public broadcast when its match begins.
// Friends-only rooms keep their audience across host transfers.
inline int Visibility(const std::string &access, int requested, bool playing)
{
	if (access == "0") return requested;
	if (access == "1") return requested == 0 ? 1 : requested;
	if (access == "2" && playing) return requested;
	return -1;
}

inline bool Listed(const OnlineLobby &room)
{
	if (room.visibility == 2) return false;
	// A broadcast can outlive its match. A reserved player lobby should
	// never appear among the open rooms, even before its first update.
	if (room.specOnly || !room.leagueTag.empty()) return room.playing && room.specLobby;
	return true;
}
}
