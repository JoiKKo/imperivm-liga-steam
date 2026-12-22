// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 THIONG
// Part of Imperivm Liga Steam. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#include <algorithm>
#include <array>
#include <climits>
#include <cstdint>
#include <mutex>
#include <string>
#include <unordered_set>
#include <utility>
#include <vector>

#include "core/log.h"
#include "net/steamclans.h"
#include "net/steamleague_board.h"
#include "net/steamnet_internal.h"

namespace {
using namespace steamnet_impl;
using namespace steamleague_board;

constexpr int kHubRows = 20;
constexpr int kDuelBatch = 100;
constexpr DWORD kTimeoutMs = 20000;

struct Page {
	int offset = 0, limit = 0;
	bool around = false, friends = false;
	unsigned serial = 0;
};

struct Board {
	SteamLeagueBoardView view;
	SteamLeaderboard_t handle = 0;
	DWORD refreshed = 0;
	Page page;
	SteamLeagueRow result;
	std::vector<SteamLeagueRow> duels;
};

std::mutex g_boardLock;
Board g_boards[2];

// Only resolve the accounts on the open card. Steam may fill the persona cache after the first request.
struct MatchAccounts {
	std::array<uint64_t, 3> ids{};
	std::array<std::string, 3> names{};
	DWORD requested = 0, checked = 0;
	bool fresh = false;
};
MatchAccounts g_accounts;

void RefreshMatchAccounts()
{
	auto &o = g_accounts;
	if (!o.ids[0] || !g_steam.friends) return;
	const DWORD now = GetTickCount();
	if (!o.fresh && (now - o.requested > 10000 || now - o.checked < 500)) return;
	for (size_t i = 0; i < o.ids.size(); ++i) {
		const auto id = o.ids[i];
		if (!id || !o.names[i].empty()) continue;
		if (o.fresh) S.SteamAPI_ISteamFriends_RequestUserInformation(g_steam.friends, id, true);
		const auto name = Name(id);
		if (name != "[unknown]" && name != std::to_string(id)) o.names[i] = name;
	}
	if (o.fresh) o.requested = now;
	o.fresh = false;
	o.checked = now;
}

// Steam permits one outstanding DownloadLeaderboardEntriesForUsers and one UploadLeaderboardScore at a time.
enum class Task { Refresh, Page, Upload };
enum class Step { Find, Own, Top, Around, ReadPage, Write, Verify };
struct Request {
	bool team = false;
	Task task = Task::Refresh;
	Step step = Step::Find;
	SteamAPICall_t call = 0;
	DWORD started = 0;
	ISteamUserStats *stats = nullptr;
	Page page;
	SteamLeagueRow mine;
	std::vector<SteamLeagueRow> top;
	int scanned = 0;
	bool ownRejected = false;
	std::unordered_set<uint64_t> seen;
};
Request g_request;

ISteamUserStats *UserStats()
{
	if (!S.SteamAPI_SteamUserStats_v013 || !S.SteamAPI_ISteamUserStats_FindLeaderboard ||
		!S.SteamAPI_ISteamUserStats_GetLeaderboardEntryCount || !S.SteamAPI_ISteamUserStats_GetLeaderboardSortMethod ||
		!S.SteamAPI_ISteamUserStats_DownloadLeaderboardEntries || !S.SteamAPI_ISteamUserStats_DownloadLeaderboardEntriesForUsers ||
		!S.SteamAPI_ISteamUserStats_GetDownloadedLeaderboardEntry || !S.SteamAPI_ISteamUserStats_UploadLeaderboardScore) return nullptr;
	ISteamUtils *utils = S.SteamAPI_SteamUtils_v011();
	if (!utils || S.SteamAPI_ISteamUtils_GetAppID(utils) != 752580) return nullptr;
	return S.SteamAPI_SteamUserStats_v013();
}

void Fail(const char *reason)
{
	const Request &r = g_request;
	Board &b = g_boards[r.team];
	SteamLeagueBoardView &v = b.view;
	LogW("league", "Steam leaderboard %s, step %d: %s", BoardName(r.team), static_cast<int>(r.step), reason);
	if (r.task == Task::Refresh) {
		v.loading = v.loaded = false;
		v.failed = true;
		if (!r.team && v.pageLoading) {
			v.pageLoading = false;
			v.pageFailed = true;
		}
		b.refreshed = GetTickCount();
	}
	else if (r.task == Task::Upload) {
		v.uploading = false;
		v.uploadFailed = true;
	}
	else if (r.page.serial == b.page.serial) {
		v.pageLoading = v.pageLoaded = false;
		v.pageFailed = true;
	}
	b.handle = 0;
	g_request = {};
}

SteamAPICall_t StartCall(const Request &r, const Board &b)
{
	auto *stats = r.stats;
	switch (r.step) {
	case Step::Find:
		if (S.SteamAPI_ISteamUserStats_FindOrCreateLeaderboard &&
			GetPrivateProfileIntA("SteamLeague", "CreateBoards", 0, IniPath().c_str()) == 1) {
			return S.SteamAPI_ISteamUserStats_FindOrCreateLeaderboard(stats, BoardName(r.team),
				k_ELeaderboardSortMethodDescending, k_ELeaderboardDisplayTypeNumeric);
		}
		return S.SteamAPI_ISteamUserStats_FindLeaderboard(stats, BoardName(r.team));
	case Step::Own:
	case Step::Verify: {
		CSteamID me(g_steam.me);
		return S.SteamAPI_ISteamUserStats_DownloadLeaderboardEntriesForUsers(stats, b.handle, &me, 1);
	}
	case Step::Write: {
		const Details details = Encode(b.result);
		const auto call = S.SteamAPI_ISteamUserStats_UploadLeaderboardScore(stats, b.handle, k_ELeaderboardUploadScoreMethodForceUpdate,
			b.result.score, details.data(), DetailCount(b.result, r.team));
		if (call) steamclans::worker::TrackUpload();
		return call;
	}
	case Step::ReadPage:
		if (r.page.friends) {
			return S.SteamAPI_ISteamUserStats_DownloadLeaderboardEntries(stats, b.handle, k_ELeaderboardDataRequestFriends, 0, 0);
		}
		if (r.page.around && b.view.me.rank > 0) {
			const int before = r.page.limit / 2;
			return S.SteamAPI_ISteamUserStats_DownloadLeaderboardEntries(stats, b.handle, k_ELeaderboardDataRequestGlobalAroundUser,
				-before, r.page.limit - before - 1);
		}
		return S.SteamAPI_ISteamUserStats_DownloadLeaderboardEntries(stats, b.handle, k_ELeaderboardDataRequestGlobal,
			r.page.offset + 1, r.page.offset + r.page.limit);
	case Step::Top:
		return S.SteamAPI_ISteamUserStats_DownloadLeaderboardEntries(stats, b.handle, k_ELeaderboardDataRequestGlobal,
			r.scanned + 1, r.scanned + (r.team ? kHubRows : kDuelBatch));
	case Step::Around:
		return S.SteamAPI_ISteamUserStats_DownloadLeaderboardEntries(stats, b.handle, k_ELeaderboardDataRequestGlobalAroundUser,
			-kHubRows / 2, kHubRows / 2 - 1);
	}
	return 0;
}

void Start(Step step)
{
	Request &r = g_request;
	r.step = step;
	r.started = GetTickCount();
	r.call = StartCall(r, g_boards[r.team]);
	if (!r.call) Fail("Steam declined the request");
}

void DuelPage(Board &b, const std::vector<SteamLeagueRow> &rows)
{
	auto &v = b.view;
	const Page &p = b.page;
	v.pageTotal = static_cast<int>(rows.size());
	int start = p.offset;
	if (p.around && !p.friends && v.me.rank > 0) start = std::max(0, v.me.rank - 1 - p.limit / 2);
	if (start >= v.pageTotal) start = std::max(0, v.pageTotal - 1) / p.limit * p.limit;
	const int count = std::min(p.limit, v.pageTotal - start);
	v.page.assign(rows.begin() + start, rows.begin() + start + count);
	v.pageLoaded = true;
	v.pageLoading = v.pageFailed = false;
}

void Begin(bool team, Task task)
{
	Request &r = g_request;
	Board &b = g_boards[team];
	if (!team && task == Task::Page) {
		if (!b.view.loaded) {
			task = Task::Refresh;
			b.view.loading = true;
		}
		else if (!b.page.friends) return DuelPage(b, b.duels);
	}
	r.team = team;
	r.task = task;
	r.page = b.page;
	r.stats = UserStats();
	if (!r.stats) return Fail("the Steam app or UserStats API is unavailable");
	Start(!b.handle ? Step::Find : task == Task::Page ? Step::ReadPage : Step::Own);
}

bool ReadRows(const LeaderboardScoresDownloaded_t &answer, std::vector<SteamLeagueRow> &rows)
{
	Request &r = g_request;
	if (answer.m_hSteamLeaderboard != g_boards[r.team].handle || answer.m_cEntryCount < 0 || answer.m_cEntryCount > 10000) return false;
	bool ok = true;
	// Consume every entry so the Steam handle is released even when a score has unusable details.
	for (int i = 0; i < answer.m_cEntryCount; ++i) {
		LeaderboardEntry_t entry = {};
		Details details = {};
		if (!S.SteamAPI_ISteamUserStats_GetDownloadedLeaderboardEntry(r.stats, answer.m_hSteamLeaderboardEntries,
			i, &entry, details.data(), static_cast<int>(details.size()))) {
			ok = false;
			continue;
		}
		SteamLeagueRow row;
		row.id = entry.m_steamIDUser.ConvertToUint64();
		row.score = entry.m_nScore;
		row.rank = entry.m_nGlobalRank;
		if (row.rank <= 0 || !Decode(row, details, entry.m_cDetails, r.team)) {
			if (!r.team && row.id == g_steam.me && r.task != Task::Upload) r.ownRejected = true;
			else if (row.id == g_steam.me || r.step == Step::Own || r.step == Step::Verify) ok = false;
			continue;
		}
		row.name = Name(row.id);
		rows.push_back(std::move(row));
	}
	return ok;
}

void OnOwn(const std::vector<SteamLeagueRow> &rows)
{
	Request &r = g_request;
	Board &b = g_boards[r.team];
	SteamLeagueBoardView &v = b.view;
	if (rows.size() > 1 || (!rows.empty() && rows[0].id != g_steam.me)) return Fail("unexpected Steam user");
	if (rows.empty()) {
		r.mine = {};
		r.mine.id = g_steam.me;
		r.mine.name = Name(g_steam.me);
	}
	else r.mine = rows[0];
	if (r.task == Task::Refresh) return Start(Step::Top);

	const Update action = Compare(r.mine, b.result, r.team);
	if (action == Update::Write && r.step == Step::Own) return Start(Step::Write);
	if (action != Update::AlreadyApplied) return Fail("the score or match details do not agree");
	v.uploading = false;
	v.uploadedMatch = b.result.lastMatch;
	if (!r.team) r.mine.rank = v.me.rank;
	v.me = r.mine;
	v.loading = true;
	g_request = {};
}

// Steam ranks include discarded submissions. Use one validated ordering for the hub, pages and friends.
void OnDuels(std::vector<SteamLeagueRow> &rows, int received, int total)
{
	Request &r = g_request;
	Board &b = g_boards[0];
	auto &v = b.view;
	if (r.step == Step::ReadPage) {
		if (r.page.serial == b.page.serial) {
			for (const auto &row : rows) r.seen.insert(row.id);
			std::vector<SteamLeagueRow> friends;
			for (const auto &row : b.duels) {
				if (r.seen.count(row.id)) friends.push_back(row);
			}
			DuelPage(b, friends);
		}
		g_request = {};
		return;
	}
	for (auto &row : rows) {
		if (!r.seen.insert(row.id).second) continue;
		row.rank = static_cast<int>(r.top.size()) + 1;
		if (row.id == g_steam.me) r.mine = row;
		r.top.push_back(std::move(row));
	}
	// Advance by the number returned by Steam, including rejected rows.
	r.scanned += received;
	if (r.scanned < total) {
		if (!received || r.scanned > INT_MAX - kDuelBatch) return Fail("incomplete Steam standings");
		return Start(Step::Top);
	}
	if (r.mine.rank && !r.seen.count(r.mine.id)) return Fail("own entry disappeared during refresh");
	b.duels = std::move(r.top);
	v.total = static_cast<int>(b.duels.size());
	v.ownRejected = SteamDuelExcluded(g_steam.me) || (r.ownRejected && !r.mine.rank);
	v.me = std::move(r.mine);
	v.top.assign(b.duels.begin(), b.duels.begin() + std::min(kHubRows, v.total));
	const int start = std::max(0, v.me.rank - 1 - kHubRows / 2);
	v.around.assign(b.duels.begin() + start, b.duels.begin() + start + std::min(kHubRows, v.total - start));
	v.loading = v.failed = false;
	v.loaded = true;
	if (v.pageLoaded || v.pageLoading) {
		if (b.page.friends) {
			v.pageLoaded = false;
			v.pageLoading = true;
		}
		else DuelPage(b, b.duels);
	}
	b.refreshed = GetTickCount();
	g_request = {};
}

void OnRows(const LeaderboardScoresDownloaded_t &answer)
{
	Request &r = g_request;
	Board &b = g_boards[r.team];
	SteamLeagueBoardView &v = b.view;
	std::vector<SteamLeagueRow> rows;
	if (!ReadRows(answer, rows)) return Fail("invalid leaderboard response");
	if (r.step == Step::Own || r.step == Step::Verify) return OnOwn(rows);
	const int total = S.SteamAPI_ISteamUserStats_GetLeaderboardEntryCount(r.stats, b.handle);
	if (total < 0) return Fail("could not read leaderboard size");
	if (!r.team) return OnDuels(rows, answer.m_cEntryCount, total);
	if (r.step == Step::ReadPage) {
		if (b.page.serial == r.page.serial) {
			if (r.page.friends) {
				v.pageTotal = static_cast<int>(rows.size());
				const int start = std::min(v.pageTotal, r.page.offset);
				const int end = std::min(v.pageTotal, start + r.page.limit);
				v.page.assign(rows.begin() + start, rows.begin() + end);
			}
			else {
				v.pageTotal = total;
				v.page = std::move(rows);
			}
			v.pageLoaded = true;
			v.pageLoading = false;
			v.total = total;
		}
	}
	else {
		if (r.step == Step::Top) {
			r.top = rows;
			if (r.mine.rank > kHubRows / 2) return Start(Step::Around);
		}
		v.total = total;
		v.me = std::move(r.mine);
		v.top = std::move(r.top);
		v.around = std::move(rows);
		v.loading = v.failed = false;
		v.loaded = true;
		b.refreshed = GetTickCount();
	}
	g_request = {};
}
}

SteamLeagueBoardView SteamLeagueBoardState(bool team)
{
	std::lock_guard<std::mutex> lock(g_boardLock);
	return g_boards[team].view;
}

std::array<std::string, 3> SteamLeagueMatchNames(const std::array<uint64_t, 3> &ids)
{
	std::lock_guard<std::mutex> lock(g_boardLock);
	if (ids != g_accounts.ids) {
		g_accounts = {};
		g_accounts.ids = ids;
		g_accounts.fresh = true;
	}
	return g_accounts.names;
}

void SteamLeagueBoardRefresh(bool team, bool force)
{
	std::lock_guard<std::mutex> lock(g_boardLock);
	Board &b = g_boards[team];
	SteamLeagueBoardView &v = b.view;
	if (v.loading || (!force && (v.loaded || v.failed) && GetTickCount() - b.refreshed < (v.failed ? 10000u : 60000u))) return;
	v.loading = SteamOnlineReady();
	v.failed = !v.loading;
	if (v.failed) {
		v.loaded = false;
		b.refreshed = GetTickCount();
	}
}

void SteamLeagueBoardPage(bool team, int offset, int limit, bool aroundMe, bool friends)
{
	std::lock_guard<std::mutex> lock(g_boardLock);
	Board &b = g_boards[team];
	SteamLeagueBoardView &v = b.view;
	b.page = {std::clamp(offset, 0, 2147483500), std::clamp(limit, 1, 100), aroundMe, friends, b.page.serial + 1};
	v.page.clear();
	v.pageLoaded = false;
	v.pageLoading = SteamOnlineReady();
	v.pageFailed = !v.pageLoading;
}

bool SteamLeagueBoardUpload(bool team, const SteamLeagueRow &result)
{
	if (!steamleague_board::Valid(result, team) || result.id != SteamOwnId()) return false;
	std::lock_guard<std::mutex> lock(g_boardLock);
	Board &b = g_boards[team];
	SteamLeagueBoardView &v = b.view;
	if (v.uploading || v.ownRejected) return false;
	b.result = result;
	v.uploadedMatch = 0;
	v.uploading = true;
	v.uploadFailed = false;
	return true;
}

void SteamLeagueBoardTick()
{
	std::lock_guard<std::mutex> lock(g_boardLock);
	RefreshMatchAccounts();
	if (g_request.call) {
		if (GetTickCount() - g_request.started > kTimeoutMs) Fail("timeout");
		return;
	}
	if (steamclans::worker::Tick(!g_boards[0].view.uploading && !g_boards[1].view.uploading, UserStats)) return;
	for (const Task task : {Task::Upload, Task::Refresh, Task::Page}) {
		for (bool team : {false, true}) {
			const SteamLeagueBoardView &v = g_boards[team].view;
			if (task == Task::Upload ? v.uploading : task == Task::Refresh ? v.loading : v.pageLoading) return Begin(team, task);
		}
	}
}

bool SteamLeagueBoardCallback(uint64_t call, int callback, const void *data, unsigned bytes)
{
	std::lock_guard<std::mutex> lock(g_boardLock);
	Request &r = g_request;
	if (!call || r.call != call) return steamclans::worker::Callback(call, callback, data, bytes);
	Board &b = g_boards[r.team];
	if (!data) Fail("Steam I/O failure");
	else if (r.step == Step::Find && callback == LeaderboardFindResult_t::k_iCallback && bytes == sizeof(LeaderboardFindResult_t)) {
		const auto &answer = *static_cast<const LeaderboardFindResult_t *>(data);
		if (!answer.m_bLeaderboardFound || !answer.m_hSteamLeaderboard) Fail("leaderboard not found");
		else if (steamnet_impl::S.SteamAPI_ISteamUserStats_GetLeaderboardSortMethod(r.stats, answer.m_hSteamLeaderboard) !=
			k_ELeaderboardSortMethodDescending) Fail("the leaderboard must use descending order");
		else {
			b.handle = answer.m_hSteamLeaderboard;
			Start(r.task == Task::Page ? Step::ReadPage : Step::Own);
		}
	}
	else if (r.step == Step::Write && callback == LeaderboardScoreUploaded_t::k_iCallback && bytes == sizeof(LeaderboardScoreUploaded_t)) {
		const auto &answer = *static_cast<const LeaderboardScoreUploaded_t *>(data);
		if (!answer.m_bSuccess || answer.m_hSteamLeaderboard != b.handle || answer.m_nScore != b.result.score) Fail("score submission rejected");
		else Start(Step::Verify);
	}
	else if (r.step != Step::Find && r.step != Step::Write && callback == LeaderboardScoresDownloaded_t::k_iCallback &&
		bytes == sizeof(LeaderboardScoresDownloaded_t)) OnRows(*static_cast<const LeaderboardScoresDownloaded_t *>(data));
	else Fail("unexpected Steam result");
	return true;
}
