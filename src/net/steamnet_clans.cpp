// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Imperivm Liga Steam contributors
// Part of Imperivm Resurrected. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#include "net/steamclans.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstring>
#include <memory>
#include <mutex>
#include <set>
#include <utility>
#include <vector>

#include "core/log.h"
#include "net/steamleague.h"
#include "net/steamnet_internal.h"

namespace steamclans {
namespace {
using namespace steamnet_impl;

constexpr int kPage = 100, kMaxRows = 10000;
constexpr DWORD kStepMs = 20000, kSnapshotMs = 60000;
constexpr const char *kBoard = "LS_Clans_v1";

bool Configured(const char *key, const char *fallback = "")
{
	char flag[4] = {};
	return SteamLeagueEnabled() && GetPrivateProfileStringA("SteamLeague", key, fallback, flag, sizeof(flag), IniPath().c_str()) == 1 &&
		flag[0] == '1';
}

struct Snapshot {
	uint64_t actor = 0;
	DWORD at = 0;
	Row own;
};
thread_local Snapshot t_snapshot;

enum class Step { Find, Create, Page, Check, Upload, Verify };
struct Job {
	uint64_t actor = 0;
	Row expected, update;
	std::vector<Row> rows;
	std::set<uint64_t> seen;
	int total = -1;
	SteamLeaderboard_t board = 0;
	ISteamUserStats *stats = nullptr;
	Step step = Step::Find;
	SteamAPICall_t call = 0;
	DWORD started = 0;
	bool cancelled = false, done = false, ok = false;
};

std::mutex g_clanLock;
std::condition_variable g_completion;
std::shared_ptr<Job> g_job;
std::atomic<bool> g_pending{false};

// Steam allows ten uploads in ten minutes for the whole application. Leave two slots for League results.
std::array<ULONGLONG, 8> g_uploads{};
size_t g_nextUpload = 0;

bool Run(const std::shared_ptr<Job> &job)
{
	if (!Enabled() || !job->actor || job->actor != SteamOwnId()) return false;
	std::unique_lock<std::mutex> lock(g_clanLock);
	if (g_job) return false;
	g_job = job;
	g_pending = true;
	if (!g_completion.wait_for(lock, std::chrono::seconds(90), [&] { return job->done; })) {
		// Never issue a late upload. Drain any call already sent before letting the League scheduler continue.
		job->cancelled = true;
		if (!job->call) {
			g_job.reset();
			g_pending = false;
		}
		return false;
	}
	return job->ok && job->actor == SteamOwnId();
}

void Finish(const char *error = nullptr)
{
	if (error) LogW("steam", "clan board step %d: %s", static_cast<int>(g_job->step), error);
	g_job->ok = !error;
	g_job->done = true;
	g_job.reset();
	g_pending = false;
	g_completion.notify_one();
}

bool SameAccount(const Job &j)
{
	if (j.cancelled || SteamOwnId() != j.actor || !S.SteamAPI_SteamUser_v023 || !S.SteamAPI_ISteamUser_GetSteamID ||
		!S.SteamAPI_ISteamUser_BLoggedOn) return false;
	auto *user = S.SteamAPI_SteamUser_v023();
	return user && S.SteamAPI_ISteamUser_BLoggedOn(user) && S.SteamAPI_ISteamUser_GetSteamID(user) == j.actor;
}

bool CorrectBoard(ISteamUserStats *stats, SteamLeaderboard_t handle)
{
	const char *name = S.SteamAPI_ISteamUserStats_GetLeaderboardName(stats, handle);
	return name && std::strcmp(name, kBoard) == 0 &&
		S.SteamAPI_ISteamUserStats_GetLeaderboardSortMethod(stats, handle) == k_ELeaderboardSortMethodDescending &&
		S.SteamAPI_ISteamUserStats_GetLeaderboardDisplayType(stats, handle) == k_ELeaderboardDisplayTypeNumeric;
}

void Start(Step step)
{
	Job &j = *g_job;
	j.step = step;
	j.started = GetTickCount();
	if (!SameAccount(j)) return Finish("account changed or request expired");
	switch (step) {
	case Step::Find:
		j.call = S.SteamAPI_ISteamUserStats_FindLeaderboard(j.stats, kBoard);
		break;
	case Step::Create:
		if (!Configured("Clans") || !Configured("CreateClans") || !S.SteamAPI_ISteamUserStats_FindOrCreateLeaderboard) {
			return Finish("LS_Clans_v1 missing and creation unavailable");
		}
		j.call = S.SteamAPI_ISteamUserStats_FindOrCreateLeaderboard(j.stats, kBoard,
			k_ELeaderboardSortMethodDescending, k_ELeaderboardDisplayTypeNumeric);
		break;
	case Step::Page: {
		const int offset = static_cast<int>(j.rows.size());
		j.call = S.SteamAPI_ISteamUserStats_DownloadLeaderboardEntries(j.stats, j.board, k_ELeaderboardDataRequestGlobal,
			offset + 1, offset + kPage);
		break;
	}
	case Step::Check:
	case Step::Verify: {
		CSteamID id(j.actor);
		j.call = S.SteamAPI_ISteamUserStats_DownloadLeaderboardEntriesForUsers(j.stats, j.board, &id, 1);
		break;
	}
	case Step::Upload: {
		const ULONGLONG oldest = g_uploads[g_nextUpload];
		if (oldest && GetTickCount64() - oldest < 600000) return Finish("upload budget exhausted");
		j.call = S.SteamAPI_ISteamUserStats_UploadLeaderboardScore(j.stats, j.board, k_ELeaderboardUploadScoreMethodForceUpdate,
			j.update.score, j.update.data.data(), static_cast<int>(j.update.data.size()));
		if (j.call) worker::TrackUpload();
		break;
	}
	}
	if (!j.call) Finish("Steam declined the request");
}

bool Equal(const Row &a, const Row &b)
{
	return a.id == b.id && a.score == b.score && a.data == b.data;
}

void Downloaded(const LeaderboardScoresDownloaded_t &answer)
{
	Job &j = *g_job;
	const int count = answer.m_cEntryCount;
	if (answer.m_hSteamLeaderboard != j.board || count < 0 || count > kPage) return Finish("invalid response");
	const bool page = j.step == Step::Page;
	const int offset = static_cast<int>(j.rows.size());
	bool valid = true;
	Row own;
	// Consume every entry, including after a validation failure, to release the Steam results handle.
	for (int i = 0; i < count; ++i) {
		LeaderboardEntry_t entry{};
		std::array<int32_t, k_cLeaderboardDetailsMax> words{};
		if (!S.SteamAPI_ISteamUserStats_GetDownloadedLeaderboardEntry(j.stats, answer.m_hSteamLeaderboardEntries,
			i, &entry, words.data(), static_cast<int>(words.size())) || entry.m_cDetails < 0 ||
			entry.m_cDetails > static_cast<int>(words.size())) {
			valid = false;
			continue;
		}
		Row row;
		row.id = entry.m_steamIDUser.ConvertToUint64();
		row.score = entry.m_nScore;
		row.data.assign(words.begin(), words.begin() + entry.m_cDetails);
		if (page) {
			if (!row.id || entry.m_nGlobalRank != offset + i + 1 || !j.seen.insert(row.id).second) valid = false;
			j.rows.push_back(std::move(row));
		}
		else {
			if (count != 1 || row.id != j.actor) valid = false;
			own = std::move(row);
		}
	}
	if (!valid || !SameAccount(j)) return Finish("inconsistent results or account changed");
	if (page) {
		const int total = S.SteamAPI_ISteamUserStats_GetLeaderboardEntryCount(j.stats, j.board);
		if (j.total < 0) j.total = total;
		if (total < 0 || total > kMaxRows || total != j.total || count != std::min(kPage, total - offset)) {
			return Finish("directory changed or page incomplete");
		}
		if (offset + count < total) return Start(Step::Page);
		LogI("steam", "LS_Clans_v1 directory verified: %d rows", total);
		return Finish();
	}
	if (Equal(own, j.update)) return Finish();
	if (j.step == Step::Verify) return Finish("update could not be verified");
	if (!Equal(own, j.expected)) return Finish("another session updated this account");
	Start(Step::Upload);
}
}

bool Enabled()
{
	static const bool enabled = Configured("Clans", "1");
	return enabled;
}

bool Read(uint64_t actor, std::vector<Row> &rows)
{
	rows.clear();
	t_snapshot = {};
	auto job = std::make_shared<Job>();
	job->actor = actor;
	if (!Run(job)) return false;
	rows = std::move(job->rows);
	t_snapshot.actor = actor;
	t_snapshot.at = GetTickCount();
	for (const Row &row : rows) if (row.id == actor) t_snapshot.own = row;
	return true;
}

bool Write(const Row &row)
{
	Snapshot previous = std::exchange(t_snapshot, Snapshot{});
	if (!row.id || row.id != previous.actor || GetTickCount() - previous.at > kSnapshotMs ||
		row.data.empty() || row.data.size() > k_cLeaderboardDetailsMax) return false;
	auto job = std::make_shared<Job>();
	job->actor = row.id;
	job->expected = std::move(previous.own);
	job->update = row;
	return Run(job);
}

namespace worker {
void TrackUpload()
{
	g_uploads[g_nextUpload] = GetTickCount64();
	g_nextUpload = (g_nextUpload + 1) % g_uploads.size();
}

bool Tick(bool mayStart, ISteamUserStats *(*stats)())
{
	if (!g_pending) return false;
	std::lock_guard<std::mutex> lock(g_clanLock);
	if (!g_job) return false;
	if (g_job->call) {
		if (GetTickCount() - g_job->started > kStepMs) Finish("request timed out");
	}
	else {
		if (!mayStart) return false;
		g_job->stats = stats();
		if (g_job->stats && steamnet_impl::S.SteamAPI_ISteamUserStats_GetLeaderboardName &&
			steamnet_impl::S.SteamAPI_ISteamUserStats_GetLeaderboardDisplayType) Start(Step::Find);
		else Finish("Steam app or user stats unavailable");
	}
	return g_job != nullptr;
}

bool Callback(uint64_t call, int callback, const void *data, unsigned bytes)
{
	if (!call || !g_pending) return false;
	std::lock_guard<std::mutex> lock(g_clanLock);
	if (!g_job || call != g_job->call) return false;
	Job &j = *g_job;
	if (!data) Finish("Steam I/O failure");
	else if ((j.step == Step::Find || j.step == Step::Create) &&
		callback == LeaderboardFindResult_t::k_iCallback && bytes == sizeof(LeaderboardFindResult_t)) {
		const auto &answer = *static_cast<const LeaderboardFindResult_t *>(data);
		if (!answer.m_bLeaderboardFound && !answer.m_hSteamLeaderboard && j.step == Step::Find) Start(Step::Create);
		else if (!answer.m_bLeaderboardFound || !answer.m_hSteamLeaderboard) Finish("LS_Clans_v1 unavailable");
		else if (!CorrectBoard(j.stats, answer.m_hSteamLeaderboard)) Finish("expected descending numeric LS_Clans_v1");
		else {
			j.board = answer.m_hSteamLeaderboard;
			if (j.step == Step::Create) LogI("steam", "LS_Clans_v1 ready after creation request (descending)");
			else LogI("steam", "LS_Clans_v1 found (descending)");
			Start(j.update.id ? Step::Check : Step::Page);
		}
	}
	else if (j.step == Step::Upload && callback == LeaderboardScoreUploaded_t::k_iCallback && bytes == sizeof(LeaderboardScoreUploaded_t)) {
		const auto &answer = *static_cast<const LeaderboardScoreUploaded_t *>(data);
		if (!answer.m_bSuccess || answer.m_hSteamLeaderboard != j.board || answer.m_nScore != j.update.score) Finish("upload rejected");
		else Start(Step::Verify);
	}
	else if ((j.step == Step::Page || j.step == Step::Check || j.step == Step::Verify) &&
		callback == LeaderboardScoresDownloaded_t::k_iCallback && bytes == sizeof(LeaderboardScoresDownloaded_t)) {
		Downloaded(*static_cast<const LeaderboardScoresDownloaded_t *>(data));
	}
	else Finish("unexpected Steam response");
	return true;
}
}
}
