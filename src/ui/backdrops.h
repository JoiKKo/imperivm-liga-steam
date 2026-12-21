// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 THIONG
// Part of Imperivm Resurrected. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#pragma once
#include <cstdint>

namespace ui {

enum class BackdropId {
	Default,
	Options,
	Waiting,
	Battles,
	Conquest,
	Skirmish,
	Saves,
	Profile,
	Mods,
	Editor,
	Tutorial,
	Credits,
	Controls,
	Setup,
	Rooms,
	Create,
	Public,
	Password,
	Friends,
	Lan,
	Duel,
	Teams,
	Count
};

// A missing scene falls back to the engraved map. Native menu previews leave the game's title image intact instead.
bool PaintMenuBackdrop(uint32_t *buf, int w, int h, BackdropId id);

}
