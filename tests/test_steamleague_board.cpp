// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 THIONG
// Part of Imperivm Liga Steam. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#ifdef IMPERIVM_TEST_STEAM_BOARD
#include "net/steamclans.h"
#include "net/steamnet_internal.h"
#endif
#include "check.h"

#include "net/steamleague_board.h"
#include "net/steamleague_evidence.h"
#include "steamleague_receipts.h"

namespace {
using namespace steamleague_board;

// Two wins against one opponent, then a confirmed win and an unconfirmed loss against another.
// The opponents played each other and a third player between those games.
std::vector<SteamLeagueRow> PendingFourthDuel(uint64_t a)
{
	const uint64_t b = a + 1, c = a + 2, d = a + 3;
	SteamLeagueRow player{a, "Player", 1025, 3, 1, 2, 80, {c, 0}, {true, false}};
	player.lastGame.endedBy = "surrender";
	player.prior = {{70, {c, 0}, {true, true}}, {60, {b, 0}, {true, true}}, {10, {b, 0}, {true, true}}};
	SteamLeagueRow first{b, "First", 959, 1, 4, 4, 60, {a, 0}, {true, false}};
	first.prior = {{50, {c, 0}, {true, true}}, {40, {d, 0}, {true, false}}, {30, {c, 0}, {true, false}}, {10, {a, 0}, {true, false}}};
	SteamLeagueRow second{c, "Second", 982, 1, 2, 3, 70, {a, 0}, {true, false}};
	second.prior = {{50, {b, 0}, {true, false}}, {30, {b, 0}, {true, true}}};
	SteamLeagueRow third{d, "Third", 1039, 4, 2, 1, 40, {b, 0}, {true, true}};
	return {third, player, second, first};
}

void RestoreOnlySupportedScores()
{
	const auto id = kIndividual | 23;
	auto reports = PendingFourthDuel(id);
	const auto ranked = Standings(reports, false, kSeasonOneBaseline);
	CHECK(ranked.size() == 4 && ranked[0].id == id && ranked[0].score == 1044 && ranked[0].rank == 1);
	CHECK(!ranked.empty() && ranked[0].wins == 3 && !ranked[0].losses && ranked[0].lastMatch == 70 && ranked[0].prior.size() == 2);
	CHECK(reports[1].losses == 1 && reports[1].lastMatch == 80 && reports[1].score == 1025);
	auto visible = [&](const std::vector<SteamLeagueRow> &rows) {
		for (const auto &row : Standings(rows, false, kSeasonOneBaseline)) if (row.id == id) return true;
		return false;
	};
	auto missing = reports;
	missing.pop_back();
	CHECK(!visible(missing));
	missing = reports;
	missing[2].lastGame.won = true;
	CHECK(!visible(missing));
	missing = reports;
	missing[1].score = 1000000;
	CHECK(!visible(missing));
	missing = reports;
	missing[1].lastGame.known = false;
	CHECK(!visible(missing));
	missing = reports;
	missing[1].prior[1].matchId = 70;
	CHECK(!visible(missing));
	missing = reports;
	missing[1].scoreBefore = 1058;
	CHECK(!visible(missing));
	const BaselineEntry altered[] = {{70, "different"}};
	const auto checked = Standings(reports, false, altered);
	for (const auto &row : checked) CHECK(row.id != id);
	for (int pass = 0; pass < 2; ++pass) {
		auto &peer = reports[2];
		if (!pass) {
			++peer.wins;
			peer.prior.insert(peer.prior.begin(), Latest(peer));
			peer.lastMatch = 80;
			peer.lastGame.won = true;
		}
		const auto confirmed = Standings(reports, false, kSeasonOneBaseline);
		CHECK(confirmed.size() == 4 && confirmed[1].id == id && confirmed[1].losses == 1 &&
			confirmed[1].score == 1025 && confirmed[1].lastMatch == 80);
	}
}

void PreviousScoreSurvivesSteamDetails()
{
	for (bool team : {false, true}) {
		const auto own = kIndividual | 43;
		const uint64_t partner = team ? own + 1 : 0, second = team ? own + 3 : 0;
		SteamLeagueRow a{own, "A", 1000, 1, 1, 1, 50, {own + 4, team ? own + 5 : 0}, {true, false, 0, partner}};
		a.prior = {{40, {own + 2, second}, {true, true, 0, partner}}};
		SteamLeagueRow b{own + 2, "B", 984, 0, 1, 2, 40, {own, partner}, {true, false, 0, second}};
		a.scoreBefore = 1016;
		const auto rows = Standings({a, b}, team, kSeasonOneBaseline);
		CHECK(rows.size() == 2 && rows[0].score == 1016 && !rows[0].losses && rows[0].lastMatch == 40);
		for (int points = 0; points <= kSteamEloFactor; ++points) {
			for (bool win : {false, true}) {
				a.lastGame.won = win;
				a.wins = win ? 2 : 1;
				a.losses = win ? 0 : 1;
				a.score = a.scoreBefore + (win ? points : -points);
				for (uint32_t time : {0u, 674123u, static_cast<uint32_t>(kDayMs)}) {
					a.lastGame.durationMs = time;
					SteamLeagueRow decoded{a.id, a.name, a.score};
					CHECK(Decode(decoded, Encode(a), DetailCount(a, team), team));
					CHECK(decoded.scoreBefore == a.scoreBefore && decoded.lastGame.durationMs == time);
					CHECK(decoded.prior.size() == 1 && decoded.prior[0].matchId == 40);
				}
			}
		}
	}
}

void OnlyUnchangedPreUpdateScoresKeepTheirRank()
{
	SteamLeagueRow old{kIndividual | 23, "Before", 1016, 1, 0, 3, 80};
	SteamLeagueRow rival{kIndividual | 24, "Rival", 984, 0, 1, 4, 80, {old.id}};
	const auto first = BaselineDigest(old, false);
	const auto second = BaselineDigest(rival, false);
	const BaselineEntry snapshot[] = {{80, first.c_str()}, {80, second.c_str()}};
	old.name = "After";
	old.rank = 7;
	const auto kept = Standings({old, rival}, false, snapshot);
	CHECK(kept.size() == 2 && kept[0].rank == 1 && kept[1].rank == 2);
	CHECK(Standings({old, rival}, true, snapshot).empty());
	for (int change = 0; change < 5; ++change) {
		auto altered = old;
		if (change == 0) ++altered.score;
		if (change == 1) ++altered.wins;
		if (change == 2) ++altered.losses;
		if (change == 3) altered.id += 10;
		if (change == 4) altered.lastOpponents[0] = rival.id;
		const auto rows = Standings({altered, rival}, false, snapshot);
		CHECK(rows.size() == 1 && rows[0].id == rival.id && rows[0].rank == 1);
	}
	old.lastMatch++;
	old.wins++;
	old.score += 15;
	CHECK(Standings({old, rival}, false, snapshot).size() == 1);
	old.lastOpponents[0] = rival.id;
	CHECK(Standings({old}, false, snapshot).empty());
	rival.lastMatch++;
	rival.losses++;
	rival.score -= 15;
	CHECK(Standings({old, rival}, false, snapshot).size() == 2);
}

void DetailsKeepTheEntireMatchId()
{
	const SteamLeagueRow source{17, "Test", 1090, 7, 3, 5, 0x7ffffffeffffffffLL};
	const Details details = Encode(source);
	SteamLeagueRow restored{source.id, source.name, source.score};
	CHECK(Decode(restored, details, 5));
	CHECK(restored.lastMatch == source.lastMatch);
	CHECK_EQ(restored.wins, source.wins);
	CHECK_EQ(restored.losses, source.losses);
	CHECK(Compare(restored, source) == Update::AlreadyApplied);
	CHECK(std::string(BoardName(true)) != BoardName(false));
}

void RivalsDoNotChangeScoreCompatibility()
{
	const SteamLeagueRow legacy{kIndividual | 23, "Me", 1030, 3, 1, 2, 0x7ffffffeffffffffLL};
	SteamLeagueRow duel = legacy, team = legacy, restored = legacy;
	duel.lastOpponents = {kIndividual | 0xffffffffu, 0};
	team.lastOpponents = {kIndividual | 29, kIndividual | 0x80000000u};
	CHECK(DetailCount(legacy, false) == 5 && DetailCount(legacy, true) == 5);
	CHECK(DetailCount(duel, false) == 6 && DetailCount(duel, true) == 5);
	CHECK(DetailCount(team, true) == 7 && DetailCount(team, false) == 5);
	CHECK(Decode(restored, Encode(duel), 6));
	CHECK(restored.lastOpponents == duel.lastOpponents);
	CHECK(Decode(restored, Encode(team), 7, true));
	CHECK(restored.lastOpponents == team.lastOpponents);
	CHECK(Decode(restored, Encode(legacy), 5, true));
	CHECK(!restored.lastOpponents[0] && !restored.lastOpponents[1]);
	CHECK(Compare(restored, team) == Update::AlreadyApplied);
	CHECK(Decode(restored, Encode(team), 6, true) && !restored.lastOpponents[0]);
	CHECK(Decode(restored, Encode(team), 7, false) && !restored.lastOpponents[0]);
	team.lastOpponents[1] = team.lastOpponents[0];
	CHECK(Decode(restored, Encode(team), 7, true) && !restored.lastOpponents[0]);
	duel.lastOpponents[0] = legacy.id;
	CHECK(Decode(restored, Encode(duel), 6) && !restored.lastOpponents[0]);
	duel.lastOpponents[0] = 123;
	CHECK(DetailCount(duel, false) == 5);
}

void LastMatchKeepsCivilizationsInPlayerOrder()
{
	SteamLeagueRow duel{kIndividual | 23, "Me", 1030, 3, 1, 2, 0x7ffffffeffffffffLL, {kIndividual | 30, 0}};
	duel.lastGame.known = duel.lastGame.won = true;
	duel.lastGame.durationMs = 3661007;
	duel.lastGame.map = "mountain_passes";
	duel.lastGame.endedBy = "victory";
	duel.lastGame.myCiv = "RepublicanRome";
	duel.lastGame.opponentCivs[0] = "Egypt";
	SteamLeagueRow row{duel.id, duel.name, duel.score};
	CHECK(DetailCount(duel, false) == kDuelCount && DetailCount(duel, true) == 5);
	CHECK(Decode(row, Encode(duel), kDuelCount));
	CHECK(row.lastGame.known && row.lastGame.won && row.lastGame.durationMs == 3661007);
	CHECK(row.lastGame.map == "mountain_passes" && row.lastGame.endedBy == "victory");
	CHECK(row.lastGame.myCiv == "RepublicanRome" && row.lastGame.opponentCivs[0] == "Egypt");
	CHECK(!row.lastGame.partnerId && row.lastGame.partnerCiv.empty() && row.lastGame.opponentCivs[1].empty());
	CHECK(row.lastOpponents == duel.lastOpponents && Compare(row, duel) == Update::AlreadyApplied);

	SteamLeagueRow team = duel;
	team.lastOpponents[1] = kIndividual | 0xffffffffu;
	team.lastGame.won = false;
	team.lastGame.endedBy = "surrender";
	team.lastGame.partnerId = kIndividual | 0x80000000u;
	team.lastGame.partnerCiv = "IberiaRM";
	team.lastGame.opponentCivs[1] = "aB_4" + std::string(20, 'Z');
	CHECK(DetailCount(team, true) == kTeamCount && DetailCount(team, false) == 5);
	CHECK(Decode(row, Encode(team), kTeamCount, true));
	CHECK(row.lastGame.known && !row.lastGame.won && row.lastGame.endedBy == "surrender");
	CHECK(row.lastGame.partnerId == team.lastGame.partnerId && row.lastGame.partnerCiv == "IberiaRM");
	CHECK(row.lastGame.opponentCivs == team.lastGame.opponentCivs && row.lastOpponents == team.lastOpponents);
	CHECK(Compare(row, team) == Update::AlreadyApplied);
	CHECK(Decode(row, Encode(team), 7, true) && row.lastOpponents == team.lastOpponents);
	CHECK(!row.lastGame.known && !row.lastGame.partnerId && row.lastGame.myCiv.empty());
	CHECK(Decode(row, Encode(duel), 6) && row.lastOpponents == duel.lastOpponents && !row.lastGame.known);
}

void InvalidSummaryNeverInvalidatesTheScore()
{
	SteamLeagueRow team{kIndividual | 23, "Me", 1030, 3, 1, 2, 15, {kIndividual | 29, kIndividual | 30}};
	team.lastGame.known = true;
	team.lastGame.durationMs = 0xffffffffu;
	team.lastGame.partnerId = team.lastOpponents[1];
	team.lastGame.partnerCiv = "Egypt";
	team.lastGame.myCiv = "Bad\nCiv";
	team.lastGame.opponentCivs = {"Gaul", std::string(25, 'A')};
	team.lastGame.endedBy = "opponent_left";
	team.lastGame.map = "custom";
	Details d = Encode(team);
	SteamLeagueRow row{team.id, team.name, team.score};
	CHECK(Decode(row, d, kTeamCount, true) && row.lastGame.known);
	CHECK(!row.lastGame.durationMs && !row.lastGame.partnerId && row.lastGame.partnerCiv.empty());
	CHECK(row.lastGame.myCiv.empty() && row.lastGame.opponentCivs[1].empty());
	CHECK(row.lastGame.opponentCivs[0] == "Gaul" && row.lastGame.endedBy == "opponent_left" && row.lastGame.map.empty());
	d[kPartnerId] = static_cast<int32_t>(row.id);
	d[kFirstCiv] = 0x610042;
	d[9] = -1;
	d[10] = -5;
	d[11] = 99;
	CHECK(Decode(row, d, kTeamCount, true) && row.lastGame.known);
	CHECK(!row.lastGame.partnerId && row.lastGame.opponentCivs[0].empty());
	CHECK(!row.lastGame.durationMs && row.lastGame.map.empty() && row.lastGame.endedBy.empty());
	CHECK(Decode(row, d, kTeamCount - 1, true) && !row.lastGame.known);
	d[8] = 2;
	CHECK(Decode(row, d, kTeamCount, true) && !row.lastGame.known);
	d[8] = 1;
	d[7] = kSummaryVersion + 1;
	CHECK(Decode(row, d, kTeamCount, true) && !row.lastGame.known);
	CHECK(Decode(row, d, 64, true) && !row.lastGame.known);
	CHECK(row.lastOpponents == team.lastOpponents && Compare(row, team) == Update::AlreadyApplied);
	CHECK(!Decode(row, d, 65, true));
}

void IncompleteOrMalformedDetailsDoNotInitializeAnAccount()
{
	SteamLeagueRow row{17};
	CHECK(!Decode(row, {}, 0));
	CHECK(!Decode(row, {1, 1, 0, 7, 0}, 4));
	CHECK(!Decode(row, {2, 1, 0, 7, 0}, 5));
	CHECK(!Decode(row, {1, 1, 0, 0, 0}, 5));
	CHECK(!Decode(row, {1, 1, 0, 7, -1}, 5));
	CHECK(!Decode(row, {1, -1, 0, 7, 0}, 5));
	CHECK(!Decode(row, {1, 0, -1, 7, 0}, 5));
	row.score = -1;
	CHECK(!Decode(row, {1, 1, 0, 7, 0}, 5));
}

void DuelGloryMustBeReachable()
{
	SteamLeagueRow row{17, "Test", 1000000, 1, 0, 1, 100};
	const Details legacy = Encode(row);
	CHECK(!Decode(row, legacy, 5));
	CHECK(!Valid(row));
	CHECK(Decode(row, legacy, 5, true));
	row.score = 1033;
	CHECK(!Decode(row, legacy, 5));
	row.score = 1032;
	CHECK(Decode(row, legacy, 5));
	row.score = 999;
	CHECK(!Valid(row));
	row.losses = 1;
	row.score = 968;
	CHECK(Valid(row));
	row.score = 967;
	CHECK(!Valid(row));
	row.score = 0;
	row.losses = 32;
	CHECK(Valid(row));
	row.losses = 10000001;
	CHECK(!Valid(row));
	const SteamLeagueRow previous{17, "Test", 1000, 2, 2, 1, 2};
	const SteamLeagueRow jump{17, "Test", 1033, 3, 2, 1, 3};
	CHECK(Valid(jump) && Compare(previous, jump) == Update::Reject);
	CHECK(Compare(previous, jump, true) == Update::Write);
}

void ExcludedDuelAccountIsIdentifiedBySteamId()
{
	SteamLeagueRow row{76561198245648540ULL, "Test", 1016, 1, 0, 1, 100};
	const Details details = Encode(row);
	CHECK(!Valid(row, false));
	CHECK(!Decode(row, details, 5, false));
	CHECK(Valid(row, true));
	CHECK(Decode(row, details, 5, true));
	row.id = kIndividual | 23;
	CHECK(Valid(row, false));
	CHECK(Decode(row, details, 5, false));
}

void ReplayAndConflicts()
{
	const SteamLeagueRow first{17};
	const SteamLeagueRow win{17, "Me", 1016, 1, 0, 1, 75};
	const SteamLeagueRow loss{17, "Me", 1000, 1, 1, 2, 95};
	CHECK_EQ(first.score, 1000);
	CHECK(Compare(first, win) == Update::Write);
	CHECK(Compare(win, loss) == Update::Write);
	CHECK(Compare(loss, loss) == Update::AlreadyApplied);
	CHECK(Compare(first, loss) == Update::Reject);
	CHECK(Compare(loss, win) == Update::Reject);
	SteamLeagueRow altered = loss;
	altered.id = 18;
	CHECK(Compare(win, altered) == Update::Reject);
	altered.id = win.id;
	altered.lastMatch = win.lastMatch;
	CHECK(Compare(win, altered) == Update::Reject);
	altered.lastMatch = loss.lastMatch;
	altered.score = 1020;
	CHECK(Compare(win, altered) == Update::Reject);
	CHECK(Compare(loss, altered) == Update::Reject);
	altered.score = win.score;
	CHECK(Compare(win, altered) == Update::Write);
}
}

#ifdef IMPERIVM_TEST_STEAM_BOARD
static_assert(steamleague_board::Details{}.size() <= k_cLeaderboardDetailsMax);

namespace steamnet_impl {
SteamFns S;
SteamHandles g_steam;
std::string Name(uint64 id) { return (g_steam.friends ? "Player " : "") + std::to_string(id); }
std::string IniPath() { return {}; }
}
void LogW(const char *, const char *, ...) {}
void LogI(const char *, const char *, ...) {}
bool SteamOnlineReady() { return true; }
uint64_t SteamOwnId() { return steamnet_impl::g_steam.me; }

namespace {
using namespace steamnet_impl;

constexpr uint64_t kMe = 76561198000000005ull;
constexpr SteamLeaderboard_t kBoard = 23;
constexpr SteamLeaderboard_t kTeamBoard = 24;
SteamLeaderboard_t g_downloadBoard = 0;
SteamAPICall_t g_call = 0;
int g_uploads = 0;
uint32 g_app = 0;
std::vector<SteamLeagueRow> g_entries, g_download;

void FakeSteam()
{
	g_steam.me = kMe;
	S.SteamAPI_SteamUserStats_v013 = [] { return reinterpret_cast<ISteamUserStats *>(&g_steam); };
	S.SteamAPI_SteamUtils_v011 = [] { return reinterpret_cast<ISteamUtils *>(&g_steam); };
	S.SteamAPI_ISteamUtils_GetAppID = [](ISteamUtils *) { return g_app; };
	S.SteamAPI_ISteamUserStats_FindLeaderboard = [](ISteamUserStats *, const char *) { return ++g_call; };
	S.SteamAPI_ISteamUserStats_GetLeaderboardEntryCount = [](ISteamUserStats *, SteamLeaderboard_t) { return static_cast<int>(g_entries.size()); };
	S.SteamAPI_ISteamUserStats_GetLeaderboardSortMethod = [](ISteamUserStats *, SteamLeaderboard_t) {
		return k_ELeaderboardSortMethodDescending;
	};
	S.SteamAPI_ISteamUserStats_DownloadLeaderboardEntriesForUsers = [](ISteamUserStats *, SteamLeaderboard_t board, CSteamID *users, int n) {
		CHECK(n == 1 && users[0].ConvertToUint64() == kMe);
		g_downloadBoard = board;
		g_download.clear();
		for (const auto &row : g_entries) if (row.id == kMe) g_download.push_back(row);
		return ++g_call;
	};
	S.SteamAPI_ISteamUserStats_DownloadLeaderboardEntries = [](ISteamUserStats *, SteamLeaderboard_t board,
		ELeaderboardDataRequest request, int first, int last) {
		g_downloadBoard = board;
		g_download.clear();
		if (request == k_ELeaderboardDataRequestGlobalAroundUser) {
			for (const auto &row : g_entries) {
				if (row.id != kMe) continue;
				first += row.rank;
				last += row.rank;
			}
		}
		for (const auto &row : g_entries) {
			if (request == k_ELeaderboardDataRequestFriends) {
				if (row.id == kMe || row.id == kMe + 1 || row.id == kMe + 3) g_download.push_back(row);
			}
			else if (row.rank >= first && row.rank <= last) g_download.push_back(row);
		}
		return ++g_call;
	};
	S.SteamAPI_ISteamUserStats_GetDownloadedLeaderboardEntry = [](ISteamUserStats *, SteamLeaderboardEntries_t, int i,
		LeaderboardEntry_t *entry, int32 *out, int size) {
		if (i < 0 || i >= static_cast<int>(g_download.size())) return false;
		const auto &row = g_download[i];
		const int count = DetailCount(row, g_downloadBoard == kTeamBoard);
		if (size < count) return false;
		entry->m_steamIDUser = CSteamID(row.id);
		entry->m_nScore = row.score;
		entry->m_nGlobalRank = row.rank;
		entry->m_cDetails = count;
		const Details details = Encode(row);
		for (int j = 0; j < entry->m_cDetails; ++j) out[j] = details[j];
		return true;
	};
	S.SteamAPI_ISteamUserStats_UploadLeaderboardScore = [](ISteamUserStats *, SteamLeaderboard_t board,
		ELeaderboardUploadScoreMethod method, int32 score, const int32 *details, int n) {
		CHECK(board == kBoard && method == k_ELeaderboardUploadScoreMethodForceUpdate);
		CHECK(n >= 6 && n <= k_cLeaderboardDetailsMax);
		if (n < 6 || n > k_cLeaderboardDetailsMax) return SteamAPICall_t{};
		g_entries = {{kMe, "Me", score, 0, 0, 1}};
		Details copy = {};
		for (int i = 0; i < n; ++i) copy[i] = details[i];
		CHECK(Decode(g_entries.front(), copy, n));
		CHECK(OpponentsValid(g_entries.front(), false) && DetailCount(g_entries.front(), false) == n);
		++g_uploads;
		return ++g_call;
	};
}

template <class Answer>
void Complete(const Answer &answer)
{
	CHECK(SteamLeagueBoardCallback(g_call, Answer::k_iCallback, &answer, sizeof(answer)));
}

void Entries()
{
	LeaderboardScoresDownloaded_t answer = {};
	answer.m_hSteamLeaderboard = g_downloadBoard;
	answer.m_cEntryCount = static_cast<int>(g_download.size());
	Complete(answer);
}

void VisibleMatchesShareSteamNames()
{
	static int requests = 0;
	g_steam.friends = reinterpret_cast<ISteamFriends *>(&g_steam);
	S.SteamAPI_ISteamFriends_RequestUserInformation = [](ISteamFriends *, uint64 id, bool nameOnly) {
		CHECK(nameOnly && id >= kMe + 1 && id <= kMe + 4);
		++requests;
		return true;
	};
	const std::array<uint64_t, 3> duel{kMe + 1, 0, 0}, pairs{kMe + 2, kMe + 3, kMe + 4};
	SteamLeagueMatchNames(duel);
	SteamLeagueMatchNames(pairs);
	SteamLeagueMatchNames({kMe + 1, kMe + 3, kMe + 4});
	SteamLeagueBoardTick();
	CHECK(requests == 4);
	const auto first = SteamLeagueMatchNames(duel);
	const auto second = SteamLeagueMatchNames(pairs);
	CHECK(first[0] == Name(kMe + 1) && first[1].empty() && first[2].empty());
	CHECK(second[0] == Name(kMe + 2) && second[1] == Name(kMe + 3) && second[2] == Name(kMe + 4));
	SteamLeagueBoardTick();
	CHECK(requests == 4);
	g_steam.friends = nullptr;
	S.SteamAPI_ISteamFriends_RequestUserInformation = nullptr;
}

void SimulateCallbacks()
{
	FakeSteam();
	std::vector<steamclans::Row> clans;
	CHECK(!steamclans::Enabled() && !steamclans::Read(kMe, clans));
	CHECK(!steamclans::Write({kMe, 1000, {1}}) && !g_call);
	SteamLeagueBoardRefresh(false);
	SteamLeagueBoardTick();
	CHECK(SteamLeagueBoardState(false).failed && !g_call);
	g_app = 752580;
	SteamLeagueBoardRefresh(true);
	SteamLeagueBoardTick();
	Complete(LeaderboardFindResult_t{});
	CHECK(SteamLeagueBoardState(true).failed && !SteamLeagueBoardState(true).loaded);
	SteamLeagueBoardRefresh(false, true);
	SteamLeagueBoardTick();
	CHECK(!SteamLeagueBoardCallback(g_call - 1, 0, nullptr, 0));
	LeaderboardFindResult_t found = {};
	found.m_hSteamLeaderboard = kBoard;
	found.m_bLeaderboardFound = 1;
	Complete(found);
	Entries();
	Entries();
	const auto first = SteamLeagueBoardState(false);
	CHECK(first.loaded && first.me.score == 1000 && first.me.id == kMe && first.top.empty());
	CHECK(!first.awaitingOpponent && !first.ownRejected);
	SteamLeagueRow win{kMe, "Me", 1016, 1, 0, 0, 1234567899876LL, {kMe + 2, 0}};
	SteamLeagueRow legacy = win;
	legacy.lastOpponents = {};
	CHECK(Valid(legacy) && !SteamLeagueBoardUpload(false, legacy));
	CHECK(!SteamLeagueBoardUpload(false, {kMe, "Me", 1000, 0, 0, 0, 42, {kMe + 2, 0}}));
	CHECK(!SteamLeagueBoardUpload(false, {kMe, "Me", 1016, 1, 0, 0, 42, {kMe, 0}}));
	CHECK(!SteamLeagueBoardUpload(true, win));
	CHECK(!SteamLeagueBoardUpload(true, {kMe, "Me", 1000, 0, 0, 0, 42, {kMe + 1, kMe + 2}}));
	win.lastGame.known = win.lastGame.won = true;
	win.lastGame.myCiv = "ImperialRome";
	win.lastGame.opponentCivs[0] = "Britain";
	win.lastGame.durationMs = 961123;
	CHECK(SteamLeagueBoardUpload(false, win));
	CHECK(!SteamLeagueBoardUpload(false, win));
	SteamLeagueBoardTick();
	Entries();
	LeaderboardScoreUploaded_t uploaded = {};
	uploaded.m_hSteamLeaderboard = kBoard;
	uploaded.m_nScore = win.score;
	uploaded.m_bSuccess = 1;
	Complete(uploaded);
	CHECK(SteamLeagueBoardState(false).uploading);
	Entries();
	CHECK(SteamLeagueBoardState(false).uploadedMatch == win.lastMatch);
	SteamLeagueBoardTick();
	Entries();
	Entries();
	const auto waiting = SteamLeagueBoardState(false);
	CHECK(waiting.loaded && waiting.awaitingOpponent && !waiting.ownRejected);
	CHECK(waiting.total == 0 && waiting.top.empty() && waiting.around.empty() && !waiting.me.rank);
	CHECK(waiting.me.score == win.score && waiting.me.lastMatch == win.lastMatch);
	g_entries.push_back({kMe + 2, "Opponent", 984, 0, 1, 2, win.lastMatch, {kMe, 0}});
	g_entries.back().lastGame.known = true;
	CHECK(SteamLeagueBoardUpload(false, win));
	SteamLeagueBoardTick();
	Entries();
	CHECK(!SteamLeagueBoardState(false).uploading && g_uploads == 1);
	SteamLeagueBoardTick();
	Entries();
	Entries();
	const auto confirmed = SteamLeagueBoardState(false);
	CHECK(confirmed.top.size() == 2 && confirmed.me.rank == 1 && !confirmed.awaitingOpponent && !confirmed.ownRejected);
	CHECK(!confirmed.top.empty() && confirmed.top.front().lastOpponents == win.lastOpponents);
	CHECK(!confirmed.top.empty() && confirmed.top.front().lastGame.myCiv == "ImperialRome");
	// Friends still go through Steam, so the first reply can arrive after the second request.
	SteamLeagueBoardPage(false, 0, 10, false, true);
	SteamLeagueBoardTick();
	SteamLeagueBoardPage(false, 0, 20, false, true);
	Entries();
	CHECK(SteamLeagueBoardState(false).pageLoading);
	SteamLeagueBoardTick();
	Entries();
	const auto friends = SteamLeagueBoardState(false);
	CHECK(friends.pageLoaded && friends.page.size() == 1 && friends.pageTotal == 1);
	CHECK(!friends.page.empty() && friends.page.front().lastOpponents == win.lastOpponents);
	CHECK(!friends.page.empty() && friends.page.front().lastGame.durationMs == 961123);
	CHECK(!friends.page.empty() && friends.page.front().lastGame.opponentCivs[0] == "Britain");
	SteamLeagueRow loss{kMe, "Me", 1000, 1, 1, 0, 1234567899877LL, {kMe + 1, 0}};
	loss.lastGame.known = true;
	CHECK(SteamLeagueBoardUpload(false, loss));
	SteamLeagueBoardTick();
	Entries();
	CHECK(SteamLeagueBoardCallback(g_call, 0, nullptr, 0));
	CHECK(SteamLeagueBoardState(false).uploadFailed && !SteamLeagueBoardState(false).uploadedMatch);
	CHECK(SteamLeagueBoardUpload(false, loss));
	SteamLeagueBoardTick();
	Complete(found);
	Entries();
	CHECK(g_uploads == 2 && SteamLeagueBoardState(false).uploadedMatch == loss.lastMatch);
	CHECK(g_entries.front().prior.size() == 1 && g_entries.front().prior.front().matchId == win.lastMatch);
}

SteamLeagueBoardView Page(int offset, int limit, bool friends = false, bool team = false)
{
	SteamLeagueBoardPage(team, offset, limit, false, friends);
	SteamLeagueBoardTick();
	if (SteamLeagueBoardState(team).pageLoading) Entries();
	const auto view = SteamLeagueBoardState(team);
	CHECK(view.pageLoaded && !view.pageLoading && !view.pageFailed);
	return view;
}

void PendingLossKeepsMyPlace()
{
	const int uploads = g_uploads;
	g_entries = PendingFourthDuel(kMe);
	SteamLeagueBoardRefresh(false, true);
	SteamLeagueBoardTick();
	Entries();
	Entries();
	const auto view = SteamLeagueBoardState(false);
	CHECK(view.loaded && !view.failed && view.awaitingOpponent && view.HasConfirmed());
	CHECK(view.me.lastMatch == 80 && view.me.losses == 1 && view.Standing().score == 1044);
	for (const auto &list : {view.top, view.around, Page(0, 10).page, Page(0, 10, true).page}) {
		CHECK(!list.empty() && list.front().id == kMe && list.front().rank == 1 && list.front().lastMatch == 70);
		CHECK(!list.empty() && list.front().wins == 3 && !list.front().losses && list.front().prior.size() == 2);
	}
	CHECK(uploads == g_uploads);
	SteamLeagueRow next{kMe, "Me", 1060, 4, 0, 0, 90, {kMe + 3, 0}, {true, true}};
	CHECK(CompareUpload(view, view.me, next, false) == Update::Write);
	auto changed = view.me;
	changed.lastMatch++;
	CHECK(CompareUpload(view, changed, next, false) == Update::Reject);
	CHECK(CompareUpload(view, next, next, false) == Update::AlreadyApplied);
	CHECK(SteamLeagueBoardUpload(false, next));
	SteamLeagueBoardTick();
	Entries();
	CHECK(g_uploads == uploads + 1 && g_entries.size() == 1 && g_entries[0].scoreBefore == 1044);
	CHECK(g_entries[0].prior.size() == 3 && g_entries[0].prior[0].matchId == 70 && !g_entries[0].losses);
	LeaderboardScoreUploaded_t uploaded = {};
	uploaded.m_hSteamLeaderboard = kBoard;
	uploaded.m_nScore = next.score;
	uploaded.m_bSuccess = 1;
	Complete(uploaded);
	Entries();
	CHECK(SteamLeagueBoardState(false).uploadedMatch == 90);
}

void ImpossibleLeaderDoesNotTakeAPlace()
{
	const int uploads = g_uploads;
	g_entries = {
		{kMe + 1, "Invalid", 1000000, 1, 0, 1, 101, {kMe + 2, 0}},
		{kMe + 2, "Leader", 1048, 3, 1, 2, 104, {kMe, 0}},
		{kMe + 3, "Friend", 1031, 2, 0, 3, 103, {kMe, 0}},
		{kMe, "Me", 986, 1, 2, 4, 104, {kMe + 2, 0}},
	};
	g_entries[1].lastGame.known = g_entries[1].lastGame.won = true;
	g_entries[1].prior.push_back({101, {kMe + 1, 0}, {true, false}});
	g_entries[3].lastGame.known = true;
	g_entries[3].prior.push_back({103, {kMe + 3, 0}, {true, false}});
	SteamLeagueBoardRefresh(false, true);
	SteamLeagueBoardTick();
	Entries();
	Entries();
	const auto view = SteamLeagueBoardState(false);
	CHECK(view.loaded && !view.loading && !view.failed && view.total == 3);
	CHECK(view.me.id == kMe && view.me.rank == 3 && view.me.score == 986);
	for (const auto *rows : {&view.top, &view.around}) {
		CHECK(rows->size() == 3);
		for (size_t i = 0; i < rows->size() && i < 3; ++i) {
			const auto &row = (*rows)[i];
			CHECK(row.rank == static_cast<int>(i + 1));
			CHECK(row.id == g_entries[i + 1].id && row.score == g_entries[i + 1].score);
		}
	}

	const auto first = Page(0, 2);
	CHECK(first.pageTotal == 3 && first.page.size() == 2 && first.page[0].id == kMe + 2 && first.page[0].rank == 1);
	CHECK(first.page.size() == 2 && first.page[1].id == kMe + 3 && first.page[1].rank == 2);
	const auto last = Page(2, 2);
	CHECK(last.pageTotal == 3 && last.page.size() == 1 && last.page[0].id == kMe && last.page[0].rank == 3);

	const auto friends = Page(0, 1, true);
	CHECK(friends.total == 3 && friends.pageTotal == 2);
	CHECK(friends.page.size() == 1 && friends.page[0].id == kMe + 3 && friends.page[0].rank == 2);
	const auto mine = Page(1, 1, true);
	CHECK(mine.pageTotal == 2 && mine.page.size() == 1 && mine.page[0].id == kMe && mine.page[0].rank == 3);
	CHECK(g_uploads == uploads && g_entries.size() == 4 && g_entries.front().score == 1000000);
	const auto shorter = Page(3, 3);
	CHECK(shorter.page.size() == 3 && shorter.page[0].rank == 1);

	// A correction for the same Steam account must take effect on the next refresh.
	g_entries[0].score = 1016;
	g_entries = {g_entries[1], g_entries[2], g_entries[0], g_entries[3]};
	for (int i = 0; i < 4; ++i) g_entries[i].rank = i + 1;
	SteamLeagueBoardRefresh(false, true);
	SteamLeagueBoardTick();
	Entries();
	Entries();
	const auto corrected = Page(0, 4);
	CHECK(corrected.total == 4 && corrected.me.rank == 4 && corrected.page.size() == 4);
	CHECK(corrected.page.size() == 4 && corrected.page[2].id == kMe + 1 && corrected.page[2].rank == 3);
	CHECK(g_uploads == uploads);

	g_entries = {
		{kMe, "Me", 1000000, 1, 0, 1, 105, {kMe + 2, 0}},
		{kMe + 2, "Leader", 1048, 3, 0, 2, 102, {kMe + 3, 0}},
		{kMe + 3, "Waiting", 1000, 1, 1, 3, 103, {kMe + 4, 0}},
	};
	g_entries[2].lastGame.known = g_entries[2].lastGame.won = true;
	g_entries[2].prior.push_back({102, {kMe + 2, 0}, {true, false}});
	SteamLeagueBoardRefresh(false, true);
	SteamLeagueBoardTick();
	Entries();
	Entries();
	const auto readOnly = SteamLeagueBoardState(false);
	CHECK(readOnly.loaded && readOnly.ownRejected && !readOnly.awaitingOpponent && !readOnly.me.rank && readOnly.me.id == kMe);
	CHECK(readOnly.top.size() == 1 && readOnly.top[0].rank == 1 && readOnly.top[0].id == kMe + 2);
	CHECK(!SteamLeagueBoardUpload(false, g_entries.front()) && g_uploads == uploads);
}

void GlobalRanksSpanSteamRequests()
{
	const int uploads = g_uploads;
	g_entries = {{kMe + 1, "Invalid", 1000000, 1, 0, 1, 101}};
	for (int rank = 2; rank <= 100; rank += 2) {
		g_entries.push_back({kMe + rank, "Winner", 1016, 2, 0, rank, 300 + rank, {kMe + rank + 1, 0}});
		g_entries.push_back({kMe + rank + 1, "Loser", 1016, 2, 1, rank + 1, 300 + rank, {kMe + rank, 0}});
	}
	// Steam splits the final pair across requests. My match is in the first player's history.
	g_entries[1].lastGame.known = g_entries[1].lastGame.won = true;
	g_entries[1].prior.push_back({202, {kMe, 0}, {true, true}});
	g_entries.push_back({kMe, "Me", 984, 0, 1, 102, 202, {kMe + 2, 0}});
	SteamLeagueBoardRefresh(false, true);
	SteamLeagueBoardTick();
	Entries();
	Entries();
	CHECK(SteamLeagueBoardState(false).loading && g_download.size() == 2);
	Entries();
	const auto view = SteamLeagueBoardState(false);
	CHECK(view.loaded && !view.loading && !view.failed && view.total == 101);
	CHECK(view.me.id == kMe && view.me.rank == 101 && !view.ownRejected && !view.awaitingOpponent);
	CHECK(!view.around.empty() && view.around.back().id == kMe && view.around.back().rank == 101);
	const auto tail = Page(98, 3);
	CHECK(tail.pageTotal == 101 && tail.page.size() == 3);
	CHECK(tail.page.size() == 3 && tail.page[0].rank == 99 && tail.page[1].rank == 100 && tail.page[2].rank == 101);
	CHECK(tail.page.size() == 3 && tail.page[0].id == kMe + 100 && tail.page[1].id == kMe + 101 && tail.page[2].id == kMe);
	CHECK(g_uploads == uploads);
}

void UnconfirmedDuelDoesNotBlockTheAccount()
{
	const int uploads = g_uploads;
	g_entries = {
		{kMe, "Me", 1016, 1, 0, 1, 77},
		{kMe + 1, "Friend", 1000, 1, 1, 2, 77, {kMe, 0}},
	};
	auto checkWaiting = [] {
		SteamLeagueBoardRefresh(false, true);
		SteamLeagueBoardTick();
		Entries();
		Entries();
		const auto view = SteamLeagueBoardState(false);
		CHECK(view.loaded && !view.failed && view.awaitingOpponent && !view.ownRejected);
		CHECK(view.me.id == kMe && view.me.score == 1016 && !view.me.rank && view.me.lastMatch == 77);
		CHECK(!view.total && view.top.empty() && view.around.empty() && view.page.empty());
	};
	checkWaiting(); // Legacy totals are readable even when the opponent was never stored.
	g_entries[0].lastOpponents[0] = kMe + 1;
	g_entries[1].lastMatch += 1LL << 32;
	checkWaiting();
	g_entries[1].lastMatch = 77;
	g_entries[1].lastOpponents[0] = kMe + 2;
	checkWaiting();
	g_entries[1].lastOpponents[0] = kMe;
	for (auto &row : g_entries) row.lastGame.known = row.lastGame.won = true;
	checkWaiting();
	const auto friends = Page(0, 10, true);
	CHECK(friends.page.empty() && friends.pageTotal == 0 && g_uploads == uploads);
}

void TeamOpponentOnAnotherSteamPage()
{
	const int uploads = g_uploads;
	g_entries = {{kMe, "Me", 1016, 1, 0, 1, 488, {kMe + 3, kMe + 4}}};
	g_entries[0].lastGame = {true, true, 0, kMe + 1};
	for (int rank = 2; rank <= 100; ++rank) {
		g_entries.push_back({kMe + 100 + rank, "Legacy", 1000, 1, 1, rank, 500 + rank});
	}
	g_entries.push_back({kMe + 4, "Opponent", 984, 0, 1, 101, 488, {kMe + 1, kMe}});
	g_entries.back().lastGame = {true, false, 0, kMe + 2};
	SteamLeagueBoardRefresh(true, true);
	SteamLeagueBoardTick();
	LeaderboardFindResult_t found = {};
	found.m_hSteamLeaderboard = kTeamBoard;
	found.m_bLeaderboardFound = 1;
	Complete(found);
	Entries();
	Entries();
	CHECK(SteamLeagueBoardState(true).loading && g_download.size() == 1);
	Entries();
	const auto waiting = SteamLeagueBoardState(true);
	CHECK(waiting.loaded && waiting.awaitingOpponent && !waiting.ownRejected && !waiting.me.rank);
	CHECK(waiting.total == 0 && waiting.top.empty() && waiting.around.empty());

	g_entries.back().lastGame.partnerId = kMe + 3;
	SteamLeagueBoardRefresh(true, true);
	SteamLeagueBoardTick();
	Entries();
	Entries();
	Entries();
	const auto confirmed = SteamLeagueBoardState(true);
	CHECK(confirmed.loaded && !confirmed.awaitingOpponent && !confirmed.ownRejected && confirmed.me.rank == 1);
	CHECK(confirmed.total == 2 && confirmed.top.size() == 2 && confirmed.around.size() == 2);
	const auto last = Page(1, 1, false, true);
	CHECK(last.pageTotal == 2 && last.page.size() == 1 && last.page[0].id == kMe + 4 && last.page[0].rank == 2);
	const auto friends = Page(0, 10, true, true);
	CHECK(friends.pageTotal == 1 && friends.page.size() == 1 && friends.page.front().id == kMe);
	CHECK(g_uploads == uploads);
}
}
#endif

int main()
{
	TestSteamReceipts();
	RestoreOnlySupportedScores();
	PreviousScoreSurvivesSteamDetails();
	OnlyUnchangedPreUpdateScoresKeepTheirRank();
	DetailsKeepTheEntireMatchId();
	RivalsDoNotChangeScoreCompatibility();
	LastMatchKeepsCivilizationsInPlayerOrder();
	InvalidSummaryNeverInvalidatesTheScore();
	IncompleteOrMalformedDetailsDoNotInitializeAnAccount();
	DuelGloryMustBeReachable();
	ExcludedDuelAccountIsIdentifiedBySteamId();
	ReplayAndConflicts();
#ifdef IMPERIVM_TEST_STEAM_BOARD
	SimulateCallbacks();
	PendingLossKeepsMyPlace();
	ImpossibleLeaderDoesNotTakeAPlace();
	GlobalRanksSpanSteamRequests();
	UnconfirmedDuelDoesNotBlockTheAccount();
	TeamOpponentOnAnotherSteamPage();
	VisibleMatchesShareSteamNames();
#endif
	return test::Summary("steamleague_board");
}
