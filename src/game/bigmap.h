// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 THIONG
// Part of Imperivm Resurrected. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#pragma once

// The game's own big map (CVXZoomMap) with the 1.2.6 distinction between exploration and current sight.

void InstallBigMap(bool knownExe);
// Game thread: the game shows it now.
bool BigMapShown();
void ShowClassicBigMap();
void HideClassicBigMap();
// Game thread: a native menu or modal dialog of the game is open (the pause notice aside).
bool GameDialogOpen();
