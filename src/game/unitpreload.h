// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 THIONG
// Part of Imperivm Liga Steam. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#pragma once
#include <cstddef>

namespace unitart {
// A single engine load cannot be interrupted. Yield between classes, even on a coarse clock.
template<class Load, class Elapsed>
bool Step(size_t &next, size_t count, bool multiplayer, Load load, Elapsed elapsedMs)
{
	unsigned loaded = 0;
	while (next < count) {
		if (load(next++)) ++loaded;
		if (multiplayer && (loaded >= 4 || elapsedMs() >= 4.0)) break;
	}
	return next >= count;
}
}

// Game thread. Multiplayer leaves the first update to the native transport and spreads optional graphics over later updates.
void UnitArtPreload();
void InstallUnitPreload(bool knownExe);
