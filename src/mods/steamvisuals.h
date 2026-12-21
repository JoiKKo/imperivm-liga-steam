// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 THIONG
// Part of Imperivm Resurrected. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#pragma once

#include <cstdint>
#include <functional>
#include <string>

namespace steamvisuals {
using Fetch = std::function<bool(const std::string &url, const std::string &path, uint64_t bytes)>;
enum class Result { Complete, DownloadFailed, InvalidPack, WriteFailed };
bool Missing(const std::string &game);
Result Restore(const std::string &game, const Fetch &fetch);
}
