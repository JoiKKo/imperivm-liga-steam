// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Imperivm Liga Steam contributors
// Part of Imperivm Liga Steam. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.

#pragma once
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>

namespace replay {
enum class Status { Ready, Unavailable, Damaged, WrongType, WrongVersion };

constexpr uint32_t kMagic = 0x76787367;
constexpr uint32_t kBlockSize = 131072;
// A 32-bit uncompressed size needs at most 32768 block offsets.
constexpr size_t kMaxDirectory = 14 + 4 * 32768;

constexpr Status Header(uint32_t magic, uint32_t build, uint32_t type, uint32_t expected)
{
	if (magic != kMagic) return Status::Damaged;
	if (build != expected) return Status::WrongVersion;
	return type == 4 ? Status::Ready : Status::WrongType;
}

inline bool BlockDirectory(const std::string &prefix, size_t fileSize, size_t limit = kMaxDirectory)
{
	const auto word = [&](size_t pos) {
		uint32_t value = 0;
		std::memcpy(&value, prefix.data() + pos, sizeof(value));
		return value;
	};
	if (fileSize < 20 || prefix.size() < 18 || prefix.size() > fileSize || prefix.compare(0, 4, "LZIS") ||
		word(8) != kBlockSize || prefix[12] != 2) return false;
	const uint32_t raw = word(4);
	if (raw < 128) return false;
	const uint32_t count = 1 + (raw - 1) / kBlockSize;
	const uint32_t header = 14 + count * 4;
	if (header > limit || prefix.size() < header || word(14) != header) return false;
	uint32_t previous = 0;
	for (uint32_t i = 0; i < count; ++i) {
		const uint32_t offset = word(14 + 4 * i);
		if (offset <= previous || offset - previous < 2 || offset > fileSize - 2) return false;
		previous = offset;
	}
	return true;
}

// Plain gsxv streams and LZIS archives both need the engine's inner header check.
inline bool Container(const std::string &prefix, size_t fileSize)
{
	if (prefix.size() > fileSize) return false;
	if (prefix.compare(0, 4, "gsxv") == 0) return prefix.size() >= 12 && fileSize >= 128;
	return BlockDirectory(prefix, fileSize);
}
}
