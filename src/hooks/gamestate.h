// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 THIONG
// Part of Imperivm Liga Steam. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#pragma once
#include <optional>
#include <string>

bool GameIsMultiplayer();

// Stored in the replay sidecar. Before this field, Liga Steam introduced
// the hero-first approach with the short order queue.
enum class CaveRules { ArmyFirst = 1, HeroFirst = 2, Direct = 3 };
constexpr CaveRules RecordedCaveRules(int saved, bool shortQueue)
{
	if (saved >= static_cast<int>(CaveRules::ArmyFirst) && saved <= static_cast<int>(CaveRules::Direct))
		return static_cast<CaveRules>(saved);
	return shortQueue ? CaveRules::HeroFirst : CaveRules::ArmyFirst;
}

CaveRules GameCaveRules();

// The rules of the match a replay is of, which its simulation must repeat. Without freeAttach the setting of the match itself decides.
struct ReplayRules {
	std::optional<bool> freeAttach;
	// hooks/movestart.h's MoveStartKeepsRepeated.
	bool keepsRepeated = false;
	// hooks/orderqueue.h's OrderQueueShort.
	bool shortQueue = false;
	CaveRules caves = CaveRules::ArmyFirst;
	bool online = false;
	bool leagueDropAi = false;
	bool sidecar = false;
};

// Taken once from the room when its network starts, or from the replay being loaded.
void GameSetLeagueDropAi(bool enabled);
bool GameLeagueDropAi();
// Those of the replay being played; none of its own when there is no replay.
ReplayRules GameReplayRules();
// Those of the replay the mod is about to ask for at this path, instead of what is written next to it.
void GameStageReplayRules(const std::string &vfsPath, const ReplayRules &rules);
void *GameLoadReplayWithRules(const char *vfsPath, void *(__cdecl *load)(const char *));
