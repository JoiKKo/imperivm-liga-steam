// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Imperivm Liga Steam contributors
// Part of Imperivm Resurrected. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#pragma once
#include <cstdint>
#include <vector>

class ISteamUserStats;

namespace steamclans {

struct Row {
	uint64_t id = 0;
	int score = 0;
	std::vector<int32_t> data;
};

bool Enabled();
// Blocking calls for the clan worker. A write consumes that thread's most recent successful read.
bool Read(uint64_t actor, std::vector<Row> &rows);
bool Write(const Row &row);

// The League scheduler owns the single outstanding Steam upload and user-specific download.
namespace worker {
bool Tick(bool mayStart, ISteamUserStats *(*stats)());
bool Callback(uint64_t call, int callback, const void *data, unsigned bytes);
void TrackUpload();
}

}
