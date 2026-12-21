// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Imperivm Liga Steam contributors
// Part of Imperivm Resurrected. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#include "check.h"
#include "net/rejoinscores.h"

#include <array>

int main()
{
	alignas(8) std::array<char, layout::kGamePlayers + layout::kPlayerSize * layout::kPlayerCount> game{};
	alignas(8) std::array<char, layout::kSettingsEntries + layout::kSettingsEntrySize * layout::kSettingsEntryCount> settings{};
	using namespace rejoinscores;
	CHECK_EQ(Count(settings.data()), 0);
	CHECK_EQ(Reveal(settings.data(), game.data()), 0u);
	for (int i = 0; i < 6; ++i) {
		char *player = layout::PlayerAt(game.data(), i);
		At<int>(player, layout::kPlayerState) = i == 4 ? 3 : 1;
		At<unsigned>(player, layout::kPlayerColor) = 0x100u * (i + 1);
		At<char>(player, layout::kPlayerName + layout::kStringBuffer) = static_cast<char>('A' + i);
		At<unsigned>(player, layout::kPlayerName + layout::kStringSize) = 1;
	}
	At<int>(layout::PlayerAt(game.data(), 7), layout::kPlayerActive) = 1;
	At<int>(layout::PlayerAt(game.data(), 7), layout::kPlayerState) = 1;
	At<int>(layout::PlayerAt(game.data(), 7), layout::kPlayerControl) = layout::kControlNeutral;
	At<int>(layout::PlayerAt(game.data(), 14), layout::kPlayerActive) = 1;
	const auto players = game;
	for (unsigned existing = 0; existing < 64; ++existing) {
		for (int i = 0; i < 6; ++i)
			At<int>(layout::SettingsEntry(settings.data(), i), kListed) = (existing & (1u << i)) ? i + 2 : 0;
		const auto before = settings;
		const unsigned added = Reveal(settings.data(), game.data());
		CHECK_EQ(added, 63u ^ existing);
		CHECK_EQ(Count(settings.data()), 6);
		CHECK_EQ(Reveal(settings.data(), game.data()), 0u);
		Restore(settings.data(), added);
		CHECK(settings == before);
		CHECK(game == players);
	}
	At<int>(layout::PlayerAt(game.data(), 6), layout::kPlayerActive) = 1;
	for (int state : {-1, 0, 4}) {
		At<int>(layout::PlayerAt(game.data(), 6), layout::kPlayerState) = state;
		CHECK_EQ(Reveal(settings.data(), game.data()), 0u);
	}
	At<int>(layout::PlayerAt(game.data(), 6), layout::kPlayerState) = 2;
	At<int>(layout::PlayerAt(game.data(), 7), layout::kPlayerControl) = 4;
	CHECK_EQ(Reveal(settings.data(), game.data()), 64u);
	CHECK_EQ(Count(settings.data()), 7);
	return test::Summary("rejoinscores");
}
