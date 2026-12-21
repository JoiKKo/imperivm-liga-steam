// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 THIONG
// Part of Imperivm Resurrected. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#pragma once

#include "game/waroverview.h"
#include "net/warmedia.h"
#include "ui/gamemenuui_view.h"

namespace gamemenuui {

// A single game tick owns the map, its forum owners and the last statistics sample.
struct WarCapture {
	WarCaptureContext context;
	WarOverview map;
	View end;
};

constexpr int kWarStatsW = 868;
int WarStatsHeight(const View &v);
void PaintWarStats(ui::Painter &p, const WarCapture &capture);

// No game pointers, screen pixels, chat or open menus are needed by the render thread.
void CaptureWarFinal(const WarCapture &capture);
}
