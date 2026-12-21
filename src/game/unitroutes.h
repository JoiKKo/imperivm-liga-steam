// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 THIONG
// Part of Imperivm Resurrected. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#pragma once
#include <cstdint>
#include <utility>
#include <vector>

// Keep the game's own order markers without the extra dotted path.
constexpr bool kShowUnitRoutes = false;

// CSelectionManager::OnMessage sends the default order with the right button. With a command waiting for its target the
// right button cancels it, and the left button gives it. A double click can arrive in place of the second press.
constexpr bool UnitOrderPress(int msg, bool armed)
{
	return armed ? (msg == 0x111 || msg == 0x113) : (msg == 0x121 || msg == 0x123);
}

bool CanGiveUnitOrder(int msg);

// By the time the game handles a map press, Shift may have changed since the window received it.
struct UnitOrderButtons {
	bool shiftLeft = false, shiftRight = false;

	bool TakeShift(int msg)
	{
		if (UnitOrderPress(msg, true)) return std::exchange(shiftLeft, false);
		if (UnitOrderPress(msg, false)) return std::exchange(shiftRight, false);
		return false;
	}
};

// Projected clicks only. No path, and no tracking of a target that might later move out of sight.
struct UnitOrderClicks {
	struct Point {
		float x, y;
		uint32_t at;
	};
	std::vector<Point> points;
	bool released = false;
	uint32_t releasedAt = 0;

	void Order(bool queued, float x, float y, float zx, float zy, uint32_t now)
	{
		if (!queued || released) points.clear();
		released = false;
		if (!queued) return;
		for (auto &point : points) {
			const float dx = (point.x - x) * zx, dy = (point.y - y) * zy;
			if (dx * dx + dy * dy > 9) continue;
			point = {x, y, now};
			return;
		}
		if (points.size() == 32) points.erase(points.begin());
		points.push_back({x, y, now});
	}

	float Opacity(uint32_t now) const
	{
		if (!released) return 1.0f;
		const uint32_t elapsed = now - releasedAt;
		return elapsed >= 700 ? 0.0f : 1.0f - elapsed / 700.0f;
	}

	void Update(bool shift, uint32_t now)
	{
		if (!shift && !released) {
			releasedAt = now;
			released = true;
		}
		if (Opacity(now) == 0) points.clear();
	}
};

// Where what is selected is going: one route for each army (its formation's, or its hero's), and one for each group of other units that
// were sent with the same click or go to the same place, never one for each unit.
struct UnitRoutePoint {
	float x = 0, y = 0;
	// The end of an order.
	bool stop = false;
};
typedef std::vector<UnitRoutePoint> UnitRoute;

// Notes which units each click sends. Without it they are told apart by where they end.
void InstallUnitRoutes(bool knownExe);

// Game thread. In projected pixels, from where the unit is to the end of its last order. Only of units the local player commands, and
// nothing of the way through land it has not explored. Reads the game's memory unguarded: call it inside a __try.
void ReadUnitRoutes(std::vector<UnitRoute> &routes);
