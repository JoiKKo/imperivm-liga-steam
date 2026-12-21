// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Imperivm Resurrected contributors
// Part of Imperivm Resurrected. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#pragma once
#include <cstdint>
#include <string>

#include "net/clanclient.h"

// The caller serializes access and passes the current account's private directory.
WarDelivery LocalWarSend(const std::string &dir, uint64_t actor, const ClanRoster &roster, bool start, const Json &body);
// A ranked result must match this account's saved Steam start, including the lobby, mode and exact participants.
bool LocalWarSnapshot(const std::string &dir, uint64_t actor, const Json &body, ClanRoster &roster);
ClanResponse LocalWarHistory(const std::string &dir, const ClanQuery &q);
