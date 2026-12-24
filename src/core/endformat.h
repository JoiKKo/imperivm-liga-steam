// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Imperivm Liga Steam contributors
// Part of Imperivm Liga Steam. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#pragma once

// Values are persisted in the player's INI, never in the match or the network protocol.
enum class EndFormat { Table = 0, Board = 1, Original = 2 };

constexpr EndFormat EndFormatFromIndex(int index)
{
	return index == 1 ? EndFormat::Board : index == 2 ? EndFormat::Original : EndFormat::Table;
}
