// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 THIONG
// Part of Imperivm Resurrected. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#pragma once
void InstallHandleGuard(bool knownExe);

// Low four bits identify the owner. The native lookup does not check the upper bits against the current army size.
inline char *FindArmySquad(char *game, unsigned short id)
{
	if (!game) return nullptr;
	char *army = *reinterpret_cast<char **>(game + 0x12cc + (id & 15) * 800 + 0x8c);
	if (!army) return nullptr;
	char **begin = *reinterpret_cast<char ***>(army + 0xc), **end = *reinterpret_cast<char ***>(army + 0x10);
	const unsigned index = id >> 4;
	if (!begin || !end || end < begin || index >= static_cast<unsigned>(end - begin)) return nullptr;
	return begin[index];
}
