// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 THIONG
// Part of Imperivm Liga Steam. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#include "game/worldhd.h"

#include <cstring>

#include "miniz.h"

namespace {
uint32_t PixelBytes(uint32_t w, uint32_t h, uint32_t format)
{
	return w * h * 16 * (format == 1 ? 2 : 1);
}
}

uint64_t WorldHd::Fingerprint(const std::vector<uint8_t> &packed)
{
	uint64_t key = 14695981039346656037ull;
	for (uint8_t v : packed) key = (key ^ v) * 1099511628211ull;
	return key;
}

WorldHd::WorldHd(const std::string &path) : file(path, std::ios::binary | std::ios::ate)
{
	static_assert(sizeof(Entry) == 32, "IRHD0001 record");
	if (!file) return;
	const std::streamoff length = file.tellg();
	if (length < 12 || length > (128 << 20)) return;
	char magic[8];
	uint32_t count = 0;
	if (!file.seekg(0) || !file.read(magic, 8) || std::memcmp(magic, "IRHD0001", 8) ||
		!file.read(reinterpret_cast<char *>(&count), 4) || !count || count > 1168) return;
	uint32_t next = 12 + count * sizeof(Entry);
	std::unordered_map<uint64_t, Entry> index;
	for (uint32_t i = 0; i < count; ++i) {
		Entry e;
		if (!file.read(reinterpret_cast<char *>(&e), sizeof(e)) || !e.w || !e.h || e.w > 150 || e.h > 150 ||
			(e.format != 1 && e.format != 7) || !e.packed || e.packed > 4096 || e.offset != next ||
			!index.emplace(e.hash, e).second) return;
		next += PixelBytes(e.w, e.h, e.format);
		if (next > length) return;
	}
	if (next == length) entries.swap(index);
}

const WorldHd::Entry *WorldHd::Find(int w, int h, int format, const std::vector<uint8_t> &packed) const
{
	if (entries.empty() || w <= 0 || w > 150 || h <= 0 || h > 150 || packed.size() > 4096 ||
		(format != 1 && format != 7)) return nullptr;
	const auto it = entries.find(Fingerprint(packed));
	if (it == entries.end()) return nullptr;
	const Entry &e = it->second;
	if (e.w != static_cast<uint32_t>(w) || e.h != static_cast<uint32_t>(h) ||
		e.format != static_cast<uint32_t>(format) || e.packed != packed.size()) return nullptr;
	return &e;
}

uint32_t WorldHd::Match(int w, int h, int format, const std::vector<uint8_t> &packed) const
{
	const Entry *e = Find(w, h, format, packed);
	return e ? e->offset : 0;
}

bool WorldHd::Read(int w, int h, int format, const std::vector<uint8_t> &packed, std::vector<uint8_t> &pixels, uint32_t expected)
{
	const Entry *e = Find(w, h, format, packed);
	if (!e || (expected && e->offset != expected)) return false;
	pixels.resize(PixelBytes(e->w, e->h, e->format));
	file.clear();
	return file.seekg(e->offset) && file.read(reinterpret_cast<char *>(pixels.data()), pixels.size()) &&
		mz_crc32(MZ_CRC32_INIT, pixels.data(), pixels.size()) == e->crc;
}
