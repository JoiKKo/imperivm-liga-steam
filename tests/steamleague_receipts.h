// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 THIONG
// Part of Imperivm Liga Steam. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#pragma once
#include "check.h"
#include "net/steamleague_board.h"

inline void TestSteamReceipts()
{
	using namespace steamleague_board;
	static_assert(PriorLimit(false) == 13 && PriorLimit(true) == 5);
	for (bool team : {false, true}) {
		SteamLeagueRow src{kIndividual | 23, "Me", 1000, 7, 7, 1, 200};
		src.lastOpponents[0] = kIndividual | 47;
		src.lastGame.known = src.lastGame.won = true;
		src.lastGame.myCiv = "Gaul";
		src.lastGame.durationMs = 458102;
		if (team) {
			src.lastOpponents[1] = kIndividual | 48;
			src.lastGame.partnerId = kIndividual | 49;
			src.lastGame.partnerCiv = "Egypt";
		}
		const int base = team ? kTeamCount : kDuelCount;
		const auto legacy = Encode(src);
		CHECK(DetailCount(src, team) == base);
		LeagueMatchEntry entry;
		entry.opponents[0] = kIndividual | 0xffffffffu;
		if (team) {
			entry.opponents[1] = kIndividual | 0x80000000u;
			entry.game.partnerId = kIndividual | 0xfffffffeu;
		}
		for (int i = 0; i <= PriorLimit(team); ++i) {
			entry.matchId = 999999999999999LL - i;
			entry.game.known = i != 2;
			entry.game.won = i % 2 == 1;
			entry.game.map = "tournament";
			entry.game.endedBy = "opponent_left";
			AppendPrior(src, entry, team);
			AppendPrior(src, entry, team);
		}
		CHECK(static_cast<int>(src.prior.size()) == PriorLimit(team));
		const int count = DetailCount(src, team);
		CHECK(count == (team ? 63 : 64));
		auto d = Encode(src);
		for (int i = 0; i < base; ++i) CHECK(d[i] == legacy[i]);
		SteamLeagueRow row{src.id};
		CHECK(Decode(row, d, count, team));
		CHECK(row.lastMatch == src.lastMatch && row.lastOpponents == src.lastOpponents);
		CHECK(row.lastGame.known && row.lastGame.won && row.lastGame.myCiv == "Gaul");
		CHECK(row.lastGame.durationMs == src.lastGame.durationMs && row.lastGame.partnerCiv == src.lastGame.partnerCiv);
		CHECK(row.prior.size() == src.prior.size());
		for (size_t i = 0; i < row.prior.size() && i < src.prior.size(); ++i) {
			const auto &a = row.prior[i], &b = src.prior[i];
			CHECK(a.matchId == b.matchId && a.opponents == b.opponents && a.game.partnerId == b.game.partnerId);
			CHECK(a.game.won == b.game.won && a.game.known == b.game.known);
			CHECK(a.game.map == b.game.map && a.game.endedBy == b.game.endedBy);
		}
		CHECK(Encode(row) == d);
		CHECK(Decode(row, legacy, base, team) && row.lastGame.known && row.prior.empty());
		CHECK(Decode(row, d, count - 1, team) && row.lastGame.known && row.prior.empty());
		d[base] |= 0xff;
		CHECK(Decode(row, d, count, team) && row.lastGame.known && row.prior.empty());
		d = Encode(src);
		d[base] ^= 0x100;
		CHECK(Decode(row, d, count, team) && row.prior.empty());
		d = Encode(src);
		d[base + 2] |= 3 << 18;
		CHECK(Decode(row, d, count, team) && row.prior.size() + 1 == src.prior.size());
		d = Encode(src);
		d[base + 3] = static_cast<int32_t>(row.id);
		CHECK(Decode(row, d, count, team) && row.prior.size() + 1 == src.prior.size());
		d[1] = 1;
		d[2] = 0;
		CHECK(Decode(row, d, count, team) && row.prior.empty());

		src.prior.clear();
		src.wins = src.losses = 1;
		entry.matchId = src.lastMatch;
		entry.game.known = true;
		entry.game.won = false;
		AppendPrior(src, entry, team);
		entry.matchId = 1000000000000000LL;
		AppendPrior(src, entry, team);
		entry.matchId = 123;
		entry.game.won = true;
		AppendPrior(src, entry, team);
		entry.game.won = false;
		entry.game.partnerId = entry.opponents[0];
		AppendPrior(src, entry, team);
		CHECK(src.prior.empty() && DetailCount(src, team) == base);
		entry.game.partnerId = 0;
		entry.game.known = false;
		AppendPrior(src, entry, team);
		entry.matchId = 124;
		AppendPrior(src, entry, team);
		CHECK(src.prior.size() == 1);
		CHECK(Decode(row, Encode(src), DetailCount(src, team), team));
		CHECK(row.prior.size() == 1 && !row.prior[0].game.known && !row.prior[0].game.partnerId);
	}
}
