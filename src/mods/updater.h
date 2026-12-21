// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 THIONG
// Part of Imperivm Resurrected. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#pragma once
#include <string>

// The standard release channel does not carry the Steam League build.
inline constexpr bool UpdaterManualOnly()
{
#ifdef IMPERIVM_STEAM_LEAGUE
	return true;
#else
	return false;
#endif
}

void InstallUpdater();
int UpdaterModeGet();
void UpdaterModeSet(int mode);
void UpdaterMenuReached();

struct UpdaterInfo {
	enum State { kNone, kAvailable, kDownloading, kReady, kFailed } state = kNone;
	enum Check { kNotChecked, kChecking, kUpToDate, kNewer, kCheckFailed, kPrivate } check = kNotChecked;
	std::string current, newVersion, notes, error;
	unsigned manualCheck = 0;
	bool visuals = false;
	int percent = 0;
};
UpdaterInfo UpdaterGetInfo();
void UpdaterStartInstall();
bool UpdaterCheckNow();
void UpdaterOpenPrivateRelease();
void UpdaterRestartNow();
