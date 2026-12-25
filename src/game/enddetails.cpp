// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 THIONG
// Part of Imperivm Liga Steam. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#include "game/enddetails.h"

#include <windows.h>
#include <cstdint>
#include <cstring>

#include "addr/state.h"
#include "core/leaguemaps.h"
#include "core/winpath.h"
#include "game/civs.h"
#include "game/gamelayout.h"
#include "game/gametypes.h"
#include "game/profiles.h"
#include "i18n/tr.h"
#include "mods/lang.h"

namespace {

// TVXGameSettings' script name (gamemodes.cpp) and CVXGame's map name (objectives.cpp).
constexpr size_t kSettingsMode = 0xd34, kGameMapName = 0x198;

template <size_t N> bool ReadName(uintptr_t slot, size_t offset, char (&out)[N])
{
	__try {
		const char *base = *reinterpret_cast<const char *const *>(slot);
		if (!base) return false;
		const char *s = base + offset;
		const unsigned n = layout::StringSize(s);
		if (!n || n >= N || n > Field<unsigned>(s, layout::kStringCapacity)) return false;
		const char *text = layout::StringChars(s);
		if (!text) return false;
		for (unsigned i = 0; i < n; ++i) {
			if (static_cast<unsigned char>(text[i]) < 32) return false;
			out[i] = text[i];
		}
		out[n] = 0;
		return true;
	}
	__except (EXCEPTION_EXECUTE_HANDLER) {
		return false;
	}
}

std::string ModeName(std::string key)
{
	// Rooms can keep the script's ordering number, e.g. "2 [cm] competitive conquest".
	const size_t number = key.find_first_not_of("0123456789");
	if (number == std::string::npos) return {};
	if (key[number] == ' ') key.erase(0, key.find_first_not_of(' ', number));
	if (key.size() >= 3 && _stricmp(key.c_str() + key.size() - 3, ".vs") == 0) key.resize(key.size() - 3);
	if (key.empty() || key.find_first_of("\\/") != std::string::npos) return {};
	if (_stricmp(key.c_str(), "Alternative") == 0 || _stricmp(key.c_str(), "Elimination") == 0) return Tr("Elimination");
	return GameTypeShown(LangGameTextKeyOfWords(key));
}

std::string LocalText(const std::string &text)
{
	if (text.empty() || !winpath::Widen(text, CP_UTF8).empty()) return text;
	return winpath::Utf8(winpath::Widen(text, 1252));
}

int PlayerRace(int index)
{
	if (index < 0 || index >= layout::kFirstIndependent) return -1;
	__try {
		const char *game = *reinterpret_cast<const char *const *>(addr::kGame);
		if (!game) return -1;
		const char *player = layout::PlayerAt(game, index);
		if (Field<int>(player, layout::kPlayerId) != index || layout::IsNobody(player, index)) return -1;
		if (Field<int>(player, layout::kPlayerControl) == 4) return -1;
		// A mod may replace its player's race with a base race. Conversely a random choice in settings needs the live player.
		const int choice = CivsPlayerCiv(index + 1);
		if ((choice >= 0 && choice < 8) || choice >= 10) return choice;
		return Field<uint32_t>(game, layout::kGameClock) ? Field<int>(player, layout::kPlayerRace) : -1;
	}
	__except (EXCEPTION_EXECUTE_HANDLER) {
		return -1;
	}
}

}

std::string EndGameModeKey()
{
	char script[256];
	return ReadName(addr::kGameSettings, kSettingsMode, script) ? script : EndRoomSelection().mode;
}

std::string EndGameTitle()
{
	if (!*reinterpret_cast<const char *const *>(addr::kGame)) return {};
	const EndRoomDetails &room = EndRoomSelection();
	char map[MAX_PATH];
	const std::string mode = LocalText(ModeName(EndGameModeKey()));
	std::string id = room.mapId;
	if (id.empty() && ReadName(addr::kGame, kGameMapName, map)) id = LeagueMapIdOfTemplate(map);
	const char *name = LeagueMapName(id);
	const std::string terrain = name ? Tr(name) : LocalText(room.mapLabel);
	if (mode.empty()) return terrain;
	return terrain.empty() ? mode : mode + " - " + terrain;
}

std::string EndPlayerCivilization(int index)
{
	return LocalText(ProfileCivName(PlayerRace(index)));
}
