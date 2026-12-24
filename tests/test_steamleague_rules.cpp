// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 THIONG
// Part of Imperivm Liga Steam. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#define NOMINMAX
#include "check.h"

#include <algorithm>
#include <cstdint>
#include <string>
#include <vector>

#include "core/json.h"
#include "core/league.h"
#include "core/leagueteam.h"
#include "net/roomspectators.h"
#include "net/steamleague_rules.h"

namespace {
using namespace steamleague;

constexpr int64_t kStarted = 1800000000123LL;
constexpr uint64_t kRoom = 109775241001234567ULL;
const std::string kA = "76561198000000001", kB = "76561198000000002", kC = "76561198000000003", kD = "76561198000000004";
const std::string kContent = "gameplay-1";

SteamQueueView Queue(bool team)
{
	SteamQueueView q;
	q.phase = SteamQueuePhase::Ready;
	q.matchId = 411111111111112LL;
	q.room = kRoom;
	q.acceptBy = kStarted - 30000;
	q.readyAt = kStarted - 40000;
	q.roomAt = kStarted - 35000;
	q.queue = team ? "2v2" : "1v1";
	for (const auto &id : {kA, kB, kC, kD}) {
		LeaguePlayerCard p;
		p.steamId = id;
		p.name = "Player " + id;
		p.host = id == kA;
		p.team = team ? (id == kA || id == kC ? 1 : 2) : 0;
		p.glory = 1000;
		p.accepted = true;
		p.wins = 7;
		p.losses = 3;
		q.players.push_back(p);
		if (!team && id == kB) break;
	}
	return q;
}

LeagueMatchTicket Playing(const SteamQueueView &q, const std::string &own = kA)
{
	auto t = Ticket(q, own, kContent);
	t.startedAt = kStarted;
	t.status = LeagueMatchStatus::Playing;
	return t;
}

LeagueReport Report(const LeagueMatchTicket &t)
{
	LeagueReport r;
	r.kind = LeagueMatchKind::Ranked;
	r.startedAt = kStarted;
	r.key = LeagueMatchKey(kRoom, r.startedAt);
	r.matchId = t.id;
	r.map = t.map;
	r.contentKey = t.contentKey;
	r.durationMs = 901000;
	std::vector<LeagueSeat> seats;
	for (const auto &p : t.players) {
		LeagueSeat s;
		s.index = static_cast<int>(seats.size()) + 1;
		s.steamId = steamqueue::Number(p.steamId);
		s.name = p.name;
		s.human = true;
		s.local = p.steamId == kA;
		s.civ = "civ" + std::to_string(s.index);
		s.team = p.team ? p.team : s.index;
		s.state = s.team == 1 ? 3 : 2;
		seats.push_back(s);
	}
	const auto verdict = LeagueResolve(seats, false, {true, true});
	r.players = LeagueReportPlayers(seats, verdict);
	r.endedBy = verdict.endedBy;
	return r;
}

void SpectatorRooms()
{
	using namespace roomspectators;
	CHECK_EQ(InitialChoice(0), 1);
	CHECK_EQ(Delay(InitialChoice(0)), 30);
	CHECK_EQ(InitialChoice(-1), 1);
	CHECK_EQ(InitialChoice(99), 1);
	CHECK_EQ(Delay(0), 0);
	CHECK_EQ(Delay(InitialChoice(2)), 60);
	CHECK_EQ(Delay(InitialChoice(3)), 120);
	CHECK_EQ(InitialChoice(4), 4);
	CHECK_EQ(Delay(4), 0);
	CHECK_EQ(Delay(InitialChoice(5)), 300);
	CHECK_EQ(Visibility("", 0, true), -1);
	CHECK_EQ(Visibility("0", 0, false), 0);
	CHECK_EQ(Visibility("1", 0, true), 1);
	CHECK_EQ(Visibility("1", 2, true), 2);
	CHECK_EQ(Visibility("2", 0, false), -1);
	CHECK_EQ(Visibility("2", 0, true), 0);
	CHECK_EQ(Visibility("2", 2, true), 2);

	OnlineLobby room;
	room.id = kRoom;
	CHECK(Listed(room));
	room.leagueTag = "tournament:123";
	CHECK(!Listed(room));
	room.playing = true;
	CHECK(!Listed(room));
	room.specLobby = kRoom + 1;
	CHECK(Listed(room));
	room.visibility = 2;
	room.leagueTag = "ranked:456";
	CHECK(!Listed(room));
	room.id = room.specLobby;
	room.visibility = 0;
	room.leagueTag.clear();
	room.specOnly = true;
	CHECK(Listed(room));
	room.playing = false;
	CHECK(!Listed(room));
}

void SeasonAndTickets()
{
	const auto s = Season();
	CHECK(s.active && s.number == 1 && s.name == "Steam");
	CHECK(LeagueSeasonHasQueue(s, "1v1") && LeagueSeasonHasQueue(s, "2v2"));
	CHECK(!s.maps.empty() && s.maps.size() == s.maps2v2.size());
	auto squad = Queue(true);
	squad.matchId = static_cast<int64_t>(s.maps2v2.size());
	for (const auto &map : s.maps2v2) {
		CHECK(map.type == "random" && map.size == "medium");
		for (const auto &player : squad.players) {
			const auto ticket = Ticket(squad, player.steamId, kContent);
			CHECK(ticket.players.size() == 4 && ticket.teams.size() == 2);
			CHECK(ticket.map.name == map.name && ticket.map.size == "medium");
		}
		++squad.matchId;
	}
	CHECK(s.settings.cheats == 0 && s.settings.preset == "competitive");
	CHECK_EQ(s.settings.specDelay, 120);
	CHECK(s.settings.gameType == "[cm] competitive conquest");
	for (bool team : {false, true}) {
		auto q = Queue(team);
		const auto t = Ticket(q, kA, kContent);
		CHECK(t.id == q.matchId && t.host == kA && LeagueTicketLobby(t) == kRoom);
		CHECK(t.status == LeagueMatchStatus::Ready && t.players.size() == q.players.size());
		CHECK(t.settings.gameType == kConquest);
		CHECK_EQ(t.settings.specDelay, 120);
		CHECK(t.roomDueAt == q.readyAt + 90000 && t.startBy == q.roomAt + 60000);
		CHECK(t.opponent.steamId == kB && t.opponent.standing);
		CHECK(t.mySide == (team ? 1 : 0));
		CHECK(t.teams.size() == (team ? 2u : 0u));
		CHECK(!t.map.name.empty() && t.map.size == "medium");
		const auto other = Ticket(q, kB, kContent);
		CHECK(other.map.name == t.map.name && other.opponent.steamId == kA);
		CHECK(other.mySide == (team ? 2 : 0));
		q.phase = SteamQueuePhase::Found;
		q.readyAt = q.roomAt = q.room = 0;
		const auto offer = Ticket(q, kA, kContent);
		CHECK(offer.status == LeagueMatchStatus::Accepting && offer.acceptBy == q.acceptBy);
		CHECK(offer.map.name == t.map.name && offer.map.size == t.map.size);
		CHECK(offer.lobby.empty() && !offer.startBy && !offer.roomDueAt);
		q.phase = SteamQueuePhase::Accepted;
		CHECK(Ticket(q, kA, kContent).status == LeagueMatchStatus::Accepting);
	}
}

void SteamRequiresCompetitiveConquest()
{
	CHECK(IsConquest("[CM] COMPETITIVE CONQUEST"));
	CHECK(IsConquest("2 [CM] COMPETITIVE CONQUEST.VS"));
	CHECK(IsConquest("2 [cm] competitive conquest"));
	CHECK(!IsConquest("1 Elimination"));
	CHECK(!IsConquest("3 [CM] COMPETITIVE TEMPO.VS"));
	CHECK(!IsConquest("2 [CM] COMPETITIVE CONQUEST.VS.bak"));
	CHECK(!IsConquest("Competitive"));
	CHECK(!IsConquest(""));

	const std::vector<std::string> labels = {"Elimination", "Competitivo", "Competitivo Tempo"};
	const std::string mode = "2 [cm] competitive conquest";
	const auto wrong = ConquestItem(labels, {}, "Competitivo", 0, "1 elimination");
	CHECK(wrong.item == 1 && !wrong.held);
	CHECK(!ConquestItem(labels, {}, "Competitivo", 1, "1 elimination").held);
	CHECK(!ConquestItem(labels, {}, "Competitivo", 0, mode).held);
	CHECK(!ConquestItem(labels, {}, "Competitivo", 1, "").held);
	CHECK(ConquestItem(labels, {}, "Competitivo", 1, mode).held);
	CHECK(ConquestItem({"Competitive Tempo", "Elimination", "Competitive"}, {}, "Competitive", 2, mode).held);
	CHECK(ConquestItem({"[CM] COMPETITIVE CONQUEST"}, {}, "", 0, mode).held);
	CHECK(ConquestItem({"Elimination", "Competitivo Tempo"}, {}, "Competitivo", 0, mode).item == -1);
	CHECK(ConquestItem(labels, {0, 1, 0}, "Competitivo", 1, mode).item == -1);
	CHECK(ConquestItem({"Competitivo", "Competitivo"}, {}, "Competitivo", 0, mode).item == -1);
	CHECK(!ConquestItem({}, {}, "", -1, mode).held);
}

void InvalidOffers()
{
	const auto q = Queue(false);
	CHECK(!Ticket(q, kC, kContent).id);
	auto invalid = [&](auto change) {
		auto bad = q;
		change(bad);
		CHECK(!Ticket(bad, kA, kContent).id);
	};
	invalid([](auto &v) { v.phase = SteamQueuePhase::Searching; });
	invalid([](auto &v) { v.matchId = 0; });
	invalid([](auto &v) { v.matchId = 1000000000000000LL; });
	invalid([](auto &v) { v.queue = "duel"; });
	invalid([](auto &v) { v.queue = "2v2"; });
	invalid([](auto &v) { v.players[0].host = false; });
	invalid([](auto &v) { v.players[1].host = true; });
	invalid([](auto &v) { v.players[1].steamId = kA; });
	invalid([](auto &v) { v.players[1].steamId = "2xx"; });
	invalid([](auto &v) { v.players[1].wins = -1; });
	invalid([](auto &v) { v.players[1].glory = 1000001; });
	invalid([](auto &v) { v.players[1].team = 2; });
	auto uneven = Queue(true);
	uneven.players[1].team = 1;
	CHECK(!Ticket(uneven, kA, kContent).id);
}

void DuelRatings()
{
	auto q = Queue(false);
	auto t = Playing(q);
	auto r = Report(t);
	CHECK(r.endedBy == "victory" && r.players.size() == 2);
	const auto win = Score(t, r, kA), loss = Score(Playing(q, kB), r, kB);
	CHECK(win.present && win.delta == 16 && win.gloryBefore == 1000 && win.gloryAfter == 1016);
	CHECK(loss.present && loss.delta == -16 && loss.gloryAfter == 984);
	CHECK(loss.demoted && !loss.promoted && loss.divisionBefore == 2 && loss.divisionAfter == 3);
	r.endedBy = "surrender";
	std::reverse(r.players.begin(), r.players.end());
	CHECK(Score(t, r, kA).delta == 16);
	q.players[0].glory = 890;
	q.players[1].glory = 1290;
	t = Playing(q);
	const auto upset = Score(t, r, kA);
	CHECK(upset.delta == 29 && upset.promoted && !upset.demoted);
	CHECK(upset.tierBefore == LeagueTier::Signifer && upset.tierAfter == LeagueTier::Centurion);
	CHECK(Score(Playing(q, kB), r, kB).delta == -29);
	for (int edge : {0, 1000000}) {
		q.players[0].glory = q.players[1].glory = edge;
		const auto &id = edge ? kA : kB;
		const auto clamped = Score(Playing(q, id), r, id);
		CHECK(clamped.present && clamped.delta == 0 && clamped.gloryAfter == edge);
	}
}

void TeamRatings()
{
	auto q = Queue(true);
	q.players[0].glory = 800;
	q.players[2].glory = 1200;
	const auto t = Playing(q);
	auto r = Report(t);
	CHECK(r.players.size() == 4);
	for (const auto &p : q.players) {
		const auto score = Score(Playing(q, p.steamId), r, p.steamId);
		CHECK(score.present && score.gloryBefore == p.glory);
		CHECK(score.delta == (p.team == 1 ? 16 : -16));
	}
	r.players[2].result = "left";
	r.players[2].leftAtMs = 200000;
	CHECK(Score(t, r, kA).delta == 16);
	CHECK(Score(Playing(q, kC), r, kC).delta == -16);
	r.endedBy = "opponent_left";
	r.players[1].result = r.players[3].result = "left";
	CHECK(Score(t, r, kA).delta == 16);
}

void RejectUnrelatedOrInconsistentResults()
{
	const auto t = Playing(Queue(true));
	const auto r = Report(t);
	CHECK(!Score(t, r, "19").present);
	CHECK(!Score(Ticket(Queue(true), kA, kContent), r, kA).present);
	auto invalid = [&](auto change) {
		auto bad = r;
		change(bad);
		CHECK(!Score(t, bad, kA).present);
	};
	invalid([](auto &v) { ++v.matchId; });
	invalid([](auto &v) { v.kind = LeagueMatchKind::Normal; });
	invalid([](auto &v) { v.contentKey = "other"; });
	invalid([](auto &v) { v.key = LeagueMatchKey(kRoom + 1, kStarted); });
	invalid([](auto &v) { ++v.startedAt; });
	invalid([](auto &v) {
		v.startedAt = 0;
		v.key = LeagueMatchKey(kRoom, v.startedAt);
	});
	invalid([](auto &v) { v.endedBy = "disconnect"; });
	invalid([](auto &v) { v.endedBy = "desync"; });
	invalid([](auto &v) { v.players.pop_back(); });
	invalid([](auto &v) { v.players[1].steamId = "17"; });
	invalid([](auto &v) { v.players[1].steamId = kD; });
	invalid([](auto &v) { v.players[0].team = 2; });
	invalid([](auto &v) { v.players[0].result = "draw"; });
	invalid([](auto &v) { v.players[1].result = "win"; });
	invalid([](auto &v) { v.players[2].result = "loss"; });
	invalid([](auto &v) { for (auto &p : v.players) p.result = "loss"; });
}

void RejoinAndHistory()
{
	for (bool team : {false, true}) {
		const auto t = Playing(Queue(team));
		const auto r = Report(t);
		Json saved;
		CHECK(Json::Parse(SaveTicket(t).Dump(), saved));
		const auto rejoin = RestoreTicket(saved, kA, kContent);
		CHECK(rejoin.status == LeagueMatchStatus::Playing && rejoin.startedAt == kStarted);
		CHECK(rejoin.id == t.id && rejoin.host == t.host && rejoin.lobby == t.lobby && rejoin.queue == t.queue);
		CHECK(rejoin.map.name == t.map.name && rejoin.mySide == t.mySide);
		CHECK(rejoin.map.size == "medium");
		CHECK(rejoin.settings.gameType == kConquest);
		CHECK_EQ(rejoin.settings.specDelay, 120);
		CHECK(rejoin.opponent.wins == 7 && rejoin.opponent.losses == 3);
		CHECK(Score(rejoin, r, kA).delta == 16);
		CHECK(!RestoreTicket(saved, "17", kContent).id);
		CHECK(!RestoreTicket(saved, kA, "other").id);
		Json broken = saved;
		broken.Set("started", Json::MakeNumber(0));
		CHECK(!RestoreTicket(broken, kA, kContent).id);
		broken = saved;
		broken.Set("lobby", Json::MakeString("123x"));
		CHECK(!RestoreTicket(broken, kA, kContent).id);
		broken = saved;
		broken.Set("players", Json::MakeArray());
		CHECK(!RestoreTicket(broken, kA, kContent).id);

		const int64_t at = kStarted + r.durationMs;
		Json entry = HistoryEntry(rejoin, r, kA, at);
		LeagueHistoryGame game;
		CHECK(LeagueParseHistoryGame(entry, game));
		CHECK(game.id == t.id && game.playedAt == at && game.durationMs == r.durationMs);
		CHECK(game.map.name == t.map.name && game.endedBy == r.endedBy);
		CHECK(game.myCiv == "civ1" && game.opponentCiv == "civ2" && game.opponent.steamId == kB);
		CHECK(game.partner.steamId == (team ? kC : std::string()));
		CHECK(game.opponents.size() == (team ? 2u : 1u));
		if (team) {
			CHECK(game.opponentCivs == std::vector<std::string>({"civ2", "civ4"}));
			const auto *partner = entry.Get("partner");
			CHECK(partner && partner->GetString("steamId") == kC && partner->GetString("civ") == "civ3");
		}
		else CHECK(!entry.Get("partner"));
	}
}
}

int main()
{
	SpectatorRooms();
	SeasonAndTickets();
	SteamRequiresCompetitiveConquest();
	InvalidOffers();
	DuelRatings();
	TeamRatings();
	RejectUnrelatedOrInconsistentResults();
	RejoinAndHistory();
	return test::Summary("steamleague_rules");
}
