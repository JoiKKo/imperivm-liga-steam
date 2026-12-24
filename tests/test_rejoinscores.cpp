// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Imperivm Liga Steam contributors
// Part of Imperivm Liga Steam. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#include "check.h"
#include "net/rejoinscores.h"

#include <array>
#include <string>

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
	// Two identical short names use distinct inline buffers. Long names
	// point outside the player, as they do in the game's string type.
	auto first = layout::PlayerAt(game.data(), 0);
	auto second = layout::PlayerAt(game.data(), 1);
	At<char>(second, layout::kPlayerName + layout::kStringBuffer) = 'A';
	const std::string longName = "A very long player name";
	auto last = layout::PlayerAt(game.data(), 7);
	At<unsigned>(last, layout::kPlayerName + layout::kStringCapacity) = 31;
	At<unsigned>(last, layout::kPlayerName + layout::kStringSize) = static_cast<unsigned>(longName.size());
	At<const char *>(last, layout::kPlayerName + layout::kStringBuffer) = longName.c_str();
	const auto original = game;
	CHECK_EQ(std::string(layout::PlayerName(first)), std::string(layout::PlayerName(second)));
	CHECK(!DepartedName(nullptr, layout::PlayerName(first), 1));
	CHECK(!DepartedName(game.data(), nullptr, 1));
	CHECK(!DepartedName(game.data(), "A", 255));
	CHECK(!DepartedName(game.data(), layout::PlayerName(first), 2));
	CHECK(DepartedName(game.data(), layout::PlayerName(second), 2));
	CHECK(DepartedName(game.data(), longName.c_str(), 128));
	for (unsigned absent = 0; absent < 256; ++absent) {
		for (int i = 0; i < 8; ++i) {
			const char *name = layout::PlayerName(layout::PlayerAt(game.data(), i));
			CHECK_EQ(DepartedName(game.data(), name, absent), (absent & (1u << i)) != 0);
		}
	}
	CHECK(original == game);
	return test::Summary("rejoinscores");
}
