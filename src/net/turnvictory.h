// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Imperivm Resurrected contributors
// Part of Imperivm Liga Steam. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#pragma once
#include "game/diplomacyrules.h"
#include "game/gamelayout.h"

namespace turns {
inline bool IsPlayingHuman(const char *game, const char *settings, unsigned seat)
{
	if (!game || !settings || seat >= layout::kSettingsEntryCount) return false;
	const auto player = layout::PlayerAt(game, seat);
	return Field<unsigned>(player, layout::kPlayerId) == seat && Field<int>(player, layout::kPlayerState) == layout::kStatePlaying &&
		Field<unsigned>(player, layout::kPlayerControl) < layout::kControlNeutral && !Field<void *>(player, layout::kPlayerAi) &&
		Field<int>(layout::SettingsEntry(settings, seat), layout::kEntryType) == 0;
}

inline bool SameStartingTeam(const char *game, const char *settings, unsigned a, unsigned b)
{
	const auto team = Field<unsigned char>(settings, layout::kSettingsTeams + a);
	if (team && team <= layout::kSettingsEntryCount && team == Field<unsigned char>(settings, layout::kSettingsTeams + b)) return true;
	return (Field<unsigned char>(layout::PlayerAt(game, a), layout::kPlayerDiplomacy + b * 4) & diplomacy::kCeasefire) &&
		(Field<unsigned char>(layout::PlayerAt(game, b), layout::kPlayerDiplomacy + a * 4) & diplomacy::kCeasefire);
}

// Check the initial game, before a departure can change control of an army.
// The Steam roster alone omits AI opponents and allies.
inline bool OnlyHumanContenders(const char *game, const char *settings, unsigned humans)
{
	if (!game || !settings || !humans || humans >= (1u << layout::kSettingsEntryCount)) return false;
	for (unsigned i = 0; i < layout::kFirstIndependent; ++i) {
		if (humans & (1u << i)) {
			if (!IsPlayingHuman(game, settings, i)) return false;
			continue;
		}
		const auto other = layout::PlayerAt(game, i);
		const int control = Field<int>(other, layout::kPlayerControl);
		if (control == layout::kControlNeutral || control == 4) continue;
		if (Field<int>(other, layout::kPlayerActive) || Field<int>(other, layout::kPlayerState)) return false;
	}
	return true;
}

inline bool IsPlayingDuel(const char *game, const char *settings, unsigned local, unsigned rival)
{
	if (local == rival || local >= layout::kSettingsEntryCount || rival >= layout::kSettingsEntryCount) return false;
	return OnlyHumanContenders(game, settings, (1u << local) | (1u << rival)) &&
		layout::LocalPlayer(game) == layout::PlayerAt(game, local) && !SameStartingTeam(game, settings, local, rival);
}

inline bool BalancedTeams(unsigned humans, unsigned side)
{
	if (humans >= (1u << layout::kSettingsEntryCount) || (side & ~humans)) return false;
	unsigned other = humans ^ side;
	if (!(side & (side - 1))) return false;
	while (side && other) {
		side &= side - 1;
		other &= other - 1;
	}
	return !side && !other;
}

// All peers use the side of the lowest seat. Check every pair so partial
// alliances or more than two teams cannot be mistaken for a team match.
inline unsigned PlayingTeam(const char *game, const char *settings, unsigned humans)
{
	if (!OnlyHumanContenders(game, settings, humans)) return 0;
	unsigned first = 0;
	while (!(humans & (1u << first))) ++first;
	unsigned side = 1u << first;
	for (unsigned i = first + 1; i < layout::kSettingsEntryCount; ++i) {
		if (!(humans & (1u << i))) continue;
		const bool allied = SameStartingTeam(game, settings, first, i);
		if (allied) side |= 1u << i;
		for (unsigned j = first + 1; j < i; ++j) {
			if (!(humans & (1u << j))) continue;
			const bool together = allied == ((side & (1u << j)) != 0);
			if (SameStartingTeam(game, settings, j, i) != together) return 0;
		}
	}
	return BalancedTeams(humans, side) ? side : 0;
}

inline unsigned StandingPlayers(const char *game, unsigned humans)
{
	if (!game) return 0;
	unsigned standing = 0;
	for (int seat = 0; seat < layout::kSettingsEntryCount; ++seat) {
		const int state = Field<int>(layout::PlayerAt(game, seat), layout::kPlayerState);
		if (state == 3) return 0;
		if (state == layout::kStatePlaying) standing |= 1u << seat;
	}
	return standing & humans;
}

inline unsigned WinningTeamSeat(unsigned humans, unsigned side, unsigned standing, unsigned connected, unsigned pending)
{
	constexpr unsigned none = layout::kSettingsEntryCount;
	if (!BalancedTeams(humans, side)) return none;
	const unsigned contenders = humans & standing & (connected | pending);
	if ((contenders & side) && (contenders & ~side)) return none;
	for (unsigned i = 0; i < none; ++i) {
		if (contenders & connected & (1u << i)) return i;
	}
	return none;
}

inline bool CanWinTeam(const char *game, const char *settings, unsigned winner)
{
	return IsPlayingHuman(game, settings, winner) && StandingPlayers(game, 1u << winner);
}

// A defeated player can stay to watch, and an end screen can outlive
// every other connection. Neither should change the existing result.
inline bool CanWinByDeparture(const char *game, const char *settings, unsigned local)
{
	return CanWinTeam(game, settings, local) && layout::LocalPlayer(game) == layout::PlayerAt(game, local);
}
}
