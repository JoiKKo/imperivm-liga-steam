// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Imperivm Liga Steam contributors
// Part of Imperivm Resurrected. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#define NOMINMAX
#include "check.h"

#include <vector>

#include "core/teamcolors.h"
#include "ui/colorwheel.h"

namespace {

void RoomClicks(int side)
{
	using namespace colorwheel;
	const RECT r = {1063, 229, 1063 + side, 229 + side};
	const auto pick = [&](int x, int y, uint32_t previous) {
		return Pick(false, r, r.left + x, r.top + y, previous, Scope::Room);
	};
	const double radius = (side - 1) / 2.0;
	bool blocked = true;
	for (int y = 0; y < side; ++y) {
		for (int x = 0; x < side; ++x) {
			const double dx = x - radius, dy = y - radius;
			if (dx * dx + dy * dy > radius * radius / 4) continue;
			for (uint32_t prev : {0xff0000u, 0x009b00u, 0x00005au}) {
				if (!IsReservedCustomColor(pick(x, y, prev))) blocked = false;
			}
		}
	}
	CHECK(blocked);
	CHECK(!IsReservedCustomColor(pick(side / 8, side / 2, 0xff0000)));
	CHECK(!IsReservedCustomColor(pick(side / 2, side - 1, 0x009b00)));
	const uint32_t dark = Pick(true, r, r.left, r.bottom + 5, 0x0000ff, Scope::Room);
	CHECK(IsReservedCustomColor(dark));
	CHECK_EQ(Pick(true, r, r.left, r.top, dark, Scope::Room), 0x0000ffu);
}

void RoomAndOptionsDoNotShareTheMask()
{
	using namespace colorwheel;
	ui::Canvas canvas;
	const bool ready = canvas.Ensure(kWidth + 16, kWheel + 16);
	CHECK(ready);
	if (!ready) return;
	std::vector<ui::Hit> hits;
	ui::Painter p{canvas.dc, 1.0f, 0, 0, &hits};
	const COLORREF bg = RGB(26, 22, 18);
	for (Scope scope : {Scope::Room, Scope::Any, Scope::Room}) {
		hits.clear();
		Paint(p, 8, 8, 0xff0000, bg, 1, 2, 0, scope);
		CHECK_EQ(hits.size(), 2u);
		CHECK((GetPixel(canvas.dc, 98, 98) == bg) == (scope == Scope::Room));
		CHECK((GetPixel(canvas.dc, 212, 167) == bg) == (scope == Scope::Room));
		CHECK(GetPixel(canvas.dc, 32, 98) != bg);
	}
	canvas.Release();
}

}

int main()
{
	const RECT wheel = {1063, 229, 1206, 372};
	const auto rim = colorwheel::Pick(false, wheel, 1165, 318, 0x9b0000, colorwheel::Scope::Room);
	CHECK(IsReservedCustomColor(rim));
	CHECK(IsReservedCustomColor(0x4d749b));
	CHECK(IsReservedCustomColor(0x804040));
	CHECK(IsReservedCustomColor(0xff8080));
	CHECK(IsReservedCustomColor(0x595900));
	CHECK(!IsReservedCustomColor(0x5a5a00));
	CHECK(!IsReservedCustomColor(0x0000ff));
	CHECK(!IsReservedPlayerColor(0x4d749b));
	for (int side : {108, 143, 180, 240}) RoomClicks(side);
	RoomAndOptionsDoNotShareTheMask();
	return test::Summary("colorwheel");
}
