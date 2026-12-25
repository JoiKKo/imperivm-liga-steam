// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 THIONG
// Part of Imperivm Liga Steam. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#include "game/unitpreload.h"

#include <windows.h>

#include <cctype>
#include <set>
#include <string>
#include <vector>

#include "addr/script.h"
#include "addr/state.h"
#include "addr/world.h"
#include "core/log.h"
#include "hooks/gamestate.h"
#include "game/civs.h"
#include "game/cmdcheck.h"
#include "game/gamehook.h"
#include "game/gamelayout.h"
#include "game/loadcurtain.h"

// CVXScriptClass: its id at +4 and its entity file at +0x74 ("Units/RVillager/RVillager.ent.xml"). GetEntity resolves it once
// (+0x224) through LoadEntity, whose cache by file name keeps it for the session: the same call the game makes when a unit first
// shows up, made here before play. The catapults, the shots and the effects (Visuals/) go with them. Only graphics: what the
// simulation reads of an entity is the same whenever it is loaded.

namespace {

const int kClassId = 4, kClassEntity = 0x74, kClassResolved = 0x224;
const size_t kMaxClasses = 4096;

typedef void *(__fastcall *GetEntity_t)(void *cls);
typedef const char *(__cdecl *GetRaceLetter_t)(int race, int lower);

struct Preload {
	void *game = nullptr;
	std::set<std::string> letters;
	size_t next = 0;
	int loaded = 0, freeBefore = 0;
	double workMs = 0;
	bool multiplayer = false, done = false;
};
Preload g_preload;

void ResetPreload()
{
	g_preload = {};
}

typedef char *(__cdecl *LoadEntityFile_t)(const char *file, void **entity);
LoadEntityFile_t g_origLoad = nullptr;

// What still loads in the middle of a match, and so stops it.
char *__cdecl HookLoadEntityFile(const char *file, void **entity)
{
	LARGE_INTEGER from, to, freq;
	QueryPerformanceCounter(&from);
	char *error = g_origLoad(file, entity);
	QueryPerformanceCounter(&to);
	QueryPerformanceFrequency(&freq);
	if (g_preload.done && *reinterpret_cast<void **>(addr::kGame) == g_preload.game) {
		LogD("game", "graphics: %s loaded in the middle of the match, in %.1f ms", file, (to.QuadPart - from.QuadPart) * 1000.0 / freq.QuadPart);
	}
	return error;
}

void Collect(char *node, char *head, std::vector<char *> &out, int depth)
{
	if (!node || node == head || depth > 64 || out.size() >= kMaxClasses) return;
	Collect(*reinterpret_cast<char **>(node), head, out, depth + 1);
	char *cls = *reinterpret_cast<char **>(node + 0x28);
	if (cls) out.push_back(cls);
	Collect(*reinterpret_cast<char **>(node + 8), head, out, depth + 1);
}

// What is left of the game's 32 bits of addresses.
int FreeMb()
{
	MEMORYSTATUSEX m = {sizeof(m)};
	return GlobalMemoryStatusEx(&m) ? static_cast<int>(m.ullAvailVirtual >> 20) : 0;
}

std::string Lower(std::string s)
{
	for (char &c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
	return s;
}

}

void UnitArtPreload()
{
	// The outer update depth is still zero while GetEntity runs.
	static bool inside = false;
	if (inside) return;
	inside = true;
	struct Leave {
		~Leave() { inside = false; }
	} leave;
	void *game = *reinterpret_cast<void **>(addr::kGame);
	if (!game) return;
	auto &p = g_preload;
	if (p.game != game) {
		ResetPreload();
		p.game = game;
		p.multiplayer = GameIsMultiplayer();
		if (p.multiplayer) return;
	}
	if (p.done) return;
	char *registry = *reinterpret_cast<char **>(addr::kRegistry);
	if (!registry || !*reinterpret_cast<int *>(registry + 0xc)) return;
	char *head = *reinterpret_cast<char **>(registry + 4);
	if (!head) return;

	if (p.letters.empty()) {
		const auto letterOf = reinterpret_cast<GetRaceLetter_t>(addr::kGetRaceLetter);
		for (int player = 1; player <= layout::kSettingsEntryCount; player++) {
			const int race = CivsPlayerCiv(player);
			if (race < 0) continue;
			const char *letter = letterOf(race, 1);
			if (letter && *letter) p.letters.insert(Lower(letter));
		}
		if (p.letters.empty()) {
			p.done = true;
			return;
		}
		p.freeBefore = FreeMb();
	}

	LARGE_INTEGER from, to, freq;
	QueryPerformanceFrequency(&freq);
	QueryPerformanceCounter(&from);
	const auto elapsed = [&] {
		QueryPerformanceCounter(&to);
		return (to.QuadPart - from.QuadPart) * 1000.0 / freq.QuadPart;
	};
	// Only the index survives an update. Never dereference a class saved from an earlier view or registry.
	std::vector<char *> classes;
	Collect(*reinterpret_cast<char **>(head + 4), head, classes, 0);
	const auto getEntity = reinterpret_cast<GetEntity_t>(addr::kScriptClassGetEntity);
	p.done = unitart::Step(p.next, classes.size(), p.multiplayer, [&](size_t i) {
		char *cls = classes[i];
		if (*reinterpret_cast<int *>(cls + kClassResolved)) return false;
		const std::string entity = Lower(GameStringAt(cls + kClassEntity));
		const std::string id = Lower(GameStringAt(cls + kClassId));
		const bool unit = entity.compare(0, 6, "units/") == 0;
		bool ours = entity.compare(0, 8, "visuals/") == 0 || id == "catapult" || id == "tombstone" || id == "herograve";
		for (const std::string &l : p.letters) ours = ours || (unit ? id.compare(0, l.size(), l) == 0 : id == l + "catapult");
		if (!ours) return false;
		getEntity(cls);
		++p.loaded;
		return true;
	}, elapsed);
	p.workMs += elapsed();
	if (!p.done) return;
	std::string list;
	for (const std::string &l : p.letters) list += l;
	LogI("game", "unit graphics preloaded: %d classes of the civilizations '%s' in %.0f ms of work, %d MB (%d MB free)", p.loaded, list.c_str(),
		p.workMs, p.freeBefore - FreeMb(), FreeMb());
}

void InstallUnitPreload(bool knownExe)
{
	LoadCurtainOnMatchEnd(&ResetPreload);
	if (knownExe && !HookFunction(addr::kLoadEntityFile, &HookLoadEntityFile, &g_origLoad)) LogE("game", "graphics: their loading could not be hooked");
}
