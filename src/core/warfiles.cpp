// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 THIONG
// Part of Imperivm Resurrected. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#include "core/warfiles.h"

#include <cstdint>
#include <cstring>

#include "core/warhistory.h"

namespace {
uint32_t Word(const std::string &data, size_t pos)
{
	uint32_t value = 0;
	std::memcpy(&value, data.data() + pos, sizeof(value));
	return value;
}

uint32_t Big(const std::string &data, size_t pos)
{
	const auto *p = reinterpret_cast<const unsigned char *>(data.data() + pos);
	return (uint32_t(p[0]) << 24) | (uint32_t(p[1]) << 16) | (uint32_t(p[2]) << 8) | p[3];
}
}

bool WarMediaValid(const std::string &data, bool replay)
{
	if (!replay) {
		if (data.size() < 57 || data.size() > kWarPngLimit || data.compare(0, 8, "\x89PNG\r\n\x1a\n") != 0 ||
			Big(data, 8) != 13 || data.compare(12, 4, "IHDR") || data.compare(data.size() - 8, 4, "IEND")) return false;
		const uint32_t w = Big(data, 16), h = Big(data, 20);
		return w && h && w <= 4096 && h <= 4096 && data[24] == 8 && (data[25] == 2 || data[25] == 6) && data[28] == 0;
	}
	return data.size() <= kWarReplayLimit && WarReplayHeaderValid(data, data.size());
}

bool WarReplayHeaderValid(const std::string &prefix, size_t fileSize)
{
	constexpr uint32_t blockSize = 131072;
	if (fileSize < 20 || prefix.size() < 18 || prefix.size() > fileSize || prefix.compare(0, 4, "LZIS") ||
		Word(prefix, 8) != blockSize || prefix[12] != 2) return false;
	const uint32_t raw = Word(prefix, 4);
	if (raw < 128) return false;
	const uint32_t count = 1 + (raw - 1) / blockSize;
	const uint32_t header = 14 + count * 4;
	if (header > kWarReplayHeaderLimit || prefix.size() < header || Word(prefix, 14) != header) return false;
	uint32_t previous = 0;
	for (uint32_t i = 0; i < count; ++i) {
		const uint32_t offset = Word(prefix, 14 + 4 * i);
		if (offset <= previous || offset - previous < 2 || offset > fileSize - 2) return false;
		previous = offset;
	}
	return true;
}
