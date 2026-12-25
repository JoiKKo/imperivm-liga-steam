// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Imperivm Liga Steam contributors
// Part of Imperivm Liga Steam. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#pragma once

#include <cstdint>
#include <string>

namespace telemetry {
enum class Sharing { Off, DefaultOn, On };
Sharing ReadSharing(const std::string &path, const char *project);
std::string NameScope(uint64_t account);
std::string ReadNameScope(const std::string &path, const char *project);
bool NameAllowed(const std::string &scope, uint64_t account);
bool WriteSharing(const std::string &path, const char *project, bool share, const std::string &scope = {});
}
