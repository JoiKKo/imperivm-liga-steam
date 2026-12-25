// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 THIONG
// Part of Imperivm Liga Steam. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <memory>
#include <vector>

#include "game/worldcam.h"
#include "game/worldfog.h"
#include "game/worldmarkers.h"

// The living world of the continuous zoom (game/worldzoom.h): every object of the map the local player may see (every object of the
// map's grid of cells, whatever its kind, not only those near the game's view) and the decor, each with the picture the game would draw
// it with now (its animation, its direction, its owner's colours), as instances for the presenter (app/worldgpu.h), taken on the game
// thread with the updates of the match. The objects are read as they are; the entity of a class the game has not loaded yet is loaded
// by the game's own CVXScriptClass::GetEntity, as it would the first time one shows near its view. The frame of an object without a
// visual of its own (one far from the game's view) is found from its own animation fields as its visual would show it
// (CVXMapObj::PlayVisualAnimation 0053f4c0, CVXVisibleEntity::PlayAnimation 0062a0e0 and Draw 00629a50), and so are its ring and its
// health bar. The pictures of every entity are loaded ahead when the first object of it is met; one whose pictures are not all on the card
// yet is drawn with the last ones that were.
// Units the local player does not see are never handed over; what it has not explored is drawn black by the presenter.

// What an instance draws: a picture of the atlas (game/worldsprites.h) through its palette, the ground under it halved (a shadow), black
// over the ground as each texel says, its own RGB555 colours, the clouds' two mixes (adding light, or taking it), a rectangle of `color`
// (a health bar), the ellipse inscribed in it, a projected pixel wide (a ring), or the notches of a bar's stamina, three pixels each.
enum : uint8_t {
	kSpriteIndexed = 0, kSpriteShadow = 1, kSpriteAlpha = 2, kSpriteRgb = 3, kSpriteLighten = 4, kSpriteDarken = 5, kSpriteFill = 6, kSpriteRing = 7,
	kSpriteNotches = 8, kSpriteTracks = 9
};

// An instance of the presenter's pass, 40 bytes as its vertex stream reads them: on the projected rectangle (x, y, w, h), the cell at
// (cellX, cellY) of the page.
struct WorldSprite {
	float x = 0, y = 0, w = 0, h = 0;
	uint16_t cellX = 0, cellY = 0, page = 0, palette = 0;
	// How the texels are (kWorldTexels...), and the one that shows nothing.
	// Bit 0 of detail selects an HD plane. The high bits hold the wildlife enlargement in percent.
	uint8_t kind = kSpriteFill, texels = 0, clear = 0, detail = 0;
	// R, G, B, A bytes. Wildlife layers use the first two for their offsets from the feet, biased by 128.
	uint32_t color = 0xffffffffu;
	float alpha = 1;
	// From here to where it was in the scene before (WorldScene::serial less one), when it moved.
	int16_t backX = 0, backY = 0;
};
static_assert(sizeof(WorldSprite) == 40, "the presenter reads 40 bytes an instance");

// Both endpoints of the motion cover every pose the presenter can interpolate between scenes.
struct WorldArmyBounds {
	float left = 0, top = 0, right = 0, bottom = 0;

	void Include(const WorldSprite &s)
	{
		const float x = s.x + s.backX, y = s.y + s.backY;
		if (right <= left) {
			left = right = s.x;
			top = bottom = s.y;
		}
		left = (std::min)(left, (std::min)(x, s.x));
		top = (std::min)(top, (std::min)(y, s.y));
		right = (std::max)(right, (std::max)(x, s.x) + s.w);
		bottom = (std::max)(bottom, (std::max)(y, s.y) + s.h);
	}

	struct Pixels {
		int left, top, right, bottom;
	};

	Pixels OnScreen(const float cam[4], float radius) const
	{
		// kArmyHlsl samples out to 1.9 radii. Allow a half pixel of sprite growth or snapping, one for linear filtering and one for rounding.
		const float margin = 1.9f * radius + 2.5f;
		return {static_cast<int>(std::floor(left * cam[0] + cam[1] - margin)), static_cast<int>(std::floor(top * cam[3] + cam[2] - margin)),
			static_cast<int>(std::ceil(right * cam[0] + cam[1] + margin)), static_cast<int>(std::ceil(bottom * cam[3] + cam[2] + margin))};
	}
};

// A strip of the land near the camera: where it is (projected) and its slot of the presenter's array.
struct WorldLandStrip {
	float x = 0, y = 0, w = 0, h = 0;
	float slot = 0;
};

// An icon the game puts on its strategic map (units under attack, an army that starves, a settlement taken, a mark of the chat, a note): its
// point of the projected space and its picture, whose rectangle is in logical pixels from that point: as large on screen at any z.
struct WorldIcon {
	float x = 0, y = 0;
	WorldSprite sprite;
	// Of two notifications that overlap, only the one with the higher priority shows (a note always does).
	bool note = false, hunger = false;
	uint32_t priority = 0;

	WorldSprite Placed(const WorldCamSample &cam, float back, float shown) const
	{
		WorldSprite s = sprite;
		const float px = cam.mcx + (x + s.backX * back - cam.cx) * cam.zx;
		const float py = cam.mcy + (y + s.backY * back - cam.cy) * cam.zy;
		if (hunger) {
			// The native notification sheet has a top-left origin. Its bottom belongs just above the health bar.
			s.x = std::floor(px - s.w / 2 + 0.5f);
			s.y = std::floor(py + 0.5f) - s.h - 2;
		}
		else {
			s.x += std::floor(px + 0.5f);
			s.y += std::floor(py + 0.5f);
			s.alpha *= shown;
		}
		s.backX = s.backY = 0;
		return s;
	}
};

struct WorldScene {
	uint64_t serial = 0;
	// The pictures it draws with (WorldSpritesEpoch).
	uint64_t epoch = 0;
	// The match's clock and when it was read (WorldCamNow), and the projected rectangle it has the objects of.
	unsigned tick = 0;
	int64_t at = 0;
	float view[4] = {};
	// The objects it leaves out for want of any picture of them.
	int missing = 0;
	// In the order they are drawn.
	std::vector<WorldSprite> sprites;
	// The settlements' outlines and the soldiers' silhouettes, in the colour of the owner or the game's selection.
	std::vector<WorldMarker> markers;
	std::vector<WorldSprite> armies;
	WorldArmyBounds armyBounds;
	std::vector<WorldSprite> mules;
	WorldArmyBounds muleBounds;
	std::vector<WorldIcon> icons;
	bool tracking = false;
	uint64_t fogEpoch = 0;
	bool lostSight = false;
	std::shared_ptr<const WorldFogGrid> explored;
};

// Game thread, with each update of a match in which the world may be drawn: reads the map's decor (once per map, a slice at a time) and
// loads the entities of the classes met.
void WorldObjectsStep();
// The game's classic map paints units separately after the background. Use the same vision as the animated view.
void WorldObjectsPrepareClassic();
bool WorldClassicUnitVisible(char *obj);
// Game thread, with the updates of the match while the world is drawn: the scene of the objects in `view` (the projected rectangle the
// camera may show before the next scene: left, top, right, bottom), or null when it cannot be read. In the overview the selection
// remains visible even when the owner indicators are disabled.
std::shared_ptr<const WorldScene> WorldObjectsCapture(const float view[4], float overviewZoom, bool owners, const WorldFogView &fog);
// Game thread: the match is over.
void WorldObjectsForget();
