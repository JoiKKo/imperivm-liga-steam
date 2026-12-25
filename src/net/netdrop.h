// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 THIONG
// Part of Imperivm Liga Steam. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#pragma once
#include <cstdint>

void InstallNetDrop(bool knownExe);

void NetDropReset();
// An online game's network starts (its transport is built, before its first tick): whether the league's drop rules hold for it is read
// once now, from its Steam room's "drop", which the host set when it made the room and every player got when joining. Every computer
// decides each drop by that, never by what reaches it later.
void NetDropNetworkStarted();
// The hooks that decide whether the AI plays for whoever drops are in: they change the simulation, so rooms compare it.
bool NetDropHooksReady();

// Game thread only, after coordinated turns confirm the last remote departure.
void NetDropLastPlayerVictory(void *expectedGame, unsigned local);
// All surviving peers pass the same active seat, even a defeated observer.
bool NetDropCanWinTeam(void *expectedGame, unsigned winner);
bool NetDropTeamVictory(void *expectedGame, unsigned winner);

// The split tick is kept through cancelled transfers and released after loading.
bool NetDropReservation(int player, uint32_t &clock);
void NetDropReturned(int player);

// Under the drop rules, `player` (0-7) left the game for good by the game's own state at this tick: still in it for the game, they quit, or
// they dropped 5 minutes of the game's clock ago and did not come back.
bool NetDropGoneDue(int player);
// A "#IRG:k" message command (LeagueGoneMessage), sent once NetDropGoneDue(k) and run on every computer and in the broadcast at the same
// tick: an enemy of its sender whom the AI plays for is defeated there by the game itself, which then declares the victory of the side
// that stayed. It checks only the game's state, which every copy holds alike, a reloaded one too. True when the text was such a command,
// whatever came of it (it is never shown as a message).
bool NetDropGoneCommand(void *cmd, const char *text, unsigned size);
