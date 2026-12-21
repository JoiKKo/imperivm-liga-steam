// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Imperivm Liga Steam contributors
// Part of Imperivm Resurrected. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#include "net/steamnet_internal.h"
#include "check.h"

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <string>
#include <thread>
#include <vector>

#include "net/steamclans.h"
#include "net/steamleague_board.h"

namespace steamnet_impl {
SteamFns S;
SteamHandles g_steam;
std::string settings;
std::string Name(uint64 id) { return std::to_string(id); }
std::string IniPath() { return settings; }
}
void LogI(const char *, const char *, ...) {}
void LogW(const char *, const char *, ...) {}
bool SteamOnlineReady() { return true; }
uint64_t SteamOwnId() { return steamnet_impl::g_steam.me; }

namespace {
using namespace steamnet_impl;
using steamclans::Row;

constexpr uint64_t kMe = 76561198000000005ull;
constexpr SteamLeaderboard_t kHandle = 37;
enum class Call { None, Find, Create, Page, Own, Upload };
enum class Fault { None, Offline, Io, Name, Sort, Display, Partial, Concurrent, SwitchAccount, StaleReadback };
Call pending = Call::None;
Fault fault = Fault::None;
SteamAPICall_t serial = 0;
uint64_t user = kMe;
uint32 app = 752580;
int creates = 0, uploads = 0, pages = 0, first = 0, count = 0;
bool exists = false;
std::vector<Row> records;

SteamAPICall_t Schedule(Call call)
{
	CHECK(pending == Call::None);
	pending = call;
	return ++serial;
}

void MockSteam()
{
	g_steam.me = kMe;
	S.SteamAPI_SteamUser_v023 = [] { return reinterpret_cast<ISteamUser *>(&g_steam); };
	S.SteamAPI_ISteamUser_GetSteamID = [](ISteamUser *) -> uint64_steamid { return user; };
	S.SteamAPI_ISteamUser_BLoggedOn = [](ISteamUser *) { return fault != Fault::Offline; };
	S.SteamAPI_SteamUserStats_v013 = [] { return reinterpret_cast<ISteamUserStats *>(&g_steam); };
	S.SteamAPI_SteamUtils_v011 = [] { return reinterpret_cast<ISteamUtils *>(&g_steam); };
	S.SteamAPI_ISteamUtils_GetAppID = [](ISteamUtils *) { return app; };
	S.SteamAPI_ISteamUserStats_FindLeaderboard = [](ISteamUserStats *, const char *name) {
		CHECK(std::string(name) == "LS_Clans_v1");
		return Schedule(Call::Find);
	};
	S.SteamAPI_ISteamUserStats_FindOrCreateLeaderboard = [](ISteamUserStats *, const char *name, ELeaderboardSortMethod sort,
		ELeaderboardDisplayType display) {
		CHECK(!exists && std::string(name) == "LS_Clans_v1");
		CHECK(sort == k_ELeaderboardSortMethodDescending && display == k_ELeaderboardDisplayTypeNumeric);
		++creates;
		return Schedule(Call::Create);
	};
	S.SteamAPI_ISteamUserStats_GetLeaderboardSortMethod = [](ISteamUserStats *, SteamLeaderboard_t) {
		return fault == Fault::Sort ? k_ELeaderboardSortMethodAscending : k_ELeaderboardSortMethodDescending;
	};
	S.SteamAPI_ISteamUserStats_GetLeaderboardName = [](ISteamUserStats *, SteamLeaderboard_t) {
		return fault == Fault::Name ? "wrong" : "LS_Clans_v1";
	};
	S.SteamAPI_ISteamUserStats_GetLeaderboardDisplayType = [](ISteamUserStats *, SteamLeaderboard_t) {
		return fault == Fault::Display ? k_ELeaderboardDisplayTypeTimeSeconds : k_ELeaderboardDisplayTypeNumeric;
	};
	S.SteamAPI_ISteamUserStats_GetLeaderboardEntryCount = [](ISteamUserStats *, SteamLeaderboard_t) {
		return static_cast<int>(records.size());
	};
	S.SteamAPI_ISteamUserStats_DownloadLeaderboardEntries = [](ISteamUserStats *, SteamLeaderboard_t board,
		ELeaderboardDataRequest mode, int from, int to) {
		CHECK(board == kHandle && mode == k_ELeaderboardDataRequestGlobal && from >= 1 && to - from == 99);
		first = from - 1;
		count = std::min(100, static_cast<int>(records.size()) - first);
		if (first && count && fault == Fault::Partial) --count;
		++pages;
		return Schedule(Call::Page);
	};
	S.SteamAPI_ISteamUserStats_DownloadLeaderboardEntriesForUsers = [](ISteamUserStats *, SteamLeaderboard_t board, CSteamID *ids, int n) {
		CHECK(board == kHandle && n == 1 && ids[0].ConvertToUint64() == kMe);
		first = 0;
		count = records.empty() ? 0 : 1;
		if (fault == Fault::Concurrent && count) ++records.front().data.front();
		if (fault == Fault::SwitchAccount) user = kMe + 1;
		return Schedule(Call::Own);
	};
	S.SteamAPI_ISteamUserStats_GetDownloadedLeaderboardEntry = [](ISteamUserStats *, SteamLeaderboardEntries_t, int i,
		LeaderboardEntry_t *entry, int32 *out, int size) {
		if (i < 0 || i >= count) return false;
		const Row &row = records[first + i];
		entry->m_steamIDUser = CSteamID(row.id);
		entry->m_nScore = row.score;
		entry->m_nGlobalRank = first + i + 1;
		entry->m_cDetails = static_cast<int>(row.data.size());
		if (size < entry->m_cDetails) return false;
		std::copy(row.data.begin(), row.data.end(), out);
		return true;
	};
	S.SteamAPI_ISteamUserStats_UploadLeaderboardScore = [](ISteamUserStats *, SteamLeaderboard_t board,
		ELeaderboardUploadScoreMethod method, int32 score, const int32 *data, int n) {
		CHECK(board == kHandle && method == k_ELeaderboardUploadScoreMethodForceUpdate && score == 1000 && n > 0 && n <= 64);
		++uploads;
		if (records.empty()) records.push_back({kMe, score});
		if (fault != Fault::StaleReadback) records.front().data.assign(data, data + n);
		return Schedule(Call::Upload);
	};
}

template <class Answer>
void Complete(const Answer &answer)
{
	CHECK(SteamLeagueBoardCallback(serial, Answer::k_iCallback, &answer, sizeof(answer)));
}

void Dispatch()
{
	const Call call = pending;
	pending = Call::None;
	if (call == Call::None) return;
	CHECK(!SteamLeagueBoardCallback(serial + 1, 0, nullptr, 0));
	if (call == Call::Find && fault == Fault::Io) {
		CHECK(SteamLeagueBoardCallback(serial, 0, nullptr, 0));
	}
	else if (call == Call::Find || call == Call::Create) {
		if (call == Call::Create) exists = true;
		LeaderboardFindResult_t answer{};
		answer.m_bLeaderboardFound = exists;
		answer.m_hSteamLeaderboard = exists ? kHandle : 0;
		Complete(answer);
	}
	else if (call == Call::Upload) {
		LeaderboardScoreUploaded_t answer{};
		answer.m_bSuccess = 1;
		answer.m_nScore = 1000;
		answer.m_hSteamLeaderboard = kHandle;
		Complete(answer);
	}
	else {
		LeaderboardScoresDownloaded_t answer{};
		answer.m_hSteamLeaderboard = kHandle;
		answer.m_cEntryCount = count;
		Complete(answer);
	}
}

template <class F>
bool Run(F action)
{
	std::atomic<bool> done{false};
	bool ok = false;
	std::thread worker([&] {
		ok = action();
		done = true;
	});
	while (!done) {
		SteamLeagueBoardTick();
		Dispatch();
		Sleep(1);
	}
	worker.join();
	CHECK(pending == Call::None);
	return ok;
}

void Exercise()
{
	MockSteam();
	CHECK(steamclans::Enabled());
	std::vector<Row> rows;
	const auto read = [&] { return steamclans::Read(kMe, rows); };
	Row next{kMe, 1000, {14, 6, 8}};
	const auto edit = [&] { return read() && steamclans::Write(next); };
	CHECK(!steamclans::Read(kMe + 1, rows));
	CHECK(!steamclans::Write(next));
	app = 0;
	CHECK(!Run(read) && serial == 0);
	app = 752580;
	fault = Fault::Offline;
	CHECK(!Run(read) && serial == 0);
	fault = Fault::None;
	CHECK(!Run(read) && !creates);
	CHECK(WritePrivateProfileStringA("SteamLeague", "Clans", "1", settings.c_str()));
	CHECK(WritePrivateProfileStringA("SteamLeague", "CreateClans", "1", settings.c_str()));
	fault = Fault::Io;
	CHECK(!Run(read) && !creates);
	fault = Fault::None;
	CHECK(Run(read) && rows.empty() && creates == 1);
	for (Fault mismatch : {Fault::Name, Fault::Sort, Fault::Display}) {
		fault = mismatch;
		CHECK(!Run(read) && creates == 1);
	}
	fault = Fault::None;
	CHECK(Run(edit) && uploads == 1 && records.size() == 1);
	CHECK(Run(edit) && uploads == 1);
	next.data = {2, 4};
	fault = Fault::SwitchAccount;
	CHECK(!Run(edit) && uploads == 1);
	user = kMe;
	fault = Fault::Concurrent;
	CHECK(!Run(edit) && uploads == 1);
	fault = Fault::StaleReadback;
	CHECK(!Run(edit) && uploads == 2);
	fault = Fault::None;
	CHECK(Run(edit) && uploads == 3 && records.front().data == next.data);
	next.id = kMe + 1;
	CHECK(!Run(edit) && uploads == 3);
	next.id = kMe;
	next.data.resize(65);
	CHECK(!Run(edit) && uploads == 3);
	next.data.resize(64);
	CHECK(Run(edit) && uploads == 4);
	for (int i = 1; i < 104; ++i) records.push_back({kMe + i, 1000, {i}});
	pages = 0;
	CHECK(Run(read) && rows.size() == 104 && pages == 2 && rows.back().id == kMe + 103);
	fault = Fault::Partial;
	CHECK(!Run(read) && rows.empty());
	fault = Fault::None;
	records.back().id = kMe;
	CHECK(!Run(read) && rows.empty());
	records.resize(1);
	for (int i = 0; i < 4; ++i) steamclans::worker::TrackUpload();
	next.data = {1};
	CHECK(!Run(edit) && uploads == 4 && creates == 1);
}
}

int main()
{
	char dir[MAX_PATH] = {}, path[MAX_PATH] = {};
	if (!GetTempPathA(MAX_PATH, dir) || !GetTempFileNameA(dir, "lsc", 0, path)) return 1;
	steamnet_impl::settings = path;
	test::WriteFile(path, "[SteamLeague]\r\nCreateBoards=1\r\n");
	Exercise();
	CHECK(DeleteFileA(path));
	return test::Summary("steamclans");
}
