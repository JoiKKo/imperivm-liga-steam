// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Imperivm Liga Steam contributors
// Part of Imperivm Resurrected. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#pragma once

#include <cstdint>

// Only the latest local order. Identities are compared, never dereferenced.
struct CavalryTiming {
	static constexpr unsigned kLimit = 128;
	struct Sample {
		uint32_t realMs, gameMs;
		int approachMs, animationMs;
	};

	void Clear() { count = 0; }

	bool Begin(const void *game, uint32_t real, uint32_t now)
	{
		Clear();
		if (world == game && logged && real - lastLog < 2000) return false;
		world = game;
		began = now;
		start = real;
		return true;
	}

	void Add(const void *unit, const void *target)
	{
		if (!unit || !target || count == kLimit || (count && target != aim)) return;
		aim = target;
		selected[count++] = unit;
	}

	bool Targets(const void *target) const { return count && target == aim; }

	bool Resolve(const void *game, const void *unit, const void *hero, const void *target, uint32_t real, uint32_t now, uint32_t animation, Sample &out)
	{
		if (!Targets(target)) return false;
		if (game != world || now < began || now - began > 15000 || real - start > 30000) {
			Clear();
			return false;
		}
		// A swing already in progress when another order was issued is not its response.
		if (animation != UINT32_MAX && (animation < began || animation > now)) return false;
		for (unsigned i = 0; i < count; ++i) {
			if (selected[i] != unit && selected[i] != hero) continue;
			out = {real - start, now - began, -1, -1};
			if (animation != UINT32_MAX) {
				out.approachMs = int(animation - began);
				out.animationMs = int(now - animation);
			}
			Clear();
			lastLog = real;
			logged = true;
			return true;
		}
		return false;
	}

private:
	const void *world = nullptr, *aim = nullptr, *selected[kLimit] = {};
	unsigned count = 0;
	uint32_t began = 0, start = 0, lastLog = 0;
	bool logged = false;
};

void ObserveCavalryOrder(const char *player);
void ObserveCavalryStrike(const char *attacker, const char *defender);
