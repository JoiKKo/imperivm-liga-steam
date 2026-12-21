// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Imperivm Liga Steam contributors
// Part of Imperivm Resurrected. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#include "check.h"

#include "core/config.h"
#include "core/leaguepalette.h"

namespace {

// The same minimum separation as RoomColorsTooClose, after the game drops three bits per channel.
bool Distinct(uint32_t first, uint32_t second)
{
	const auto diff = [=](int shift) { return static_cast<int>((first >> shift) & 248) - static_cast<int>((second >> shift) & 248); };
	const int dr = diff(16), dg = diff(8), db = diff(0);
	return 2 * dr * dr + 4 * dg * dg + 3 * db * db >= 3 * 60 * 60;
}

void Migration()
{
	using namespace leaguepalette;
	const auto &classic = kAllyPresets[0];
	const uint32_t changed[] = {0x0055ff, 0xffff00, 0xff0000};
	CHECK(UpgradeDefault(false, false, 0, classic, classic));
	CHECK(!UpgradeDefault(false, true, 0, classic, classic));
	CHECK(!UpgradeDefault(false, false, 1, kAllyPresets[1], classic));
	CHECK(!UpgradeDefault(false, false, 2, classic, classic));
	CHECK(!UpgradeDefault(false, false, 0, changed, classic));
	CHECK(!UpgradeDefault(true, false, 0, classic, classic));
	CHECK(!UpgradeDefault(true, false, kChoice, classic, classic));
}

void Shading()
{
	using namespace leaguepalette;
	Shades mixed;
	CHECK_EQ(mixed.Next(false), kEnemies[0]);
	CHECK_EQ(mixed.Next(true), kAllies[0]);
	CHECK_EQ(mixed.Next(true), kAllies[1]);
	CHECK_EQ(mixed.Next(false), kEnemies[1]);
	CHECK((kSelf & 255) > (kSelf >> 16));
	CHECK((kEnemies[0] >> 16) > (kEnemies[0] & 255));
	CHECK((kEnemies[1] & 255) > (kEnemies[1] >> 16));
	for (unsigned sides = 0; sides < 128; ++sides) {
		Shades shades;
		uint32_t colors[8] = {kSelf};
		for (int i = 1; i < 8; ++i) {
			const bool allied = (sides & (1u << (i - 1))) != 0;
			colors[i] = shades.Next(allied);
			const uint32_t rgb = colors[i];
			const unsigned green = (rgb >> 8) & 255;
			CHECK(allied == (green > (rgb >> 16) && green > (rgb & 255)));
			for (int j = 0; j < i; ++j) CHECK(Distinct(colors[i], colors[j]));
		}
	}
}

}

int main()
{
	Migration();
	Shading();
	return test::Summary("leaguepalette");
}
