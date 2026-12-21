// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 THIONG
// Part of Imperivm Resurrected. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#pragma once

void InstallQuickIcons(bool knownExe);
void QuickIconsGameThreadTick();
// The game's own slots 1..5 followed by the optional 6..9 and 0, on the game thread.
void *QuickIconAt(int slot);
int QuickIconGroupAt(const short *pos);
void QuickIconsOpenOverview();
