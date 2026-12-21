// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 THIONG
// Part of Imperivm Resurrected. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#pragma once
#include <cstdint>
#include <map>
#include <string>

#include "core/warclans.h"

struct OnlineRoom;

// The allowlist belongs to one hosting session, including the first update on the Steam thread.
void WarRoomPrepare(const WarClans &policy, const std::string &ticket = {});
std::string WarRoomTicket(uint64_t lobby);
void WarRoomCreateFailed();
void WarRoomFilter(std::map<uint64_t, int> &peers);
void WarRoomTick();
bool WarRoomCanStart(const OnlineRoom &room, int humans);
