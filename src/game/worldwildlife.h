// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 THIONG
// Part of Imperivm Liga Steam. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#pragma once
#include <algorithm>
#include <cstddef>
#include <cstdint>

#include "game/worldobjects.h"

// Percent added at a distance. The script's Animal class covers deer but not predators.
enum class Wildlife : uint8_t { None = 0, Deer = 60, Wolf = 80, Bear = 40, Lion = 50 };
constexpr float kWildlifeFromZ = 0.5f, kWildlifeWholeZ = 0.2f;

template<typename IsA>
Wildlife WorldWildlifeKind(const IsA &isA)
{
	if (isA("Deer")) return Wildlife::Deer;
	if (isA("WolfUnit") && !isA("WolfSummoned")) return Wildlife::Wolf;
	if (isA("BearUnit")) return Wildlife::Bear;
	if (isA("LionM") || isA("LionF") || isA("LionMUnit") || isA("LionFUnit")) return Wildlife::Lion;
	return Wildlife::None;
}

// BaseAnimal sets always_visible_on_minimap in both the game and Community Mod. Fish and Hen clear it.
// Only wild species inherit the map exception here, never a player's summoned units.
template<typename IsA>
bool WorldMapAnimal(Wildlife kind, const IsA &isA)
{
	return kind != Wildlife::None || isA("BoarUnit") || isA("WildHorse") || isA("Crow") || (isA("Eagle") && !isA("EagleSummoned"));
}

// Wild species keep the same visibility when the camera switches between the map and the ground.
// Other ambient animals (e.g. fish) keep their ground rules, including the native visual's veto.
struct WorldAnimalSight {
	bool wild = false, ambient = false;

	bool InFog(bool overview, bool hidden) const
	{
		return wild || (ambient && !overview && !hidden);
	}
};

inline float WorldWildlifeStrength(float zoom)
{
	const float t = std::clamp((kWildlifeFromZ - zoom) / (kWildlifeFromZ - kWildlifeWholeZ), 0.0f, 1.0f);
	return t * t * (3 - 2 * t);
}

// Body and shadow are trimmed independently in the atlas. Scale both about the same point, or the feet slide as the pose changes.
inline bool WorldWildlifeLayers(WorldSprite *layers, size_t count, int x, int y, Wildlife kind)
{
	if (kind == Wildlife::None) return false;
	bool body = false;
	for (size_t i = 0; i < count; ++i) {
		const WorldSprite &s = layers[i];
		if (s.kind != kSpriteIndexed && s.kind != kSpriteShadow) continue;
		if (s.x - x < -128 || s.x - x > 127 || s.y - y < -128 || s.y - y > 127) return false;
		if (s.kind == kSpriteIndexed && s.alpha > 0) body = true;
	}
	if (!body) return false;
	for (size_t i = 0; i < count; ++i) {
		WorldSprite &s = layers[i];
		if (s.kind != kSpriteIndexed && s.kind != kSpriteShadow) continue;
		s.detail |= static_cast<uint8_t>(static_cast<unsigned>(kind) << 1);
		s.color = 0xff000000u | static_cast<uint32_t>(s.x - x + 128) | (static_cast<uint32_t>(s.y - y + 128) << 8);
	}
	return true;
}
