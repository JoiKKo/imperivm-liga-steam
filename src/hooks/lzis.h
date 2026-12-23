// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Imperivm Liga Steam contributors
// Part of Imperivm Liga Steam. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#pragma once
#include <cstdint>
#include <cstring>

// LZIS starts with null dictionary entries. Above 2 GiB the signed distance
// to an empty entry looks negative and the encoder reads address zero.
// Both searches must reject unsigned distances above 32 KiB (JG -> JA).
template <class Patch>
bool PatchLzisDistances(uintptr_t first, uintptr_t next, const Patch &patch)
{
	constexpr uint8_t firstCode[] = {0x3d, 0x00, 0x80, 0x00, 0x00, 0x89, 0x5c, 0x24, 0x30, 0x0f, 0x8f, 0x92, 0, 0, 0};
	constexpr uint8_t nextCode[] = {0x81, 0xfa, 0x00, 0x80, 0x00, 0x00, 0x7f, 0x3f};
	constexpr uint8_t nearJa = 0x87, shortJa = 0x77;
	if (std::memcmp(reinterpret_cast<const void *>(first), firstCode, sizeof(firstCode)) ||
		std::memcmp(reinterpret_cast<const void *>(next), nextCode, sizeof(nextCode))) return false;
	if (!patch(first + 10, firstCode + 10, &nearJa, 1)) return false;
	if (patch(next + 6, nextCode + 6, &shortJa, 1)) return true;
	patch(first + 10, &nearJa, firstCode + 10, 1);
	return false;
}
