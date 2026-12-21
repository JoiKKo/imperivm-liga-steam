// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 THIONG
// Part of Imperivm Resurrected. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#pragma once
#include <cstddef>
#include <cstdint>
#include <fstream>
#include <string>
#include <unordered_map>
#include <vector>

// Only the sprite unpacker reads this file. Keep its index, not all the animations, in the 32-bit process.
class WorldHd {
	struct Entry {
		uint64_t hash;
		uint32_t packed, w, h, format, offset, crc;
	};
	std::ifstream file;
	std::unordered_map<uint64_t, Entry> entries;

public:
	explicit WorldHd(const std::string &path);
	size_t Count() const { return entries.size(); }
	bool Read(int w, int h, int format, const std::vector<uint8_t> &packed, std::vector<uint8_t> &pixels);
	static uint64_t Fingerprint(const std::vector<uint8_t> &packed);
};
