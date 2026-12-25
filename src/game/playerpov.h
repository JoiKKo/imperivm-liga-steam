// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 THIONG
// Part of Imperivm Liga Steam. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#pragma once
#include <cstdint>
#include <vector>

enum class PovSpace : uint8_t { Hidden, Map, Hud, Bar };
enum class PovClick : uint8_t { None, Left, Right };

// Viewer-only. The wire continues to carry the handles, never pointers or local screen positions.
enum class PovSelectionKind : uint8_t { None, Unit, Hero, Building, Fort, Forum, Barracks, Village };
struct PovSelection {
	PovSelectionKind kind = PovSelectionKind::None;
	int x = -1, y = -1;
	int health = 0, maximum = 0;
	bool held = false;
};

// Map uses the game's projected map coordinates. Hud and Bar are fractions of the picture or command bar, scaled to 65535.
struct PovPoint {
	PovSpace space = PovSpace::Hidden;
	int32_t x = 0, y = 0;
	uint16_t command = 0; // One-based command registry index for a button on the command bar.
};

constexpr unsigned kPovMaxSelection = 512;
constexpr unsigned kPovClickMs = 600;

struct PlayerPovFrame {
	uint32_t clock = 0;
	PovPoint cursor, dragStart;
	PovClick click = PovClick::None;
	bool strategicMap = false;
	bool hasSelection = false;
	std::vector<uint16_t> selection;
};

struct PlayerPovClick {
	uint32_t clock = 0;
	PovPoint point;
	PovClick button = PovClick::None;
};

struct PlayerPovView {
	int player = -1;
	uint32_t clock = 0;
	PovPoint cursor, dragStart;
	// The native dialog and the animated overview both show the whole map.
	bool strategicMap = false, wholeMap = false;
	std::vector<PlayerPovClick> clicks;
	std::vector<uint16_t> selection;

	bool CanProject(PovSpace space, bool classic) const
	{
		return space == PovSpace::Map || (space != PovSpace::Hidden && strategicMap == classic);
	}
};
