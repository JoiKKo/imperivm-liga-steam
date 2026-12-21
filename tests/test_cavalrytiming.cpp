// SPDX-License-Identifier: GPL-3.0-or-later
#include "check.h"

#include "game/cavalrytiming.h"

int main()
{
	int game, hero, horse, other, target;
	CavalryTiming c;
	CavalryTiming::Sample s = {};
	CHECK(c.Begin(&game, 950, 1000));
	c.Add(&hero, &target);
	CHECK(!c.Resolve(&game, &horse, nullptr, &target, 1500, 1700, 1350, s));
	CHECK(!c.Resolve(&game, &horse, &hero, &other, 1500, 1700, 1350, s));
	CHECK(!c.Resolve(&game, &horse, &hero, &target, 1500, 1700, 950, s));
	CHECK(c.Resolve(&game, &horse, &hero, &target, 1500, 1700, 1350, s));
	CHECK_EQ(s.realMs, 550u);
	CHECK_EQ(s.gameMs, 700u);
	CHECK_EQ(s.approachMs, 350);
	CHECK_EQ(s.animationMs, 350);
	CHECK(!c.Resolve(&game, &horse, &hero, &target, 1510, 1710, 1350, s));
	CHECK(!c.Begin(&game, 1700, 2000));
	CHECK(c.Begin(&game, 3500, 4000));
	c.Add(&horse, &target);
	CHECK(c.Begin(&game, 3510, 4010));
	CHECK(!c.Resolve(&game, &horse, nullptr, &target, 3800, 4200, 4090, s));
	c.Add(&horse, &target);
	CHECK(!c.Resolve(&game, &horse, nullptr, &target, 18000, 20000, 19700, s));
	CHECK(c.Begin(&game, UINT32_MAX - 100, 20000));
	c.Add(&horse, &target);
	CHECK(c.Resolve(&game, &horse, nullptr, &target, 199, 20500, UINT32_MAX, s));
	CHECK_EQ(s.realMs, 300u);
	CHECK_EQ(s.approachMs, -1);
	CHECK_EQ(s.animationMs, -1);
	return test::Summary("cavalrytiming");
}
