// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 THIONG
// Part of Imperivm Liga Steam. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#pragma once
#include <algorithm>
#include <cstdint>
#include <memory>
#include <vector>

#include "game/worldsilhouette.h"

// A settlement's picture in projected coordinates. Its contour uses the original big map bitmap when available.
struct WorldMarker {
	float left = 0, top = 0, right = 0, bottom = 0;
	uint32_t color = 0;
	std::shared_ptr<const WorldSilhouette> shape;
	bool neutral = false;

	void Include(const WorldMarker &other)
	{
		left = (std::min)(left, other.left);
		top = (std::min)(top, other.top);
		right = (std::max)(right, other.right);
		bottom = (std::max)(bottom, other.bottom);
	}
};

// ZoomMapGetObjColor raises the brightest channel by a sixth to keep dark uniforms visible on the land.
inline uint32_t WorldArmyColor(uint32_t owner, uint32_t selection)
{
	if (selection || !owner) return selection;
	const unsigned r = owner & 0xff, g = owner >> 8 & 0xff, b = owner >> 16 & 0xff;
	const unsigned top = (std::max)({r, g, b, 1u}), to = (std::min)(255u, top + 43);
	return r * to / top | (g * to / top) << 8 | (b * to / top) << 16 | 0xff000000u;
}

inline uint32_t WorldMuleColor(uint32_t owner, bool owners, bool hidden, bool held)
{
	return owners && !hidden && !held ? WorldArmyColor(owner, 0) : 0;
}

struct WorldHungerMember {
	uint16_t handle, leader;
	int x, y, barY;
	int16_t backX, backY;
};

inline bool WorldHungerEligible(bool local, bool drawn, int health, int food, unsigned now, unsigned end)
{
	return local && drawn && health > 0 && food == 0 && now <= end;
}

struct WorldHungerGroup {
	size_t notice;
	std::vector<WorldHungerMember> members;
};

// One army may post several alerts. For troops without a hero keep the game's own notification groups.
inline void WorldGroupHunger(std::vector<WorldHungerGroup> &groups, size_t notice, const std::vector<WorldHungerMember> &members)
{
	for (const auto &m : members) {
		const auto it = std::find_if(groups.begin(), groups.end(), [&](const WorldHungerGroup &g) {
			return g.members.front().leader == m.leader && (m.leader != 0xffff || g.notice == notice);
		});
		if (it == groups.end()) groups.push_back({notice, {m}});
		else it->members.push_back(m);
	}
}

// Anchor the icon to a living member, never to empty ground between units.
inline const WorldHungerMember *WorldHungerAnchor(const std::vector<WorldHungerMember> &members)
{
	if (members.empty()) return nullptr;
	double cx = 0, cy = 0;
	for (const auto &m : members) {
		cx += m.x;
		cy += m.y;
	}
	cx /= members.size();
	cy /= members.size();
	const WorldHungerMember *best = nullptr;
	double nearest = 0;
	for (const auto &m : members) {
		const double dx = m.x - cx, dy = m.y - cy;
		const double distance = dx * dx + dy * dy;
		if (!best || distance < nearest || (distance == nearest && m.handle < best->handle)) {
			best = &m;
			nearest = distance;
		}
	}
	return best;
}

// The game selects a hero in place of its soldiers. Share the hero's native colour only with troops of the same player in this scene.
class WorldSelection {
	struct Hero {
		uint16_t owner, handle;
		uint32_t color;
	};
	std::vector<Hero> heroes;

public:
	void SelectHero(uint16_t owner, uint16_t handle, uint32_t color)
	{
		if (handle != 0xffff) heroes.push_back({owner, handle, color});
	}

	uint32_t Color(uint16_t owner, uint16_t leader) const
	{
		if (leader != 0xffff) {
			for (const Hero &hero : heroes) {
				if (hero.owner == owner && hero.handle == leader) return hero.color;
			}
		}
		return 0;
	}
};
