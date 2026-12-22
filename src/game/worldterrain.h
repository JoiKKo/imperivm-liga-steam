// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 THIONG
// Part of Imperivm Liga Steam. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#pragma once
#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

#include "game/worldobjects.h"
#include "game/worldwater.h"

// The land of the far view of the continuous zoom (game/worldzoom.h): the whole map as the game draws it, with its relief and its light, in
// the game's projected pixels, kept by the presenter as one texture with mipmaps (app/worldgpu.h).
// It is drawn on the game thread by the game's own CVXTerrain::RenderRect, on a copy of the terrain object that points at a bitmap of the
// mod's, so the game's terrain and its cache are never written. One tall strip at a time (128 x 1024 projected pixels), the nearest to
// the camera first, within a time budget of each update of the game; each strip is shrunk to the texture's scale and handed to the
// presenter, which never reads the game's memory.

// The texture: w x h texels, each `scale` x `scale` projected pixels, with its top left corner at (x0, y0) of the projected space.
// `tiles` strips make it whole. id 0: no land (no match, or it cannot be drawn).
struct WorldTerrainLayout {
	uint64_t id = 0;
	int w = 0, h = 0, scale = 1;
	float x0 = 0, y0 = 0;
	int tiles = 0;
	// What moves over it (null: the water stays as the land has it).
	std::shared_ptr<const WorldWater> water;
};

// A strip of the texture at (x, y), w x h texels, as A1R5G5B5 (DXGI's B5G5R5A1): the top bit is set where there is land.
struct WorldTerrainTile {
	uint64_t layout = 0;
	int x = 0, y = 0, w = 0, h = 0;
	std::vector<uint16_t> texels;
	// How much water it shows, for the texture of it (game/worldwater.h); empty: none.
	int waterX = 0, waterY = 0, waterW = 0, waterH = 0;
	std::vector<uint8_t> water;
};

// The land near the camera at 1:1, from z = kWorldNearFromZ on (below it the far land is as sharp when it is kept at 1:2 or better): the
// same strips, kept by the presenter in an array of kWorldNearSlots of them (texels as for WorldTerrainTile). The game thread decides which slot holds which strip, so the scene names the slots to draw.
constexpr int kWorldNearW = 128, kWorldNearH = 1024, kWorldNearSlots = 256;
constexpr float kWorldNearFromZ = 0.47f;
struct WorldNearPiece {
	uint64_t serial = 0, build = 0;
	int slot = 0, x = 0, y = 0;
	bool opaque = false;
	std::vector<uint16_t> texels;
	// At 1:kWaterNearScale; empty: none.
	std::vector<uint8_t> water;

	void SetPixels(const std::vector<uint16_t> &pixels, uint16_t unwritten)
	{
		texels.resize(pixels.size());
		uint16_t alpha = 0x8000;
		for (size_t i = 0; i < pixels.size(); i++) {
			texels[i] = pixels[i] == unwritten ? 0 : static_cast<uint16_t>(pixels[i] | 0x8000);
			alpha &= texels[i];
		}
		opaque = alpha != 0 && pixels.size() == static_cast<size_t>(kWorldNearW) * kWorldNearH;
	}
};

// Only the fully opaque strips actually uploaded to this texture can hide the far land.
class WorldNearCoverage {
public:
	void Uploaded(const WorldNearPiece &piece)
	{
		valid_ = false;
		if (piece.slot < 0 || piece.slot >= kWorldNearSlots) return;
		const bool valid = piece.opaque && piece.x >= -32768 && piece.x <= 32767 && piece.y >= -32768 && piece.y <= 32767;
		slots_[piece.slot] = valid ? Slot{piece.build, piece.x, piece.y} : Slot{};
	}

	// WorldTerrainNear emits rows from left to right. A missing strip, even outside the current view, keeps both layers.
	void SetFrame(uint64_t build, const std::vector<WorldLandStrip> &strips, size_t submitted)
	{
		valid_ = false;
		if (!build || strips.empty() || strips.size() > kWorldNearSlots || strips.size() != submitted) return;
		size_t cols = 1;
		while (cols < strips.size() && strips[cols].y == strips[0].y) cols++;
		if (strips.size() % cols) return;
		left_ = strips[0].x;
		top_ = strips[0].y;
		for (size_t i = 0; i < strips.size(); i++) {
			const WorldLandStrip &s = strips[i];
			if (!(s.slot >= 0 && s.slot < kWorldNearSlots) || s.w != kWorldNearW || s.h != kWorldNearH) return;
			const int slot = static_cast<int>(s.slot);
			const Slot &tile = slots_[slot];
			if (s.slot != slot || tile.build != build || tile.x != s.x || tile.y != s.y) return;
			if (s.x != left_ + static_cast<float>((i % cols) * kWorldNearW) || s.y != top_ + static_cast<float>((i / cols) * kWorldNearH)) return;
		}
		right_ = left_ + static_cast<float>(cols * kWorldNearW);
		bottom_ = top_ + static_cast<float>((strips.size() / cols) * kWorldNearH);
		valid_ = true;
	}

	bool Covers(const float cam[4], int left, int top, int right, int bottom) const
	{
		if (!valid_ || left >= right || top >= bottom || !(cam[0] > 0 && cam[0] <= 16 && cam[3] > 0 && cam[3] <= 16)) return false;
		// Adjacent strips share integer vertices. Leave two pixels at the outside for snapping and projection roundoff at short terrain coordinates.
		return left_ * cam[0] + cam[1] <= left - 2.0f && top_ * cam[3] + cam[2] <= top - 2.0f &&
			right_ * cam[0] + cam[1] >= right + 2.0f && bottom_ * cam[3] + cam[2] >= bottom + 2.0f;
	}

private:
	struct Slot {
		uint64_t build = 0;
		int x = 0, y = 0;
	};
	Slot slots_[kWorldNearSlots] = {};
	float left_ = 0, top_ = 0, right_ = 0, bottom_ = 0;
	bool valid_ = false;
};

// A strip to draw: its slot and its top left corner in the projected space.
struct WorldNearRef {
	int slot = 0;
	float x = 0, y = 0;
};

// Render thread: the largest side of a texture and the bytes of a texel the presenter keeps the land with (0: it cannot), and what the
// texture may take of the card's memory with its mips. With another budget the land is drawn again, at the scale that fits it.
void WorldTerrainSetPresenter(int maxSide, int bytesPerTexel, size_t budget);
// Game thread, with each update of a match in which the far view may be on: draws strips for up to `budgetMs`, the nearest to the
// projected point (cx, cy) first. `bounds` are the map's projected bounds (left, top, right, bottom, exclusive).
void WorldTerrainStep(const int bounds[4], float cx, float cy, double budgetMs);
// Game thread: the match is over; the land is dropped.
void WorldTerrainForget();
// Game thread: the frames of the water the game is at.
WorldWaterNow WorldTerrainWaterNow();
// Game thread: every strip of the land is drawn and the presenter has taken them all.
bool WorldTerrainWhole();
// Game thread, with each scene while the camera may show the land at 1:1: the strips over `view` (projected left, top, right, bottom)
// that are in the presenter's array for the scene `serial`, drawing those missing, the nearest to its centre first, for up to
// `budgetMs` (one at least). Only once the far land's layout is known.
// True when every strip over `view` is there.
bool WorldTerrainNear(const float view[4], uint64_t serial, double budgetMs, std::vector<WorldNearRef> &out);
// Render thread: the strips drawn for the scenes up to `upTo`, in order.
void WorldTerrainTakeNear(uint64_t upTo, std::vector<WorldNearPiece> &out);
// Render thread: the array was made (again) and is empty.
void WorldTerrainNearMade();
// Render thread: the texture to keep, and up to `most` of the strips drawn for it since the last call.
WorldTerrainLayout WorldTerrainTake(std::vector<WorldTerrainTile> &out, size_t most);
