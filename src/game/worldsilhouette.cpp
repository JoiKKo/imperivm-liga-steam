// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 THIONG
// Part of Imperivm Resurrected. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#include "game/worldsilhouette.h"

#define NOMINMAX
#include <windows.h>

#include <cstddef>
#include <memory>
#include <new>
#include <unordered_map>

#include "addr/engine.h"
#include "addr/world.h"
#include "game/gamelayout.h"

namespace {
typedef void *(__fastcall *CacheCtor_t)(void *cache, void *edx, int zoom);
typedef void *(__fastcall *GetEntity_t)(const char *cls, void *edx);
typedef void *(__fastcall *EntityBitmap_t)(void *cache, void *edx, void *entity);
typedef void *(__cdecl *LockedPtr_t)(unsigned handle);
typedef const unsigned char *(__fastcall *PixelPtr_t)(void *bitmap, void *edx, int x, int y);

// MiniMapEntityCache keeps its bitmaps locked for the whole session, one cache per native zoom.
struct Cache {
	alignas(8) unsigned char native[0x90];
	bool ready = false;
	std::unordered_map<const char *, std::shared_ptr<const WorldSilhouette>> masks;
};
Cache g_caches[3];

void *Bitmap(Cache &cache, const char *cls, int zoom, int &w, int &h)
{
	__try {
		if (!cache.ready) {
			reinterpret_cast<CacheCtor_t>(addr::kMiniMapCacheCtor)(cache.native, nullptr, zoom);
			cache.ready = true;
		}
		void *entity = reinterpret_cast<GetEntity_t>(addr::kScriptClassGetEntity)(cls, nullptr);
		if (!entity) return nullptr;
		void *bmp = reinterpret_cast<EntityBitmap_t>(addr::kMiniMapEntityBitmap)(cache.native, nullptr, entity);
		// Bitmap +4 is the memory handle, +8 and +0xc the size, +0x10 the depth in bits.
		if (!bmp || Field<short>(bmp, 0x10) != 32) return nullptr;
		w = Field<int>(bmp, 8);
		h = Field<int>(bmp, 0xc);
		if (w <= 0 || h <= 0 || w > 256 || h > 256) return nullptr;
		if (!reinterpret_cast<LockedPtr_t>(addr::kMemLockedPtr)(Field<unsigned>(bmp, 4))) return nullptr;
		return bmp;
	}
	__except (EXCEPTION_EXECUTE_HANDLER) {
		return nullptr;
	}
}

bool ReadAlpha(void *bmp, WorldSilhouette &mask)
{
	__try {
		// Virtual slot +0x10 accounts for the bitmap's row order and pitch.
		const auto pixel = reinterpret_cast<PixelPtr_t>((*reinterpret_cast<void ***>(bmp))[0x10 / 4]);
		for (int y = 0; y < mask.h; y++) {
			const unsigned char *row = pixel(bmp, nullptr, 0, y);
			if (!row) return false;
			for (int x = 0; x < mask.w; x++) mask.alpha[static_cast<size_t>(y) * mask.w + x] = row[x * 4 + 3] / 255.0f;
		}
		return true;
	}
	__except (EXCEPTION_EXECUTE_HANDLER) {
		return false;
	}
}
}

std::shared_ptr<const WorldSilhouette> WorldSilhouetteOf(const char *cls, int zoom)
{
	if (!cls || (zoom != 8 && zoom != 16 && zoom != 32)) return nullptr;
	Cache &cache = g_caches[zoom == 8 ? 0 : zoom == 16 ? 1 : 2];
	try {
		auto [it, added] = cache.masks.try_emplace(cls);
		auto &result = it->second;
		if (!added) return result;
		int w = 0, h = 0;
		void *bmp = Bitmap(cache, cls, zoom, w, h);
		if (!bmp) return nullptr;
		auto mask = std::make_shared<WorldSilhouette>();
		mask->w = w;
		mask->h = h;
		mask->alpha.resize(static_cast<size_t>(w) * h);
		if (!ReadAlpha(bmp, *mask)) return nullptr;
		result = mask;
		return mask;
	}
	catch (const std::bad_alloc &) {
		return nullptr;
	}
}

void WorldSilhouettesForget()
{
	for (Cache &cache : g_caches) cache.masks.clear();
}
