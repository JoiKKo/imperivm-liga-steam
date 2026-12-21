// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 THIONG
// Part of Imperivm Resurrected. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#pragma once

#include "mods/updater.h"

enum class UpdateSurface { MainMenu, Options, MatchOptions };

struct UpdatePrompt {
	bool open = false;
	bool prompted = false, promptedReady = false;
	unsigned shownCheck = 0;

	void Refresh(const UpdaterInfo &info, UpdateSurface surface)
	{
		if (info.check == UpdaterInfo::kChecking || (info.state == UpdaterInfo::kNone && info.check == UpdaterInfo::kNotChecked)) {
			open = false;
			return;
		}
		// A fast response may arrive between two frames. Each click still gets its own result.
		const bool requested = shownCheck != info.manualCheck;
		shownCheck = info.manualCheck;
		const bool menu = surface == UpdateSurface::MainMenu;
		if (requested || (menu && info.state == UpdaterInfo::kAvailable && !prompted) ||
			((menu || (shownCheck && surface == UpdateSurface::Options)) && info.state == UpdaterInfo::kReady && !promptedReady)) open = true;
		if (!open || surface == UpdateSurface::MatchOptions) return;
		if (info.state == UpdaterInfo::kAvailable) prompted = true;
		if (info.state == UpdaterInfo::kReady) promptedReady = true;
	}
};
