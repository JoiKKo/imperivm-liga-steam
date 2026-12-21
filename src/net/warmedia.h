// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 THIONG
// Part of Imperivm Resurrected. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#pragma once
#include <cstdint>
#include <string>

struct Json;

struct WarCaptureContext {
	uint64_t actor = 0, lobby = 0;
	int64_t startedAt = 0;
};

// On the game thread, after the match is decided. A player can lose before the rest of their team.
WarCaptureContext WarFinalState(bool endMenu, const WarCaptureContext &previous);
void SaveWarScreenshot(const WarCaptureContext &context, const std::string &png);
void SaveWarReplay(const WarCaptureContext &context, const std::string &path, bool freeAttachment);

// Check the original recording on disk. Only its game-relative name goes into local history.
std::string LocalWarMedia(const std::string &key, bool replay, const Json &file, std::string &relative, int &length);
