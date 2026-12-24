// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Imperivm Liga Steam contributors
// Part of Imperivm Liga Steam. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#include "check.h"
#include "net/turnvictory.h"

namespace {
void Seats(unsigned local, unsigned rival)
{
	alignas(void *) char game[layout::kGamePlayers + layout::kPlayerSize * layout::kPlayerCount] = {};
	alignas(void *) char settings[layout::kSettingsEntries + layout::kSettingsEntrySize * layout::kSettingsEntryCount] = {};
	const auto us = layout::PlayerAt(game, local), them = layout::PlayerAt(game, rival);
	At<char *>(game, layout::kGameLocalPlayer) = us;
	At<unsigned>(us, layout::kPlayerId) = local;
	At<unsigned>(them, layout::kPlayerId) = rival;
	At<int>(us, layout::kPlayerState) = At<int>(them, layout::kPlayerState) = layout::kStatePlaying;
	const auto duel = [&] { return turns::IsPlayingDuel(game, settings, local, rival); };
	CHECK(duel());
	CHECK(!turns::IsPlayingDuel(nullptr, settings, local, rival));
	CHECK(!turns::IsPlayingDuel(game, nullptr, local, rival));
	CHECK(!turns::IsPlayingDuel(game, settings, local, local));
	CHECK(!turns::IsPlayingDuel(game, settings, rival, local));
	CHECK(!turns::IsPlayingDuel(game, settings, local, layout::kSettingsEntryCount));
	CHECK(!turns::IsPlayingDuel(game, settings, layout::kSettingsEntryCount, rival));

	for (unsigned seat : {local, rival}) {
		auto player = layout::PlayerAt(game, seat);
		At<unsigned>(player, layout::kPlayerId) = layout::kPlayerCount;
		CHECK(!duel());
		At<unsigned>(player, layout::kPlayerId) = seat;
		for (int state : {0, 2, 3}) {
			At<int>(player, layout::kPlayerState) = state;
			CHECK(!duel());
		}
		At<int>(player, layout::kPlayerState) = layout::kStatePlaying;
		At<int>(player, layout::kPlayerControl) = layout::kControlNeutral;
		CHECK(!duel());
		At<int>(player, layout::kPlayerControl) = 0;
		At<void *>(player, layout::kPlayerAi) = game;
		CHECK(!duel());
		At<void *>(player, layout::kPlayerAi) = nullptr;
		auto &type = At<int>(layout::SettingsEntry(settings, seat), layout::kEntryType);
		type = layout::kEntryTypeAi;
		CHECK(!duel());
		type = 0;
	}
	At<unsigned char>(settings, layout::kSettingsTeams + local) = 1;
	At<unsigned char>(settings, layout::kSettingsTeams + rival) = 1;
	CHECK(!duel());
	At<unsigned char>(settings, layout::kSettingsTeams + rival) = 2;
	CHECK(duel());
	At<unsigned char>(us, layout::kPlayerDiplomacy + rival * 4) = 1;
	CHECK(duel());
	At<unsigned char>(them, layout::kPlayerDiplomacy + local * 4) = 1;
	CHECK(!duel());
	At<unsigned char>(us, layout::kPlayerDiplomacy + rival * 4) = 0;
	CHECK(duel());

	unsigned third = 0;
	while (third == local || third == rival) ++third;
	auto other = layout::PlayerAt(game, third);
	At<int>(other, layout::kPlayerState) = layout::kStatePlaying;
	CHECK(!duel());
	At<int>(layout::SettingsEntry(settings, third), layout::kEntryType) = layout::kEntryTypeAi;
	CHECK(!duel());
	At<int>(other, layout::kPlayerState) = 2;
	CHECK(!duel());
	At<int>(other, layout::kPlayerState) = 0;
	At<int>(other, layout::kPlayerActive) = 1;
	CHECK(!duel());
	At<int>(other, layout::kPlayerControl) = layout::kControlNeutral;
	CHECK(duel());
	At<int>(other, layout::kPlayerControl) = 4;
	CHECK(duel());
	At<int>(layout::PlayerAt(game, layout::kFirstIndependent), layout::kPlayerState) = layout::kStatePlaying;
	CHECK(duel());
}

unsigned Count(unsigned mask)
{
	unsigned count = 0;
	for (unsigned i = 0; i < layout::kSettingsEntryCount; ++i) count += (mask >> i) & 1;
	return count;
}

unsigned First(unsigned mask)
{
	for (unsigned i = 0; i < layout::kSettingsEntryCount; ++i) if (mask & (1u << i)) return i;
	return layout::kSettingsEntryCount;
}

void Teams(unsigned humans, unsigned side)
{
	using namespace turns;
	constexpr unsigned none = layout::kSettingsEntryCount;
	alignas(void *) char game[layout::kGamePlayers + layout::kPlayerSize * layout::kPlayerCount] = {};
	alignas(void *) char settings[layout::kSettingsEntries + layout::kSettingsEntrySize * layout::kSettingsEntryCount] = {};
	const unsigned other = humans ^ side;
	for (unsigned i = 0; i < none; ++i) {
		if (!(humans & (1u << i))) continue;
		auto player = layout::PlayerAt(game, i);
		At<unsigned>(player, layout::kPlayerId) = i;
		At<int>(player, layout::kPlayerState) = layout::kStatePlaying;
		At<unsigned char>(settings, layout::kSettingsTeams + i) = (side & (1u << i)) ? 2 : 8;
	}
	const auto a = First(side), b = First(other);
	const auto first = layout::PlayerAt(game, a), rival = layout::PlayerAt(game, b);
	At<char *>(game, layout::kGameLocalPlayer) = first;
	CHECK_EQ(PlayingTeam(game, settings, humans), side);
	At<char *>(game, layout::kGameLocalPlayer) = rival;
	CHECK_EQ(PlayingTeam(game, settings, humans), side);
	CHECK_EQ(StandingPlayers(game, humans), humans);
	CHECK_EQ(WinningTeamSeat(humans, side, humans, humans, 0), none);
	CHECK_EQ(WinningTeamSeat(humans, side, humans, side, other), none);
	CHECK_EQ(WinningTeamSeat(humans, side, humans, side, 1u << b), none);
	CHECK_EQ(WinningTeamSeat(humans, side, humans, side, 0), a);
	CHECK_EQ(WinningTeamSeat(humans, side, humans, other, 0), b);
	CHECK_EQ(WinningTeamSeat(humans, side, humans, 0, side), none);
	CHECK_EQ(WinningTeamSeat(humans, side, 0, humans, 0), none);
	CHECK_EQ(WinningTeamSeat(humans, side, side, humans, 0), a);
	CHECK_EQ(WinningTeamSeat(humans, side, other, humans, 0), b);
	const auto survivors = side & ~(1u << a);
	CHECK_EQ(WinningTeamSeat(humans, side, humans, survivors, 1u << a), First(survivors));
	CHECK_EQ(WinningTeamSeat(humans, side, side, humans & ~(1u << a), 0), First(survivors));
	CHECK_EQ(WinningTeamSeat(humans, side, humans, 1u << a, 0), a);
	CHECK_EQ(WinningTeamSeat(humans, side, humans, 1u << b, 0), b);
	// Any distribution of connected, pending and timed-out seats, with
	// the same first surviving winner on every peer.
	for (unsigned live = humans; live; live = (live - 1) & humans) {
		const bool decided = !(live & side) || !(live & other);
		CHECK_EQ(WinningTeamSeat(humans, side, live, humans, 0), decided ? First(live) : none);
		for (unsigned online = live; online; online = (online - 1) & live) {
			const unsigned pending = live ^ online;
			CHECK_EQ(WinningTeamSeat(humans, side, humans, online, pending), decided ? First(online) : none);
		}
	}

	// A defeated observer on the losing side must apply the same victory.
	At<int>(rival, layout::kPlayerState) = 2;
	CHECK_EQ(PlayingTeam(game, settings, humans), 0u);
	CHECK_EQ(StandingPlayers(game, humans), humans & ~(1u << b));
	CHECK_EQ(WinningTeamSeat(humans, side, StandingPlayers(game, humans), side | (1u << b), 0), a);
	CHECK(CanWinTeam(game, settings, a));
	CHECK(!CanWinTeam(game, settings, b));
	CHECK(!CanWinByDeparture(game, settings, a));
	At<int>(rival, layout::kPlayerState) = 3;
	CHECK_EQ(StandingPlayers(game, humans), 0u);
	CHECK(!CanWinTeam(game, settings, a));
	At<int>(rival, layout::kPlayerState) = layout::kStatePlaying;
	At<void *>(first, layout::kPlayerAi) = game;
	CHECK_EQ(PlayingTeam(game, settings, humans), 0u);
	At<void *>(first, layout::kPlayerAi) = nullptr;
	At<int>(layout::PlayerAt(game, none), layout::kPlayerState) = layout::kStatePlaying;
	CHECK_EQ(PlayingTeam(game, settings, humans), 0u);
	At<int>(layout::PlayerAt(game, none), layout::kPlayerControl) = layout::kControlNeutral;
	CHECK_EQ(PlayingTeam(game, settings, humans), side);
	At<unsigned char>(settings, layout::kSettingsTeams + a) = 8;
	CHECK_EQ(PlayingTeam(game, settings, humans), 0u);
	At<unsigned char>(settings, layout::kSettingsTeams + a) = 4;
	CHECK_EQ(PlayingTeam(game, settings, humans), 0u);

	for (unsigned i = 0; i < none; ++i) At<unsigned char>(settings, layout::kSettingsTeams + i) = 0;
	CHECK_EQ(PlayingTeam(game, settings, humans), 0u);
	for (unsigned i = 0; i < none; ++i) {
		const unsigned allies = (side & (1u << i)) ? side : other;
		for (unsigned j = 0; j < none; ++j) {
			if (allies & (1u << j)) At<unsigned>(layout::PlayerAt(game, i), layout::kPlayerDiplomacy + j * 4) = diplomacy::kAllianceFlags;
		}
	}
	CHECK_EQ(PlayingTeam(game, settings, humans), side);
	At<unsigned>(first, layout::kPlayerDiplomacy + b * 4) = diplomacy::kCeasefire;
	CHECK_EQ(PlayingTeam(game, settings, humans), side);
	At<unsigned>(rival, layout::kPlayerDiplomacy + a * 4) = diplomacy::kCeasefire;
	CHECK_EQ(PlayingTeam(game, settings, humans), 0u);
}

void TeamLayouts()
{
	CHECK(!turns::BalancedTeams(0x10f, 3));
	CHECK(!turns::BalancedTeams(15, 17));
	CHECK_EQ(turns::WinningTeamSeat(15, 1, 15, 1, 0), 8u);
	unsigned layouts = 0;
	for (unsigned humans = 1; humans <= 255; ++humans) {
		for (unsigned side = humans; side; side = (side - 1) & humans) {
			const bool balanced = Count(side) >= 2 && Count(side) == Count(humans ^ side);
			CHECK_EQ(turns::BalancedTeams(humans, side), balanced);
			if (!balanced || First(side) != First(humans)) continue;
			Teams(humans, side);
			++layouts;
		}
	}
	CHECK_EQ(layouts, 525u);
}
}

int main()
{
	TeamLayouts();
	for (unsigned a = 0; a < layout::kSettingsEntryCount; ++a) {
		for (unsigned b = 0; b < layout::kSettingsEntryCount; ++b) {
			if (a != b) Seats(a, b);
		}
	}
	return test::Summary("turnvictory");
}
