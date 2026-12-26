// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Imperivm Liga Steam contributors
// Part of Imperivm Liga Steam. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#pragma once
#include <cstdint>

namespace ui {
struct Painter;
int ClanCrestId(uint64_t leader, int crest);
void PaintClanCrest(Painter &p, int x, int y, int size, int crest);
}
