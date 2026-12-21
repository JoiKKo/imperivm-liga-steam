// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Imperivm Liga Steam contributors
// Part of Imperivm Resurrected. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#pragma once
#include <cstdint>
#include <string>

#include "net/clanclient.h"

namespace steamclans {
ClanResponse Fetch(const ClanQuery &query, const std::string &dir);
WarDelivery Deliver(const std::string &dir, uint64_t actor, bool start, const Json &body);
}
