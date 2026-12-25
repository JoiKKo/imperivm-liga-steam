// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Imperivm Liga Steam contributors
// Part of Imperivm Liga Steam. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#include "check.h"
#include "game/unitpreload.h"
#include <vector>

int main()
{
	// Replay the reported 313 classes and 3032 ms of work, including a slow indivisible call.
	for (const bool multiplayer : {false, true}) {
		size_t next = 0, calls = 0, updates = 0;
		double total = 0;
		bool done = false;
		while (!done && updates < 1000) {
			++updates;
			double ms = 0;
			unsigned loaded = 0;
			done = unitart::Step(next, 626, multiplayer, [&](size_t i) {
				CHECK_EQ(i, calls++);
				if (i % 2 == 0) return false;
				if (multiplayer) CHECK(ms < 4.0 && loaded < 4);
				++loaded;
				ms += i == 1 ? 224.0 : 9.0;
				return true;
			}, [&] { return ms; });
			total += ms;
		}
		CHECK(done);
		CHECK_EQ(calls, 626u);
		CHECK(total == 3032.0);
		CHECK_EQ(updates, multiplayer ? 313u : 1u);
	}
	size_t next = 0;
	const auto load = [](size_t) { return true; };
	const auto coarse = [] { return 0.0; };
	CHECK(!unitart::Step(next, 6, true, load, coarse));
	CHECK_EQ(next, 4u);
	CHECK(unitart::Step(next, 6, true, load, coarse));
	CHECK_EQ(next, 6u);
	CHECK(unitart::Step(next, 0, true, load, coarse));
	return test::Summary("unitpreload");
}
