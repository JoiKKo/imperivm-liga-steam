// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 THIONG
// Part of Imperivm Liga Steam. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#define NOMINMAX
#include <windows.h>
#include "check.h"
#include <cstdint>
#include <string>
#include <utility>
#include <vector>
#include "mods/mods.h"
#include "game/gametypes.h"
#include "net/leagueclient.h"
#include "net/leagueclient_internal.h"
#include "net/steamleague_board.h"
#include "net/steamleague_queue.h"
#include "net/steamnet.h"

namespace {
constexpr uint64_t kMe = 76561198000000001ULL, kRoom = 109775241001234567ULL;
uint64_t user = kMe;
int64_t tick = 100000, wallShift = 0;
bool team = false, started = false;
std::string path, content = "test-content";
SteamQueueView queue;
SteamLeagueBoardView boards[2];
SteamLeagueRow uploaded;
int uploads = 0;
bool mounted = true, conquest = true;
std::string modId = "community-mod";
}

ModProfile ModsMountedProfile()
{
	ModProfile profile;
	profile.name = "Community Mod";
	if (mounted) profile.mods.push_back("Custom Folder");
	return profile;
}

std::vector<ModInfo> ModsSummaries()
{
	ModInfo m;
	m.id = modId;
	m.folder = "custom folder";
	m.gameplay = true;
	return {m};
}

std::vector<GameTypeChoice> GameTypesOfContent()
{
	std::vector<GameTypeChoice> types = {{"Elimination"}, {"[CM] COMPETITIVE TEMPO"}};
	if (conquest) types.push_back({"[CM] COMPETITIVE CONQUEST"});
	return types;
}

namespace leagueclient_impl {
std::string SteamLeagueFile(const std::string &own) { return path + "-" + own; }
std::string OwnId() { return std::to_string(user); }
std::string LangCode() { return "es"; }
int64_t TickMs() { return tick; }
int64_t NowMs() { return 1800000000000LL + tick + wallShift; }
}

uint64_t SteamOwnId() { return user; }
std::string SteamOnlinePlayerName() { return "Test"; }
std::string SteamOwnGameplayKey() { return content; }
SteamLeagueBoardView SteamLeagueBoardState(bool t) { return boards[t]; }
void SteamLeagueBoardRefresh(bool, bool) {}
void SteamLeagueBoardPage(bool, int, int, bool, bool) {}
bool SteamLeagueBoardUpload(bool t, const SteamLeagueRow &r)
{
	++uploads;
	uploaded = r;
	boards[t].uploading = true;
	return true;
}

SteamQueueView SteamQueueState() { return queue; }
void SteamQueueAnswer(bool accept) { if (accept) queue.phase = SteamQueuePhase::Accepted; }
void SteamQueueReady(bool ready) { queue.players[0].ready = ready; }
void SteamQueueRoom(uint64_t lobby) { queue.room = lobby; }
void SteamQueueLeave(bool playing)
{
	queue = {};
	started = playing;
}

void SteamQueueJoin(const std::string &mode, int glory, int wins, int losses)
{
	queue = {};
	queue.phase = SteamQueuePhase::Searching;
	queue.queue = mode;
	queue.since = leagueclient_impl::NowMs();
	queue.clockBase = queue.since - tick;
	for (int i = 0; i < (team ? 4 : 2); ++i) {
		LeaguePlayerCard p;
		p.host = !i;
		p.steamId = std::to_string(user + i);
		p.team = team ? 1 + i % 2 : 0;
		p.glory = glory;
		p.wins = wins;
		p.losses = losses;
		p.name = "Name" + std::to_string(i);
		queue.players.push_back(p);
	}
}

namespace {
using namespace leagueclient_impl;

LeagueRankedView Frame()
{
	tick += 200;
	RankedTick();
	return LeagueRankedState();
}

LeagueReport Play(int64_t id)
{
	LeagueQueueJoin();
	CHECK(Frame().phase == LeagueRankedPhase::Searching);
	queue.phase = SteamQueuePhase::Found;
	queue.matchId = id;
	queue.acceptBy = NowMs() + 30000;
	auto v = Frame();
	CHECK(v.phase == LeagueRankedPhase::Found && v.ticketLoaded && v.matchId == id);
	const int64_t first = LeagueServerNowMs();
	wallShift = 1700;
	Frame();
	CHECK(LeagueServerNowMs() == first + 200);
	CHECK(LeagueServerClockOffsetMs() == -1700);
	wallShift = 0;
	CHECK(LeagueServerNowMs() == first + 200);
	CHECK(LeagueCountdownSeconds(v.found.acceptBy, LeagueServerNowMs()) == 30);
	CHECK(v.opponent.hidden && v.opponent.steamId.empty() && v.me.steamId == OwnId());
	LeagueMatchAnswer(true);
	CHECK(Frame().phase == LeagueRankedPhase::Accepted);
	queue.phase = SteamQueuePhase::Ready;
	queue.readyAt = NowMs();
	v = Frame();
	CHECK(v.phase == LeagueRankedPhase::Ready && v.host && !v.opponent.hidden && v.opponent.name == "Name1");
	LeagueRankedRoomOpened(kRoom);
	LeagueRankedReady(true);
	v = Frame();
	CHECK(v.roomRegistered && v.me.ready && LeagueTicketLobby(v.ticket) == kRoom);
	RankedGameStarted(id);
	v = Frame();
	CHECK(started && v.phase == LeagueRankedPhase::Playing && v.startedHere && v.ticket.startedAt);
	LeagueReport report;
	report.matchId = id;
	report.kind = LeagueMatchKind::Ranked;
	report.contentKey = SteamOwnGameplayKey();
	report.startedAt = v.ticket.startedAt;
	report.key = LeagueMatchKey(kRoom, report.startedAt);
	report.endedBy = "victory";
	for (const auto &card : v.ticket.players) {
		LeagueReportPlayer p;
		p.team = card.team;
		p.steamId = card.steamId;
		p.result = p.steamId == OwnId() || p.team == 1 ? "win" : "loss";
		report.players.push_back(p);
	}
	return report;
}

void Fresh(bool pairs)
{
	user += 2;
	team = pairs;
	started = false;
	queue = {};
	uploads = 0;
	uploaded = {};
	content = "test-content";
	for (auto &b : boards) {
		b = {};
		b.me.id = user;
		b.loaded = true;
	}
	Frame();
	LeagueRankedSelectQueue(team ? "2v2" : "1v1");
	CHECK(Frame().boardLoaded);
}

LeagueRankedView Restart(int64_t elapsed)
{
	// Each Frame advances the mock clock by 200 ms.
	user++;
	Frame();
	user--;
	tick += elapsed - 400;
	return Frame();
}

void Drop(const LeagueReport &game)
{
	auto report = game;
	report.endedBy = "disconnect";
	RankedGameReported(report, OwnId(), {}, false);
}

void ExpiredAfterRestart(bool pairs, bool abrupt, int64_t elapsed)
{
	Fresh(pairs);
	const auto game = Play(31);
	if (!abrupt) Drop(game);
	const auto v = Restart(elapsed);
	CHECK(v.phase == LeagueRankedPhase::Idle);
	CHECK(uploads == 1 && uploaded.id == user && uploaded.lastMatch == 31);
	CHECK(uploaded.score == 984 && uploaded.wins == 0 && uploaded.losses == 1);
	CHECK(uploaded.lastGame.known && !uploaded.lastGame.won && !uploaded.lastGame.durationMs);
	CHECK(uploaded.lastGame.myCiv.empty() && uploaded.lastGame.opponentCivs[0].empty());
	CHECK(v.recent.size() == 1 && v.result.game.left && v.result.answer.ranked.delta == -16);
	CHECK(boards[team].uploading && !boards[!team].uploading);
	CHECK(v.result.game.durationMs <= 301000);
	RankedGameStarted(31);
	RankedGameReported(game, OwnId(), {}, false);
	LeagueQueueJoin();
	CHECK(Frame().phase == LeagueRankedPhase::Idle && uploads == 1);

	// Steam had not acknowledged the loss when the game closed a second time.
	auto &b = boards[team];
	b.uploading = false;
	Restart(1000);
	CHECK(uploads == 2 && uploaded.lastMatch == 31 && uploaded.losses == 1 && uploaded.score == 984);
	CHECK(uploaded.lastGame.known && !uploaded.lastGame.durationMs && uploaded.lastGame.endedBy == "surrender");
	CHECK(uploaded.lastOpponents[0] == user + 1 && uploaded.lastOpponents[1] == (pairs ? user + 3 : 0));
	b.me = uploaded;
	b.uploadedMatch = 31;
	b.uploading = false;
	Frame();
	Restart(1000);
	LeagueRankedSelectQueue(pairs ? "2v2" : "1v1");
	const auto confirmed = Frame();
	CHECK(uploads == 2 && confirmed.recent.size() == 1 && confirmed.recent[0].gloryDelta == -16);
	LeagueQueueJoin();
	CHECK(Frame().phase == LeagueRankedPhase::Searching);
	LeagueQueueLeave();
}

void CheckRecovery()
{
	ExpiredAfterRestart(false, false, 300000);
	ExpiredAfterRestart(true, false, 301000);
	ExpiredAfterRestart(false, true, 86400000);
	ExpiredAfterRestart(true, true, 301000);

	Fresh(false);
	auto game = Play(32);
	Drop(game);
	content.clear();
	CHECK(Restart(150000).matchId == 32);
	RankedGameStarted(32);
	content = "another-profile";
	CHECK(Restart(149000).matchId == 32);
	RankedGameStarted(32);
	tick += 1000;
	RankedGameStarted(32);
	CHECK(uploads == 1 && uploaded.score == 984 && uploaded.lastMatch == 32);

	Fresh(true);
	game = Play(33);
	Drop(game);
	CHECK(Restart(299999).matchId == 33);
	RankedGameStarted(33);
	tick += 301000;
	CHECK(Frame().matchId == 33 && uploads == 0);
	RankedGameReported(game, OwnId(), {}, false);
	CHECK(uploads == 1 && uploaded.score == 1016 && uploaded.wins == 1);
	CHECK(uploaded.lastOpponents[0] == user + 1 && uploaded.lastOpponents[1] == user + 3);

	Fresh(false);
	game = Play(34);
	Drop(game);
	tick += 300000;
	RankedGameReported(game, OwnId(), {}, false);
	CHECK(uploads == 1 && uploaded.score == 984 && uploaded.losses == 1);

	Fresh(false);
	Play(35);
	RankedGameEnded(35);
	CHECK(Restart(301000).phase == LeagueRankedPhase::Idle && uploads == 0);

	Fresh(false);
	Drop(Play(36));
	const std::string file = SteamLeagueFile(OwnId());
	Json saved;
	CHECK(ReadJsonFile(file, saved));
	auto reload = [&](Json record) {
		CHECK(WriteJsonFile(file, record));
		CHECK(Restart(301000).phase == LeagueRankedPhase::Idle && uploads == 0);
	};
	Json legacy = saved;
	legacy.Set("forfeitOnExpiry", Json{});
	reload(legacy);
	Json invalid = saved;
	invalid.Set("rejoinUntil", Json::MakeNumber(1));
	reload(invalid);
	invalid = saved;
	invalid.Set("steamId", Json::MakeString(std::to_string(user + 1)));
	reload(invalid);
	invalid = saved;
	invalid.Set("rejoinUntil", Json::MakeNumber(static_cast<double>(NowMs() + 900000)));
	reload(invalid);
	invalid = saved;
	Json history = Json::MakeArray(), row = Json::MakeObject(), record = Json::MakeObject();
	row.Set("id", Json::MakeString("36"));
	history.arr.push_back(row);
	record.Set("history", history);
	invalid.Set("1v1", record);
	reload(invalid);
}

void LastRatedDuel()
{
	Fresh(false);
	auto game = Play(27);
	game.durationMs = 1293919;
	game.players[0].civ = "Briton";
	game.players[1].civ = "ImperialRoman";
	RankedGameReported(game, OwnId(), {}, false);
	CHECK(uploaded.lastGame.known && uploaded.lastGame.won);
	CHECK(uploaded.lastGame.myCiv == "Briton" && uploaded.lastGame.opponentCivs[0] == "ImperialRoman");
	CHECK(uploaded.lastGame.durationMs == 1293919 && uploaded.lastGame.map == "tournament");
	CHECK(uploaded.lastGame.endedBy == "victory" && !uploaded.lastGame.partnerId);

	// A 1.0.3 row only identifies the opponent. Do not use a pending game before Steam confirms it.
	auto &b = boards[0];
	auto old = uploaded;
	old.lastGame = {};
	b.top = {old};
	auto v = Frame();
	CHECK(v.top.rows.size() == 1 && !v.top.rows[0].lastGame.known);
	b.me = old;
	b.uploadedMatch = 27;
	b.uploading = false;
	auto opponent = old;
	opponent.id = user + 1;
	std::swap(opponent.wins, opponent.losses);
	opponent.score = 984;
	opponent.lastOpponents[0] = user;
	b.around = {opponent};
	v = Frame();
	CHECK(v.top.rows.size() == 1 && v.top.rows[0].lastGame.known && v.top.rows[0].lastGame.won);
	CHECK(v.around.rows.size() == 1 && v.around.rows[0].lastGame.known && !v.around.rows[0].lastGame.won);
	CHECK(v.around.rows[0].lastGame.myCiv == "ImperialRoman" && v.around.rows[0].lastGame.opponentCivs[0] == "Briton");
	v = Restart(1000);
	CHECK(v.around.rows.size() == 1 && v.around.rows[0].lastGame.durationMs == 1293919);

	// Pre-1.0.2 entries omit opponent IDs. Only the exact participants in our saved match can recover them.
	b.top[0].lastOpponents = b.around[0].lastOpponents = {};
	b.top[0].losses = b.around[0].wins = 1;
	v = Frame();
	CHECK(v.top.rows[0].lastGame.known && v.top.rows[0].lastOpponents[0] == user + 1);
	CHECK(v.around.rows[0].lastGame.known && v.around.rows[0].lastOpponents[0] == user);
	CHECK(v.around.rows[0].lastGame.myCiv == "ImperialRoman" && !v.around.rows[0].lastGame.won);
	b.top[0].lastOpponents = old.lastOpponents;
	b.around[0].lastOpponents = opponent.lastOpponents;
	b.around[0].lastMatch++;
	b.top[0].lastOpponents[0]++;
	opponent.id++;
	opponent.wins = 1;
	b.page = {opponent};
	v = Frame();
	CHECK(!v.around.rows[0].lastGame.known && !v.top.rows[0].lastGame.known && !v.page.rows[0].lastGame.known);
	auto remote = uploaded;
	remote.id = user + 15;
	remote.lastMatch++;
	remote.lastGame.won = false;
	b.page = {remote};
	v = Frame();
	CHECK(v.page.rows[0].lastGame.known && !v.page.rows[0].lastGame.won && v.page.rows[0].lastGame.durationMs == 1293919);
}

void LastRatedTeam()
{
	Fresh(true);
	auto game = Play(28);
	game.durationMs = 3800271;
	game.players[0].civ = "Iberian";
	game.players[1].civ = "Gaul";
	game.players[2].civ = "Egyptian";
	game.players[3].civ = "Briton";
	game.players[0].result = "left";
	std::swap(game.players[3], game.players[1]);
	RankedGameReported(game, OwnId(), {}, false);
	auto check = [](const LeagueLastMatch &m) {
		CHECK(m.known && !m.won && m.durationMs == 3800271 && m.map == "continent");
		CHECK(m.myCiv == "Iberian" && m.partnerId == user + 2 && m.partnerCiv == "Egyptian");
		CHECK(m.opponentCivs[0] == "Briton" && m.opponentCivs[1] == "Gaul");
	};
	CHECK(uploads == 1 && uploaded.lastOpponents[0] == user + 3 && uploaded.lastOpponents[1] == user + 1);
	check(uploaded.lastGame);
	auto &b = boards[1];
	b.uploading = false;
	Restart(1000);
	CHECK(uploads == 2 && uploaded.lastMatch == 28);
	check(uploaded.lastGame);
	b.uploading = false;
	b.me = uploaded;
	b.uploadedMatch = 28;
	b.page = {uploaded};
	LeagueRankedSelectQueue("2v2");
	auto v = Frame();
	CHECK(v.page.rows.size() == 1);
	check(v.page.rows[0].lastGame);
	b.page[0].lastGame = {};
	b.top = b.page;
	b.top[0].id = user + 2;
	b.top[0].wins = 1;
	b.around = b.top;
	b.around[0].id = user + 1;
	b.around[0].lastOpponents = {user + 2, user};
	v = Frame();
	check(v.page.rows[0].lastGame);
	CHECK(!v.top.rows[0].lastGame.known);
	CHECK(v.top.rows[0].lastGame.myCiv == "Egyptian" && v.top.rows[0].lastGame.partnerCiv == "Iberian");
	const auto &rival = v.around.rows[0].lastGame;
	CHECK(!rival.known && rival.myCiv == "Gaul" && rival.partnerCiv == "Briton" && rival.partnerId == user + 3);
	CHECK(rival.opponentCivs[0] == "Egyptian" && rival.opponentCivs[1] == "Iberian");
}

void LegacySteamRows()
{
	Fresh(false);
	auto &b = boards[0];
	SteamLeagueRow old;
	old.id = user + 30;
	old.lastMatch = 400;
	old.lastOpponents[0] = user + 31;
	old.wins = 1;
	b.page = {old};
	auto v = Frame();
	CHECK(v.page.rows[0].lastGame.known && v.page.rows[0].lastGame.won);
	CHECK(v.page.rows[0].lastGame.myCiv.empty() && v.page.rows[0].lastGame.map.empty() && !v.page.rows[0].lastGame.durationMs);
	b.page[0].wins = 0;
	b.page[0].losses = 3;
	v = Frame();
	CHECK(v.page.rows[0].lastGame.known && !v.page.rows[0].lastGame.won);
	b.page[0].wins = 2;
	CHECK(!Frame().page.rows[0].lastGame.known);

	auto peer = old;
	std::swap(peer.id, peer.lastOpponents[0]);
	b.around = {peer};
	v = Frame();
	CHECK(v.page.rows[0].lastGame.known && !v.page.rows[0].lastGame.won);
	b.top = b.around;
	b.top[0].wins = 0;
	b.top[0].losses = 1;
	CHECK(!Frame().page.rows[0].lastGame.known);
	b.around.clear();
	b.top[0].wins = 1;
	b.top[0].lastGame.known = true;
	b.top[0].lastGame.myCiv = "Gaul";
	b.top[0].lastGame.opponentCivs[0] = "Germany";
	b.top[0].lastGame.durationMs = 632623;
	b.top[0].lastGame.map = "coastal";
	v = Frame();
	const auto &recovered = v.page.rows[0].lastGame;
	CHECK(recovered.known && recovered.won && recovered.myCiv == "Germany" && recovered.opponentCivs[0] == "Gaul");
	CHECK(recovered.durationMs == 632623 && recovered.map == "coastal");
	b.top[0].lastMatch++;
	CHECK(!Frame().page.rows[0].lastGame.known);
	b.top[0].lastMatch--;
	b.top[0].lastOpponents[0]++;
	CHECK(!Frame().page.rows[0].lastGame.known);
	b.top[0].lastOpponents[0]--;
	b.page[0].lastOpponents = {};
	CHECK(!Frame().page.rows[0].lastGame.known);
	b.me = b.top[0];
	b.me.id = user;
	b.page[0].lastOpponents[0] = user;
	b.top.clear();
	CHECK(Frame().page.rows[0].lastGame.myCiv == "Germany");
	CHECK(!uploads);
}

void RequireCommunityMod()
{
	for (bool pairs : {false, true}) {
		Fresh(pairs);
		auto blocked = [] {
			LeagueQueueJoin();
			const auto v = Frame();
			CHECK(v.phase == LeagueRankedPhase::Idle && queue.phase == SteamQueuePhase::Idle);
			CHECK(v.noticeBad && v.notice.find("Community Mod") != std::string::npos);
		};
		mounted = false;
		blocked();
		mounted = true;
		modId = "other-mod";
		blocked();
		modId = "community-mod";
		conquest = false;
		blocked();
		conquest = true;
		LeagueQueueJoin();
		CHECK(Frame().phase == LeagueRankedPhase::Searching && queue.queue == (pairs ? "2v2" : "1v1"));
		CHECK(Frame().notice.empty());
		LeagueQueueLeave();
	}
}

void InvalidOwnDuelDoesNotHideTheBoard()
{
	Fresh(false);
	boards[0].ownRejected = true;
	boards[0].top = {{user + 1, "Leader", 1048, 3, 0, 1, 999}};
	const auto v = Frame();
	CHECK(v.boardLoaded && !v.boardFailed && v.top.rows.size() == 1);
	CHECK(!LeagueMeShared()->me.ranked.present);
	LeagueQueueJoin();
	CHECK(Frame().phase == LeagueRankedPhase::Idle && !uploads);
	LeagueRankedSelectQueue("2v2");
	CHECK(LeagueMeShared()->me.ranked2v2.present);
	boards[0].ownRejected = false;
	LeagueRankedSelectQueue("1v1");
	CHECK(LeagueMeShared()->me.ranked.present);
}

void CheckLeague()
{
	auto v = Frame();
	CHECK(v.linked && v.seasonLoaded && !v.boardLoaded);
	LeagueQueueJoin();
	CHECK(Frame().phase == LeagueRankedPhase::Idle);
	for (auto &b : boards) {
		b.loaded = true;
		b.me.id = user;
	}
	CHECK(Frame().boardLoaded);
	CHECK(LeagueMeShared()->me.ranked.glory == 1000);
	LeagueQueueJoin();
	LeagueQueueLeave();
	CHECK(Frame().phase == LeagueRankedPhase::Idle);
	auto report = Play(11);
	RankedGameReported(report, OwnId(), {}, false);
	v = Frame();
	CHECK(uploads == 1 && uploaded.score == 1016 && uploaded.wins == 1);
	CHECK(v.phase == LeagueRankedPhase::Idle && v.result.state == LeagueResultState::Awaiting);
	CHECK(uploaded.lastOpponents[0] == user + 1 && !uploaded.lastOpponents[1]);
	CHECK(v.result.game.opponent == "Name1" && v.result.game.opponents.size() == 1);
	RankedGameReported(report, OwnId(), {}, false);
	LeagueQueueJoin();
	CHECK(Frame().phase == LeagueRankedPhase::Idle && uploads == 1);

	// Simulate a restart while a submission is unconfirmed. Keep the two users' records separate.
	boards[0].uploading = false;
	user++;
	CHECK(Frame().recent.empty() && uploads == 1);
	user--;
	v = Frame();
	CHECK(uploads == 2 && uploaded.score == 1016 && uploaded.lastMatch == 11);
	CHECK(uploaded.lastOpponents[0] == user + 1 && !uploaded.lastOpponents[1]);
	boards[0].me = uploaded;
	boards[0].top = {uploaded};
	boards[0].uploadedMatch = 11;
	boards[0].uploading = false;
	v = Frame();
	CHECK(v.recent.size() == 1 && v.recent[0].gloryDelta == 16 && v.recent[0].opponent.name == "Name1");
	CHECK(v.top.rows.size() == 1 && v.top.rows[0].lastOpponents == uploaded.lastOpponents);
	report = Play(12);
	report.endedBy = "desync";
	RankedGameReported(report, OwnId(), {}, false);
	v = Frame();
	CHECK(uploads == 2 && v.result.answer.status == "void" && v.recent[0].result == LeagueGameResult::Void);

	team = true;
	LeagueRankedSelectQueue("2v2");
	CHECK(Frame().recent.empty() && LeagueMeShared()->me.ranked2v2.glory == 1000);
	report = Play(13);
	report.endedBy = "disconnect";
	RankedGameReported(report, OwnId(), {}, false);
	CHECK(Frame().phase == LeagueRankedPhase::Playing && uploads == 2);
	user++;
	Frame();
	user--;
	CHECK(Frame().matchId == 13);
	RankedGameStarted(13);
	report.endedBy = "victory";
	RankedGameReported(report, OwnId(), {}, false);
	CHECK(uploads == 3 && uploaded.score == 1016 && uploaded.lastMatch == 13);
	CHECK(uploaded.lastOpponents[0] == user + 1 && uploaded.lastOpponents[1] == user + 3);
	boards[1].me = uploaded;
	boards[1].page = {uploaded};
	boards[1].uploadedMatch = 13;
	boards[1].uploading = false;
	v = Frame();
	CHECK(v.result.answer.status == "confirmed" && v.result.answer.ranked.delta == 16);
	CHECK(v.page.rows.size() == 1 && v.page.rows[0].lastOpponents == uploaded.lastOpponents);
	CHECK(v.result.game.opponents.size() == 2 && v.result.game.opponents[0].second == "Name1" && v.result.game.opponents[1].second == "Name3");
	CHECK(v.recent.size() == 1 && v.recent[0].opponents.size() == 2 && v.recent[0].partner.name == "Name2");
	LeagueRankedSelectQueue("1v1");
	CHECK(Frame().recent.size() == 2);
}
}

int main()
{
	char dir[MAX_PATH] = {}, file[MAX_PATH] = {};
	if (!GetTempPathA(MAX_PATH, dir) || !GetTempFileNameA(dir, "irl", 0, file)) return 1;
	path = file;
	CheckLeague();
	CheckRecovery();
	LastRatedDuel();
	LastRatedTeam();
	LegacySteamRows();
	RequireCommunityMod();
	InvalidOwnDuelDoesNotHideTheBoard();
	for (auto id = kMe; id <= user + 1; ++id) DeleteFileA(leagueclient_impl::SteamLeagueFile(std::to_string(id)).c_str());
	DeleteFileA(file);
	return test::Summary("steamleague_client");
}
