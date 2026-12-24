// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Imperivm Liga Steam contributors
// Part of Imperivm Liga Steam. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#pragma once

#include <memory>
#include <string>

#include "game/battlelist.h"

namespace ui {
struct Painter;
}

// Game thread: the original name from GameStatsRecordOf. Missing or ambiguous portraits return null.
std::shared_ptr<const BattleImage> EndPortrait(const std::string &unit);
std::shared_ptr<const BattleImage> EndHeroPortrait(const std::string &id);
// Render thread: only the pixels retained by the end screen.
void PaintEndPortrait(ui::Painter &p, const BattleImage &image, int x, int y, int size);
