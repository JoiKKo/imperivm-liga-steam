// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 THIONG
// Part of Imperivm Resurrected. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#ifdef IMPERIVM_TEST_STEAM_BOARD
#include "net/steamclans.h"
#include "net/steamnet_internal.h"
#endif
#include "check.h"

#include "net/steamleague_board.h"

namespace {
using namespace steamleague_board;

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
std::string Name(uint64 id) { return std::to_string(id); }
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
SteamAPICall_t g_call = 0;
int g_uploads = 0;
uint32 g_app = 0;
SteamLeagueRow g_entry;

void FakeSteam()
{
	g_steam.me = kMe;
	S.SteamAPI_SteamUserStats_v013 = [] { return reinterpret_cast<ISteamUserStats *>(&g_steam); };
	S.SteamAPI_SteamUtils_v011 = [] { return reinterpret_cast<ISteamUtils *>(&g_steam); };
	S.SteamAPI_ISteamUtils_GetAppID = [](ISteamUtils *) { return g_app; };
	S.SteamAPI_ISteamUserStats_FindLeaderboard = [](ISteamUserStats *, const char *) { return ++g_call; };
	S.SteamAPI_ISteamUserStats_GetLeaderboardEntryCount = [](ISteamUserStats *, SteamLeaderboard_t) { return g_entry.id ? 1 : 0; };
	S.SteamAPI_ISteamUserStats_GetLeaderboardSortMethod = [](ISteamUserStats *, SteamLeaderboard_t) {
		return k_ELeaderboardSortMethodDescending;
	};
	S.SteamAPI_ISteamUserStats_DownloadLeaderboardEntriesForUsers = [](ISteamUserStats *, SteamLeaderboard_t, CSteamID *users, int n) {
		CHECK(n == 1 && users[0].ConvertToUint64() == kMe);
		return ++g_call;
	};
	S.SteamAPI_ISteamUserStats_DownloadLeaderboardEntries = [](ISteamUserStats *, SteamLeaderboard_t,
		ELeaderboardDataRequest, int, int) { return ++g_call; };
	S.SteamAPI_ISteamUserStats_GetDownloadedLeaderboardEntry = [](ISteamUserStats *, SteamLeaderboardEntries_t, int i,
		LeaderboardEntry_t *entry, int32 *out, int size) {
		if (i != 0 || !g_entry.id || size < DetailCount(g_entry, false)) return false;
		entry->m_steamIDUser = CSteamID(g_entry.id);
		entry->m_nScore = g_entry.score;
		entry->m_nGlobalRank = 1;
		entry->m_cDetails = DetailCount(g_entry, false);
		const Details details = Encode(g_entry);
		for (int j = 0; j < entry->m_cDetails; ++j) out[j] = details[j];
		return true;
	};
	S.SteamAPI_ISteamUserStats_UploadLeaderboardScore = [](ISteamUserStats *, SteamLeaderboard_t board,
		ELeaderboardUploadScoreMethod method, int32 score, const int32 *details, int n) {
		CHECK(board == kBoard && method == k_ELeaderboardUploadScoreMethodForceUpdate && (n == 5 || n == 6 || n == kDuelCount));
		g_entry = {kMe, "Me", score};
		Details copy = {};
		for (int i = 0; i < n; ++i) copy[i] = details[i];
		CHECK(Decode(g_entry, copy, n));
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
	answer.m_hSteamLeaderboard = kBoard;
	answer.m_cEntryCount = g_entry.id ? 1 : 0;
	Complete(answer);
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
	SteamLeagueRow win{kMe, "Me", 1016, 1, 0, 0, 1234567899876LL, {kMe + 1, 0}};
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
	CHECK(SteamLeagueBoardState(false).top.size() == 1);
	CHECK(SteamLeagueBoardState(false).top.front().lastOpponents == win.lastOpponents);
	CHECK(SteamLeagueBoardState(false).top.front().lastGame.myCiv == "ImperialRome");
	CHECK(SteamLeagueBoardUpload(false, win));
	SteamLeagueBoardTick();
	Entries();
	CHECK(!SteamLeagueBoardState(false).uploading && g_uploads == 1);
	SteamLeagueBoardTick();
	Entries();
	Entries();
	SteamLeagueBoardPage(false, 0, 10, false);
	SteamLeagueBoardTick();
	SteamLeagueBoardPage(false, 0, 20, false);
	Entries();
	CHECK(SteamLeagueBoardState(false).pageLoading);
	SteamLeagueBoardTick();
	Entries();
	CHECK(SteamLeagueBoardState(false).pageLoaded && SteamLeagueBoardState(false).page.size() == 1);
	CHECK(SteamLeagueBoardState(false).page.front().lastOpponents == win.lastOpponents);
	CHECK(SteamLeagueBoardState(false).page.front().lastGame.durationMs == 961123);
	CHECK(SteamLeagueBoardState(false).page.front().lastGame.opponentCivs[0] == "Britain");
	const SteamLeagueRow loss{kMe, "Me", 1000, 1, 1, 0, 1234567899877LL};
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
}
}
#endif

int main()
{
	DetailsKeepTheEntireMatchId();
	RivalsDoNotChangeScoreCompatibility();
	LastMatchKeepsCivilizationsInPlayerOrder();
	InvalidSummaryNeverInvalidatesTheScore();
	IncompleteOrMalformedDetailsDoNotInitializeAnAccount();
	ReplayAndConflicts();
#ifdef IMPERIVM_TEST_STEAM_BOARD
	SimulateCallbacks();
#endif
	return test::Summary("steamleague_board");
}
