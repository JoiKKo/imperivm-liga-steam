// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Imperivm Liga Steam contributors
// Part of Imperivm Liga Steam. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#pragma once
#include <cstdint>
#include <string>

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include "core/sha256.h"
#include "net/steamleague_board.h"

namespace steamleague_board {

// Season I at the 1.2.5 cutover. Rank and display name can change independently
// of a game. Bind everything else, including the board and submitting account.
inline std::string BaselineDigest(const SteamLeagueRow &row, bool team)
{
	std::string data = BoardName(team);
	data += "/" + std::to_string(row.id) + "/" + std::to_string(row.score);
	for (int32_t word : Encode(row)) data += "/" + std::to_string(word);
	return HashString(data);
}

struct BaselineEntry {
	int64_t match;
	const char *digest;
};

enum class Baseline { NewMatch, Unchanged, Altered };

inline constexpr BaselineEntry kSeasonOneBaseline[] = {
	{379615632423903LL, "3527f4250720d7c03d9fcf45b253505aa033d1455425f4e5775b2e3283f2c000"},
	{379634032191380LL, "fc0cd50cc2800f9b091ff30f8e8cbfa1e8384862bdb37d70147d5dfb920a3767"},
	{379646694963337LL, "15b8cdb3c8b3c67ce1edf9fbb8a83a5884c3014dba120b3944784e8953c38655"},
	{379646694963337LL, "3129748e5e5ac0d6eeb58a6321849d2efd69ef3ce7f88f0050160a4995b734cb"},
	{379647733953870LL, "50fa0f76a773df0ae795a06e488d67568bdcc30e980e18ce989ffbfc8475229f"},
	{379662269514594LL, "0d34c61a3f85bee06f55bfc6313ab4653e1dcda8d178e7f886d4e01f9d00df90"},
	{379662269514594LL, "4fde2eee286ceba5dbcc561334e14c740adbd77d90cbb559ace05b0eb0c20eb3"},
	{379662269514594LL, "964d41613f86c1a9c340fddd3436816aa4dc9da06c2c75d4a747eea06c65b190"},
	{379662269514594LL, "a2118148c96b7acfc65358197759355d9b6a1333d3e348ab03a13f96dc48b349"},
	{379668673241132LL, "96c0f9cbf1931ad679c59fc35c099d72a97aca4a26925482c33d6ac93bb540ca"},
	{379687021383588LL, "561895b1a585b2d4ac8d0300d3b0d353f51ac55de5743cbc8e1a3bfa3233c8ea"},
	{379687021383588LL, "cc7046cefeba1a5b6e6500b6c7ad804e067a44360497c621a82451c4dee035b6"},
	{379687852715893LL, "336f31a9f104b454b84900eba8fc3a16e6ba96e2674627c103e2423301f2736f"},
	{379687852715893LL, "6e3dc85a3126f535103eeca97cf5ecde8be0633187cd804bab70d7cf275f16ea"},
	{379693876676763LL, "5357eac974aa8a69d4979d2b8a406f9127be88dccb3088bdafcaf6dfb0b18c6a"},
	{379693876676763LL, "946bbdb039366b2ab361596b9dfe0861acae0c1415e212cb8ed6f7570e137e88"},
	{379698069703389LL, "60c46f19b0c6eab623c9202fbed5beaf1d0656c597dcc4881c100e3120b1a119"},
	{379698069703389LL, "a97889f603b24a47d2c3d711c84bc7f07ffcf7c2c1594787395cd82de0006549"},
};

template <size_t N>
inline Baseline CheckBaseline(const SteamLeagueRow &row, bool team, const BaselineEntry (&entries)[N])
{
	std::string digest;
	for (const auto &entry : entries) {
		if (entry.match != row.lastMatch) continue;
		if (digest.empty()) digest = BaselineDigest(row, team);
		if (digest == entry.digest) return Baseline::Unchanged;
	}
	return digest.empty() ? Baseline::NewMatch : Baseline::Altered;
}

}
