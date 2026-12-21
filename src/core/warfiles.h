// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 THIONG
// Part of Imperivm Resurrected. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#pragma once
#include <cstddef>
#include <string>

// LZIS stores a 14-byte preamble and one offset for each 128 KiB of uncompressed data.
constexpr size_t kWarReplayHeaderLimit = 14 + 4 * 2048;
bool WarReplayHeaderValid(const std::string &prefix, size_t fileSize);

// Cheap bounds and signature checks only. The native game owns replay deserialization.
bool WarMediaValid(const std::string &data, bool replay);
