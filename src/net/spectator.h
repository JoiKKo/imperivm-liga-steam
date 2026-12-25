// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 THIONG
// Part of Imperivm Liga Steam. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#pragma once
#include <cstdint>
#include <string>
#include "core/replayfile.h"
#include "game/playerpov.h"

// Game thread only. Inspect the selected file before dismissing the load dialog.
replay::Status SpectatorCheckReplay(const std::string &vfs, const std::string &diskPath);
void InstallSpectator(bool knownExe);
void SpectatorGameThreadTick();
// On the game thread, before the finished game's command stream is destroyed. Returns a local file in the active profile.
bool SpectatorSaveWarReplay(uint64_t lobby, int64_t startedAtMs, std::string &diskPath);

bool SpectatorWatching();
bool SpectatorViewing();
// Game thread only. Replay a menu departure using the broadcaster's rule.
bool SpectatorReservesArmy();
bool SpectatorCovering();
std::string SpectatorStatusText();
int SpectatorProgress();
bool SpectatorWantsWake();
int SpectatorLagMs();
bool SpectatorHostPaused();
int SpectatorDelaySec();

struct SpectatorState {
	bool paused = false, broadcast = false, atLive = false, busy = false;
	bool collapsed = false;
	bool ended = false;
	bool uiHidden = false;
	int speed = 1;
	unsigned cur = 0, total = 0;
	unsigned target = 0;
	// Following a player's view (a broadcast only): -1 nobody; paused once the spectator moves the camera.
	bool canFollow = false;
	int follow = -1;
	bool followPaused = false;
	std::string followName;
	uint32_t followRgb = 0;
};
bool SpectatorControls(SpectatorState &out);
// 0 pause, 1 the next speed, 2 and 3 ten seconds back and forward, 4 live, 5 the game's interface, 6 the bar, 7 the next player to follow,
// 8 to 11 the speed ×1, ×2, ×4 or ×8.
void SpectatorControl(int id);
void SpectatorBarPos(double &centerX, double &top, int mode);
void SpectatorSeekFraction(double fraction);
bool SpectatorHandleKey(unsigned msg, unsigned wp, long lp);

// The host relays the centre and zoom at the player's match clock. Zoom is in thousandths, with 0 for native and 1 for the overview.
void SpectatorNoteCamera(int player, int x, int y, int zoom, uint32_t clock);

bool SpectatorPovBroadcastActive();
void SpectatorPublishPov(int player, const PlayerPovFrame &frame);
bool SpectatorFollowPov(PlayerPovView &out);
void SpectatorOnPlayerPov(int roomNumber, const std::string &wire);
