// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 THIONG
// Part of Imperivm Liga Steam. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#include "hooks/gamestate.h"

#include <atomic>
#include <cctype>
#include <cstdint>
#include <utility>

#include "addr/net.h"
#include "addr/state.h"
#include "addr/world.h"
#include "core/json.h"
#include "core/log.h"
#include "core/winpath.h"

namespace {
// All three replay operations run on the game thread. The previous replay can still be alive while the new file is loading.
std::string g_stagedPath;
ReplayRules g_stagedRules;
std::atomic<bool> g_leagueDropAi{false};
std::optional<ReplayRules> g_replayRules, g_previousRules;
void *g_previousSettings = nullptr;

std::string ReplayPathKey(std::string path)
{
	for (char &c : path) c = c == '\\' ? '/' : static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
	return path;
}

ReplayRules ReadReplayRules(const char *path)
{
	ReplayRules rules;
	const std::string key = ReplayPathKey(path ? path : "");
	const std::string staged = std::exchange(g_stagedPath, {});
	if (!key.empty() && key == staged) return g_stagedRules;
	if (key.empty() || key.find("/spectator/") != std::string::npos) return rules;
	Json side;
	if (!ReadJsonFile(winpath::GameDir() + "\\" + path + ".mods.json", side)) return rules;
	rules.sidecar = true;
	rules.keepsRepeated = side.GetBool("keepsRepeatedOrders");
	rules.shortQueue = side.GetBool("shortOrderQueue");
	rules.caves = RecordedCaveRules(side.GetInt("caveRules"), rules.shortQueue);
	rules.online = side.GetBool("online");
	rules.leagueDropAi = rules.online && side.GetBool("leagueDropAi");
	const Json *attach = side.Get("freeUnitAttachment");
	if (rules.online && attach && attach->type == Json::Bool) rules.freeAttach = attach->b;
	return rules;
}
}

bool GameIsMultiplayer()
{
	void *game = *reinterpret_cast<void **>(addr::kGame);
	return game && *reinterpret_cast<uintptr_t *>(game) == addr::kMultiplayerVtable;
}

ReplayRules GameReplayRules()
{
	if (!g_replayRules && !g_previousRules) return {};
	if (!reinterpret_cast<int(__cdecl *)()>(addr::kIsDemoPlayback)()) return {};
	const bool previous = g_previousSettings && g_previousSettings == *reinterpret_cast<void **>(addr::kGameSettings);
	return (previous ? g_previousRules : g_replayRules).value_or(ReplayRules());
}

void GameSetLeagueDropAi(bool enabled)
{
	g_leagueDropAi = enabled;
}

bool GameLeagueDropAi()
{
	if (reinterpret_cast<int(__cdecl *)()>(addr::kIsDemoPlayback)()) return GameReplayRules().leagueDropAi;
	return g_leagueDropAi && *reinterpret_cast<void **>(addr::kTransport) != nullptr;
}

CaveRules GameCaveRules()
{
	if (reinterpret_cast<int(__cdecl *)()>(addr::kIsDemoPlayback)()) return GameReplayRules().caves;
	return CaveRules::Direct;
}

void GameStageReplayRules(const std::string &vfsPath, const ReplayRules &rules)
{
	g_stagedPath = ReplayPathKey(vfsPath);
	g_stagedRules = rules;
}

void *GameLoadReplayWithRules(const char *vfsPath, void *(__cdecl *load)(const char *))
{
	g_previousRules = GameReplayRules();
	g_previousSettings = *reinterpret_cast<void **>(addr::kGameSettings);
	g_replayRules = ReadReplayRules(vfsPath);
	const ReplayRules rules = *g_replayRules;
	void *error = load(vfsPath);
	LogI("saves", "replay open: %s, sidecar %d, online %d, short queue %d, repeated orders %d, caves %d, drop AI %d, attachment %d",
		error ? "failed" : "loaded", rules.sidecar, rules.online, rules.shortQueue, rules.keepsRepeated, static_cast<int>(rules.caves),
		rules.leagueDropAi, rules.freeAttach ? static_cast<int>(*rules.freeAttach) : -1);
	if (error) g_replayRules = g_previousSettings == *reinterpret_cast<void **>(addr::kGameSettings) ? g_previousRules : std::nullopt;
	g_previousSettings = nullptr;
	g_previousRules.reset();
	return error;
}
