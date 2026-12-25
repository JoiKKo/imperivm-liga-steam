// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 THIONG
// Part of Imperivm Liga Steam. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#ifdef IMPERIVM_STEAM_LEAGUE
#define NOMINMAX
#include "core/telemetry.h"
#include <windows.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <cstdint>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <utility>
#include <vector>
#include "core/json.h"
#include "core/league.h"
#include "core/leagueranked.h"
#include "core/leagueteam.h"
#include "core/log.h"
#include "mods/mods.h"
#include "game/gamestats.h"
#include "game/gametypes.h"
#include "net/leagueclient.h"
#include "net/leagueclient_internal.h"
#include "net/steamleague_archive.h"
#include "net/steamleague_board.h"
#include "net/steamleague_evidence.h"
#include "net/steamleague_queue.h"
#include "net/steamleague_rules.h"
#include "net/steamnet.h"

using namespace leagueclient_impl;

namespace {

using Phase = LeagueRankedPhase;

struct Record {
	Json games = Json::MakeArray();
	std::map<int64_t, SteamLeagueRow> confirmed;
	steamleague_board::Archive observed;
	std::shared_ptr<const std::vector<SteamLeagueRow>> reports;
	SteamLeagueRow pending;
	int64_t retryAt = 0, checkOpponentAt = 0;
	int refreshes = 0;
};

struct Session {
	std::string own, name, path;
	Record records[2];
	LeagueRankedView view;
	LeagueMatchTicket active;
	int64_t pendingAtJoin = 0;
	int64_t lastTick = 0, lastSaved = 0, rejoinUntil = 0;
	int ready = -1;
	bool joiningRoom = false, forfeitOnExpiry = false;
	std::shared_ptr<const LeagueMeView> profile = std::make_shared<const LeagueMeView>();
};

std::mutex g_mx;
Session g;
std::atomic<int64_t> g_clockBase{0};

void Save()
{
	Json j = Json::MakeObject();
	j.Set("steamId", Json::MakeString(g.own));
	for (bool team : {false, true}) {
		const Record &r = g.records[team];
		Json q = Json::MakeObject();
		q.Set("history", r.games);
		if (r.pending.lastMatch) {
			q.Set("match", Json::MakeString(std::to_string(r.pending.lastMatch)));
			q.Set("wins", Json::MakeNumber(r.pending.wins));
			q.Set("losses", Json::MakeNumber(r.pending.losses));
			q.Set("score", Json::MakeNumber(r.pending.score));
		}
		j.Set(team ? "2v2" : "1v1", q);
	}
	if (g.active.startedAt) {
		j.Set("active", steamleague::SaveTicket(g.active));
		if (g.pendingAtJoin) j.Set("pendingAtJoin", Json::MakeString(std::to_string(g.pendingAtJoin)));
		j.Set("forfeitOnExpiry", Json::MakeBool(g.forfeitOnExpiry));
		j.Set("rejoinUntil", Json::MakeNumber(static_cast<double>(g.rejoinUntil ? g.rejoinUntil : NowMs() + kLeagueTeamDropWaitMs)));
	}
	if (!WriteJsonFile(g.path, j)) LogW("league", "Steam League could not save match history and pending scores");
	g.lastSaved = TickMs();
}

void History()
{
	auto &v = g.view;
	const auto &games = g.records[LeagueQueueIsTeam(v.queue)].games.arr;
	auto history = std::make_shared<std::vector<LeagueHistoryGame>>();
	history->reserve(games.size());
	for (const auto &entry : games) {
		LeagueHistoryGame game;
		if (LeagueParseHistoryGame(entry, game)) history->push_back(std::move(game));
	}
	v.recent.assign(history->begin(), history->begin() + std::min<size_t>(history->size(), kLeagueRecentGames));
	v.steamHistory = std::move(history);
	v.recentLoaded = v.historyLoaded = true;
}

void Idle(bool cancel)
{
	auto &v = g.view;
	if (cancel && v.matchId) v.calledOff = v.matchId;
	v.phase = Phase::Idle;
	v.found = {};
	v.me = v.opponent = {};
	v.ticket = {};
	v.matchId = v.since = 0;
	v.searching = 0;
	v.window = {};
	v.ticketLoaded = v.roomRegistered = v.startedHere = v.answering = v.host = false;
	g.rejoinUntil = 0;
	g.forfeitOnExpiry = false;
	g.ready = -1;
	g.joiningRoom = false;
	g.pendingAtJoin = 0;
	g.active = {};
}

void ShowTicket()
{
	auto &v = g.view;
	v.matchId = g.active.id;
	v.ticketLoaded = true;
	v.ticket = g.active;
	v.searchQueue = g.active.queue;
	v.startedHere = g.active.startedAt != 0;
	v.roomRegistered = !g.active.lobby.empty();
	v.host = g.active.host == g.own;
	if (v.phase == Phase::Found || v.phase == Phase::Accepted) LeagueHideRivals(v.found, v.ticket, g.own);
	if (const auto *me = LeagueTicketCard(v.ticket, g.own)) v.me = *me;
	v.opponent = v.ticket.opponent;
}

void RestoreMatch(const Json &j)
{
	const Json *active = j.Get("active");
	const int64_t until = j.GetInt64("rejoinUntil"), now = NowMs();
	if (!active || until <= 0 || until > now + kLeagueTeamDropWaitMs) return;
	// Old saves and incomplete reports do not establish an abandonment.
	const bool forfeit = j.GetBool("forfeitOnExpiry");
	if (!forfeit && until <= now) return;

	// Profiles may still be mounting. The deadline belongs to the account, even after a profile change.
	const auto content = active->GetString("content");
	if (content.empty()) return;
	auto ticket = steamleague::RestoreTicket(*active, g.own, content);
	if (!ticket.id || ticket.startedAt > until - kLeagueTeamDropWaitMs) return;
	const auto &record = g.records[LeagueQueueIsTeam(ticket.queue)];
	if (record.pending.lastMatch) return;
	const auto id = std::to_string(ticket.id);
	for (const auto &game : record.games.arr) {
		if (game.GetString("id") == id) return;
	}
	g.active = std::move(ticket);
	g.pendingAtJoin = static_cast<int64_t>(steamqueue::Number(j.GetString("pendingAtJoin")));
	g.rejoinUntil = until;
	g.forfeitOnExpiry = forfeit;
	g.view.phase = Phase::Playing;
	g.view.queue = g.active.queue;
	ShowTicket();
}

// A pending upload and its history survive a restart together. Keep the civilizations in the report's order.
void ReadLastGame(SteamLeagueRow &row, const Json &game, bool team)
{
	using namespace steamleague_board;
	const auto *rivals = game.Get("opponents");
	if (!rivals || rivals->type != Json::Array || rivals->arr.size() != (team ? 2u : 1u)) return;
	for (size_t i = 0; i < rivals->arr.size(); ++i)
		row.lastOpponents[i] = steamqueue::Number(rivals->arr[i].GetString("steamId"));
	if (!OpponentsValid(row, team)) {
		row.lastOpponents = {};
		return;
	}
	if (game.GetFlag("won") < 0) return;
	auto &last = row.lastGame;
	last.known = true;
	last.won = game.GetBool("won");
	last.map = kMaps[Token(kMaps, game.GetString("map"))];
	last.endedBy = kEndings[Token(kEndings, game.GetString("endedBy"))];
	const auto civ = [](const std::string &id) { return CivValid(id) ? id : std::string(); };
	last.myCiv = civ(game.GetString("myCiv"));
	for (size_t i = 0; i < rivals->arr.size(); ++i)
		last.opponentCivs[i] = civ(rivals->arr[i].GetString("civ"));
	if (const auto *partner = game.Get("partner"); team && partner) {
		const auto id = steamqueue::Number(partner->GetString("steamId"));
		if (PartnerValid(row, id)) {
			last.partnerId = id;
			last.partnerCiv = civ(partner->GetString("civ"));
		}
	}
	// Older forfeits after a disconnect stored the reconnect deadline as game time, with no civilizations.
	const bool timedOut = last.endedBy == "surrender" && last.myCiv.empty() && last.partnerCiv.empty() &&
		last.opponentCivs[0].empty() && last.opponentCivs[1].empty();
	const int duration = game.GetInt("durationMs");
	if (!timedOut && duration > 0 && duration <= kDayMs) last.durationMs = static_cast<uint32_t>(duration);
}

void Load(const std::string &own, const std::string &name)
{
	g = {};
	g.own = own;
	g.name = name;
	g.view.linked = true;
	g.view.seasonLoaded = true;
	g.view.season = steamleague::Season();
	g.view.lang = LangCode();
	g.path = SteamLeagueFile(own);
	Json j;
	if (ReadJsonFile(g.path, j) && j.GetString("steamId") == own) {
		for (bool team : {false, true}) {
			auto &r = g.records[team];
			const Json *q = j.Get(team ? "2v2" : "1v1");
			if (!q) continue;
			if (auto *h = q->Get("history"); h && h->type == Json::Array && h->arr.size() <= 500) r.games = *h;
			for (const auto &entry : r.games.arr) {
				if (entry.GetString("result") != (entry.GetBool("won") ? "win" : "loss")) continue;
				SteamLeagueRow saved;
				saved.id = steamqueue::Number(own);
				saved.lastMatch = static_cast<int64_t>(steamqueue::Number(entry.GetString("id")));
				if (saved.lastMatch <= 0) continue;
				ReadLastGame(saved, entry, team);
				if (saved.lastGame.known) r.confirmed.emplace(saved.lastMatch, std::move(saved));
			}
			SteamLeagueRow next;
			next.id = SteamOwnId();
			next.score = q->GetInt("score", -1);
			next.wins = q->GetInt("wins", -1);
			next.losses = q->GetInt("losses", -1);
			next.lastMatch = static_cast<int64_t>(steamqueue::Number(q->GetString("match")));
			if (steamleague_board::Valid(next, team) && !r.games.arr.empty() && r.games.arr.front().GetString("id") == q->GetString("match")) {
				ReadLastGame(next, r.games.arr.front(), team);
				if (steamleague_board::HasOpposition(next, team)) r.pending = next;
			}
		}
		RestoreMatch(j);
	}
	History();
}

// Reorder a report by Steam ID. A local confirmed record also has the participants that Steam omitted before 1.0.2.
bool Participant(const SteamLeagueRow &source, uint64_t id, bool team, std::array<uint64_t, 2> &rivals, LeagueLastMatch &out)
{
	if (!steamleague_board::OpponentsValid(source, team)) return false;
	auto ids = source.lastOpponents;
	auto game = source.lastGame;
	if (source.id != id && !team) {
		if (ids[0] != id) return false;
		ids[0] = source.id;
		std::swap(game.myCiv, game.opponentCivs[0]);
		if (game.known) game.won = !game.won;
	}
	else if (source.id != id) {
		// In 2v2 a player can leave a winning team and lose. A teammate's result does not establish theirs.
		if (!steamleague_board::PartnerValid(source, game.partnerId)) return false;
		game.known = game.won = false;
		if (game.partnerId == id) {
			game.partnerId = source.id;
			std::swap(game.myCiv, game.partnerCiv);
		}
		else {
			if (ids[0] != id && ids[1] != id) return false;
			const int index = ids[0] == id ? 0 : 1;
			ids = {source.id, game.partnerId};
			game.partnerId = source.lastOpponents[1 - index];
			game.myCiv = source.lastGame.opponentCivs[index];
			game.partnerCiv = source.lastGame.opponentCivs[1 - index];
			game.opponentCivs = {source.lastGame.myCiv, source.lastGame.partnerCiv};
		}
	}
	if (!rivals[0] && !rivals[1]) rivals = ids;
	if (ids != rivals) {
		if (!team || ids[0] != rivals[1] || ids[1] != rivals[0]) return false;
		std::swap(game.opponentCivs[0], game.opponentCivs[1]);
	}
	out = std::move(game);
	return true;
}

LeagueLastMatch LastGame(const SteamLeagueBoardView &board, const SteamLeagueRow &row, std::array<uint64_t, 2> &rivals)
{
	if (row.lastGame.known) return row.lastGame;
	const bool team = LeagueQueueIsTeam(g.view.queue);
	if (!steamleague_board::Valid(row, team)) return {};
	const auto &record = g.records[team];
	if (record.pending.lastMatch == row.lastMatch && record.pending.id == row.id) return {};
	LeagueLastMatch game;
	const auto local = record.confirmed.find(row.lastMatch);
	if (local != record.confirmed.end() && Participant(local->second, row.id, team, rivals, game) && game.known) return game;

	// A perfect or winless record proves the latest result. A mixed record, rank or Glory does not.
	bool won = row.wins > 0 && !row.losses, lost = row.losses > 0 && !row.wins;
	if (rivals[0]) {
		auto check = [&](const SteamLeagueRow &other) {
			if (other.lastMatch != row.lastMatch) return;
			if (!team && !rivals[1] && other.id == rivals[0] && other.lastOpponents[0] == row.id && !other.lastOpponents[1]) {
				won |= other.losses > 0 && !other.wins;
				lost |= other.wins > 0 && !other.losses;
			}
			LeagueLastMatch match;
			if (!Participant(other, row.id, team, rivals, match)) return;
			if (match.known) {
				won |= match.won;
				lost |= !match.won;
			}
			if (match.known || (!game.known && !game.partnerId)) game = std::move(match);
		};
		check(board.me);
		for (const auto *rows : {&board.top, &board.around, &board.page}) {
			for (const auto &other : *rows) check(other);
		}
	}
	if (won && lost) return {};
	game.known = won || lost;
	game.won = won;
	return game;
}

void ConfirmWaiting(const SteamLeagueBoardView &board, bool team)
{
	if (board.me.id != SteamOwnId() || !board.reports) return;
	bool changed = false;
	auto &record = g.records[team];
	for (auto &entry : record.games.arr) {
		if (entry.GetString("result") != "awaiting_opponent") continue;
		SteamLeagueRow mine;
		mine.id = board.me.id;
		mine.lastMatch = static_cast<int64_t>(steamqueue::Number(entry.GetString("id")));
		ReadLastGame(mine, entry, team);
		if (!mine.lastGame.known) continue;
		mine.wins = mine.lastGame.won ? 1 : 0;
		mine.losses = 1 - mine.wins;
		const auto &reports = *board.reports;
		if (!std::any_of(reports.begin(), reports.end(), [&](const auto &other) {
			return (other.id == mine.lastOpponents[0] || other.id == mine.lastOpponents[1]) &&
				steamleague_board::Reciprocal(mine, other, team);
		})) continue;
		entry.Set("gloryDelta", Json::MakeNumber(entry.GetInt("change")));
		entry.Set("result", Json::MakeString(mine.lastGame.won ? "win" : "loss"));
		record.confirmed[mine.lastMatch] = mine;
		auto &out = g.view.result;
		if (out.game.matchId == mine.lastMatch && team == LeagueQueueIsTeam(out.game.queue)) {
			out.answer.status = out.game.status = "confirmed";
			if (out.state != LeagueResultState::None) out.state = LeagueResultState::Ready;
		}
		changed = true;
	}
	if (changed) {
		Save();
		if (team == LeagueQueueIsTeam(g.view.queue)) History();
	}
}

// Reports from the other side can outlive a player's own last-game slot. Keep
// these observations separate from pending uploads and never use them to grant a rank.
void CollectHistory(const SteamLeagueBoardView &board, bool team)
{
	using namespace steamleague_board;
	auto &record = g.records[team];
	if (!board.loaded || board.failed || !board.reports || board.reports == record.reports) return;
	const auto path = g.path + (team ? ".2v2.history.json" : ".1v1.history.json");
	if (!record.reports) {
		Json data;
		if (ReadJsonFile(path, data)) LoadArchive(record.observed, data, team);
	}
	record.reports = board.reports;
	ConfirmWaiting(board, team);
	bool changed = false;
	auto observe = [&](uint64_t id, const LeagueMatchEntry &entry) {
		if (entry.matchId == record.pending.lastMatch || (!team && SteamDuelExcluded(id))) return;
		changed |= Remember(record.observed, id, entry, team);
		SteamLeagueRow source;
		source.id = id;
		source.lastOpponents = entry.opponents;
		source.lastGame = entry.game;
		for (auto peer : {entry.opponents[0], entry.opponents[1], entry.game.partnerId}) {
			if (!peer || (!team && SteamDuelExcluded(peer))) continue;
			LeagueMatchEntry other;
			other.matchId = entry.matchId;
			if (Participant(source, peer, team, other.opponents, other.game))
				changed |= Remember(record.observed, peer, other, team);
		}
	};
	for (const auto &row : *board.reports) {
		if (!HasOpposition(row, team)) continue;
		observe(row.id, Latest(row));
		for (const auto &entry : row.prior) observe(row.id, entry);
	}
	for (const auto &[id, row] : record.confirmed)
		observe(row.id, {id, row.lastOpponents, row.lastGame});
	if (changed && !WriteJsonFile(path, SaveArchive(record.observed)))
		LogW("league", "Steam League could not save the match summaries for %s", BoardName(team));
}

void MatchHistory(LeagueBoardRow &row, const SteamLeagueRow &source, bool team)
{
	const auto &record = g.records[team];
	if (record.pending.lastMatch == source.lastMatch && record.pending.id == source.id) return;
	const auto saved = record.observed.find(source.id);
	std::map<int64_t, const LeagueMatchEntry *> available;
	if (saved != record.observed.end()) {
		for (const auto &entry : saved->second) available.emplace(entry.matchId, &entry);
	}
	int wins = row.wins, losses = row.losses;
	std::set<int64_t> seen;
	auto add = [&](LeagueMatchEntry entry) {
		if (!entry.matchId || !entry.opponents[0] || !seen.insert(entry.matchId).second ||
			static_cast<int>(row.matches.size()) >= row.wins + row.losses) return;
		const auto it = available.find(entry.matchId);
		if (it != available.end()) steamleague_board::archive_detail::Merge(entry, *it->second);
		auto &game = entry.game;
		if (!game.known && ((!row.wins) != (!row.losses))) {
			game.known = true;
			game.won = row.wins > 0;
		}
		if (game.known) {
			auto &left = game.won ? wins : losses;
			if (!left) return;
			--left;
		}
		row.matches.push_back(std::move(entry));
	};
	add({source.lastMatch, row.lastOpponents, row.lastGame});
	for (const auto &entry : source.prior) add(entry);
	for (auto it = available.rbegin(); it != available.rend(); ++it) add(*it->second);
}

LeagueBoard Board(const SteamLeagueBoardView &b, const std::vector<SteamLeagueRow> &rows, int total, int offset)
{
	LeagueBoard out;
	out.season = 1;
	out.total = total;
	out.me = b.me.rank;
	out.offset = offset;
	for (const auto &p : rows) {
		LeagueBoardRow row;
		row.steamId = std::to_string(p.id);
		row.name = p.name;
		row.glory = p.score;
		row.wins = p.wins;
		row.losses = p.losses;
		row.lastOpponents = p.lastOpponents;
		row.lastGame = LastGame(b, p, row.lastOpponents);
		MatchHistory(row, p, LeagueQueueIsTeam(g.view.queue));
		row.position = p.rank;
		const int index = LeagueDivisionIndex(p.score);
		row.tier = LeagueIndexTier(index);
		row.division = LeagueIndexDivision(index);
		out.rows.push_back(std::move(row));
	}
	return out;
}

bool CanSearch(const SteamLeagueBoardView &board, bool team)
{
	return board.loaded && !board.failed && !board.ownRejected && board.me.id == SteamOwnId() && !g.records[team].pending.lastMatch;
}

void RefreshViews()
{
	auto &v = g.view;
	auto profile = std::make_shared<LeagueMeView>();
	profile->me.name = g.name;
	profile->me.steamId = g.own;
	profile->me.queues = v.season.queues;
	for (bool team : {false, true}) {
		const auto b = SteamLeagueBoardState(team);
		CollectHistory(b, team);
		auto &rank = team ? profile->me.ranked2v2 : profile->me.ranked;
		rank.queue = team ? "2v2" : "1v1";
		const bool loaded = b.loaded && !b.failed && b.me.id == SteamOwnId();
		if (loaded && !b.ownRejected) {
			const auto &standing = b.Standing();
			rank.present = true;
			rank.gloryKnown = (!b.awaitingOpponent || b.HasConfirmed()) && standing.wins + standing.losses > 0;
			rank.season = 1;
			rank.glory = rank.gloryKnown ? standing.score : kSteamInitialGlory;
			rank.wins = standing.wins;
			rank.losses = standing.losses;
			rank.position = standing.rank;
			if (rank.gloryKnown) {
				const int index = LeagueDivisionIndex(rank.glory);
				rank.tier = LeagueIndexTier(index);
				rank.division = LeagueIndexDivision(index);
			}
		}
		if (rank.queue != v.queue) continue;
		profile->loaded = rank.present;
		v.boardLoaded = loaded;
		v.awaitingOpponent = loaded && b.awaitingOpponent;
		v.steamSearchOwner = CanSearch(b, team) ? b.me.id : 0;
		auto &record = g.records[team];
		if (!v.awaitingOpponent) record.refreshes = 0;
		else if (!b.loading && record.refreshes && TickMs() >= record.checkOpponentAt) {
			--record.refreshes;
			record.checkOpponentAt = TickMs() + 10000;
			SteamLeagueBoardRefresh(team, true);
		}
		profile->loading = b.loading;
		profile->failed = v.boardFailed = b.failed;
		v.top = Board(b, b.top, b.total, 0);
		v.around = Board(b, b.around, b.total, b.around.empty() ? 0 : b.around.front().rank - 1);
		v.pageLoading = b.pageLoading;
		v.pageLoaded = b.pageLoaded && v.pageQuery.queue == v.queue;
		int offset = v.pageQuery.offset;
		if (!v.pageQuery.friends && !b.page.empty()) offset = b.page.front().rank - 1;
		if (v.pageQuery.friends && offset >= b.pageTotal && b.pageLoaded)
			offset = LeagueBoardPageOf(b.pageTotal, std::clamp(v.pageQuery.limit, 1, 100));
		v.page = Board(b, b.page, b.pageTotal, offset);
		v.pageError = b.pageFailed ? "Steam leaderboard unavailable." : "";
	}
	g.profile = profile;
}

void Stop(const std::string &error)
{
	SteamQueueLeave();
	Idle(true);
	g.view.notice = error;
	g.view.noticeBad = !error.empty();
}

void SyncQueue()
{
	auto &v = g.view;
	const auto q = SteamQueueState();
	if (q.phase == SteamQueuePhase::Failed) return Stop(q.error);
	if (q.phase == SteamQueuePhase::Idle || (q.phase == SteamQueuePhase::Searching && !q.since)) return;
	g_clockBase = q.clockBase;
	v.since = q.since;
	v.searching = q.searching;
	v.window = q.window;
	v.searchQueue = q.queue;
	if (q.phase == SteamQueuePhase::Searching) {
		v.phase = Phase::Searching;
		return;
	}
	g.active = steamleague::Ticket(q, g.own, SteamOwnGameplayKey());
	if (!g.active.id) return Stop("The ranked match was cancelled.");
	if (v.matchId != q.matchId) ++v.foundSerial;
	v.phase = q.phase == SteamQueuePhase::Found ? Phase::Found : q.phase == SteamQueuePhase::Accepted ? Phase::Accepted : Phase::Ready;
	v.answering = v.answering && v.phase == Phase::Found;
	v.found.status = LeagueQueueStatus::Found;
	v.found.queue = q.queue;
	v.found.since = q.since;
	v.found.accepted = v.phase != Phase::Found;
	v.found.matchId = q.matchId;
	v.found.acceptBy = q.acceptBy;
	v.found.map = g.active.map;
	v.found.mySide = g.active.mySide;
	v.found.teams = g.active.teams;
	v.found.opponent = g.active.opponent;
	ShowTicket();
}

void Upload(bool team)
{
	auto &record = g.records[team];
	auto &next = record.pending;
	if (!next.lastMatch) return;
	const auto board = SteamLeagueBoardState(team);
	if (board.uploading || board.ownRejected) return;
	const bool mine = board.me.id == next.id;
	auto &entry = record.games.arr.front();
	const auto previous = entry.GetString("pendingAtJoin");
	if (!previous.empty() && next.lastMatch != board.me.lastMatch) {
		if (board.loading) return;
		if (!mine || !board.loaded || board.failed) {
			SteamLeagueBoardRefresh(team);
			return;
		}
		// If the old report was confirmed during play, keep it and add only the change earned with the agreed ratings.
		const int delta = entry.GetInt("change");
		if (previous == std::to_string(board.me.lastMatch) && !board.awaitingOpponent && board.me.rank &&
			delta >= -kSteamEloFactor && delta <= kSteamEloFactor && (next.lastGame.won ? delta >= 0 : delta <= 0) &&
			next.wins + next.losses == board.me.wins + board.me.losses) {
			next.score = std::clamp(board.me.score + delta, 0, 1000000);
			next.wins = board.me.wins + (next.lastGame.won ? 1 : 0);
			next.losses = board.me.losses + (next.lastGame.won ? 0 : 1);
			auto &out = g.view.result;
			if (out.game.matchId == next.lastMatch && team == LeagueQueueIsTeam(out.game.queue)) {
				out.answer.ranked = steamleague::RatingChange(board.me.score, next.score);
				out.game.delta = out.answer.ranked.delta;
				out.game.tierAfter = out.answer.ranked.tierAfter;
				out.game.divisionAfter = out.answer.ranked.divisionAfter;
			}
			entry.Set("change", Json::MakeNumber(next.score - board.me.score));
			Save();
		}
	}
	const bool changed = !previous.empty() && next.lastMatch != board.me.lastMatch && previous != std::to_string(board.me.lastMatch);
	const auto action = changed ? steamleague_board::Update::Reject : steamleague_board::CompareUpload(board, board.me, next, team);
	const bool applied = mine && (board.uploadedMatch == next.lastMatch || (board.loaded && action == steamleague_board::Update::AlreadyApplied));
	const bool stale = mine && board.loaded && !board.loading && action == steamleague_board::Update::Reject;
	if (!applied && !stale) {
		if (TickMs() >= record.retryAt) {
			if (board.uploadFailed) SteamLeagueBoardRefresh(team);
			auto submission = next;
			for (const auto &game : record.games.arr) {
				if (submission.prior.size() >= static_cast<size_t>(steamleague_board::PriorLimit(team))) break;
				const auto id = static_cast<int64_t>(steamqueue::Number(game.GetString("id")));
				const auto saved = record.confirmed.find(id);
				if (saved != record.confirmed.end())
					steamleague_board::AppendPrior(submission, {id, saved->second.lastOpponents, saved->second.lastGame}, team);
			}
			SteamLeagueBoardUpload(team, submission);
			record.retryAt = TickMs() + 30000;
		}
		return;
	}
	const int delta = entry.GetInt("change");
	const bool waiting = applied && board.awaitingOpponent;
	telemetry::Score(waiting);
	const std::string status = waiting ? "awaiting_opponent" : applied ? "confirmed" : "void";
	if (waiting) {
		entry.Set("result", Json::MakeString(status));
		record.checkOpponentAt = TickMs() + 5000;
		record.refreshes = 6;
	}
	else if (applied) {
		entry.Set("gloryDelta", Json::MakeNumber(delta));
		entry.Set("result", Json::MakeString(entry.GetBool("won") ? "win" : "loss"));
		if (next.lastGame.known) record.confirmed[next.lastMatch] = next;
	}
	else {
		entry.Set("result", Json::MakeString("void"));
		LogW("league", "Steam score already changed on another client, discarding stale update for %lld", next.lastMatch);
	}
	auto &out = g.view.result;
	if (out.game.matchId == next.lastMatch && team == LeagueQueueIsTeam(out.game.queue)) {
		out.answer.status = out.game.status = status;
		if (!applied) out.answer.ranked = {};
		if (out.state != LeagueResultState::None) out.state = waiting ? LeagueResultState::Awaiting : LeagueResultState::Ready;
	}
	record.pending = {};
	record.retryAt = 0;
	Save();
	History();
}

void Finish(const LeagueReport &r, const GameRecordFacts &facts, bool read)
{
	const auto &t = g.active;
	if (!t.startedAt || r.matchId != t.id || r.kind != LeagueMatchKind::Ranked) return;
	const bool team = LeagueQueueIsTeam(t.queue);
	auto &record = g.records[team];
	if (record.pending.lastMatch) return;
	auto &out = g.view.result;
	const unsigned serial = out.serial + 1;
	out = {};
	out.serial = serial;
	auto &game = out.game;
	game.matchId = t.id;
	game.queue = t.queue;
	game.at = NowMs();
	game.map = t.map.name;
	game.durationMs = r.durationMs;
	game.stats = read;
	game.killed = facts.killed;
	game.lost = facts.lost;
	game.armyMax = facts.armyMax;
	game.produced = facts.produced;
	game.gold = facts.gold;
	game.bestLevel = facts.bestLevel;
	game.bestUnit = facts.bestUnit;
	for (const auto &p : r.players) {
		const auto *card = LeagueTicketCard(t, p.steamId);
		if (!card) continue;
		game.civs.emplace_back(p.steamId, p.civ);
		if (p.steamId == g.own) {
			game.won = p.result == "win";
			game.left = p.result == "left";
		}
		else if (team && card->team == t.mySide) {
			game.partner = card->name;
			game.partnerId = p.steamId;
			game.partnerLeft = p.result == "left";
		}
		else {
			if (game.opponentId.empty()) {
				game.opponentId = p.steamId;
				game.opponent = card->name;
			}
			game.opponents.emplace_back(p.steamId, card->name);
		}
	}
	Json entry = steamleague::HistoryEntry(t, r, g.own, game.at);
	out.answer.ranked = steamleague::Score(t, r, g.own);
	entry.Set("won", Json::MakeBool(game.won));
	SteamLeagueRow participants;
	participants.id = SteamOwnId();
	ReadLastGame(participants, entry, team);
	if (!steamleague_board::OpponentsValid(participants, team) ||
		(team && !steamleague_board::PartnerValid(participants, participants.lastGame.partnerId))) out.answer.ranked = {};
	const auto &rated = out.answer.ranked;
	if (rated.present) {
		const auto &me = *LeagueTicketCard(t, g.own);
		SteamLeagueRow &next = record.pending;
		next = std::move(participants);
		next.lastMatch = t.id;
		next.score = rated.gloryAfter;
		next.wins = me.wins + (game.won ? 1 : 0);
		next.losses = me.losses + (game.won ? 0 : 1);
		game.delta = rated.delta;
		game.tierAfter = rated.tierAfter;
		game.divisionAfter = rated.divisionAfter;
		out.state = LeagueResultState::Awaiting;
		out.answer.status = game.status = "pending_steam";
		entry.Set("change", Json::MakeNumber(game.delta));
		if (g.pendingAtJoin) {
			entry.Set("pendingAtJoin", Json::MakeString(std::to_string(g.pendingAtJoin)));
			SteamLeagueBoardRefresh(team, true);
		}
	}
	else {
		out.state = LeagueResultState::Ready;
		out.answer.status = game.status = "void";
		entry.Set("result", Json::MakeString("void"));
	}
	record.games.arr.insert(record.games.arr.begin(), std::move(entry));
	if (record.games.arr.size() > 500) {
		record.confirmed.erase(static_cast<int64_t>(steamqueue::Number(record.games.arr.back().GetString("id"))));
		record.games.arr.pop_back();
	}
	g.view.queue = t.queue;
	g.view.steamSearchOwner = 0;
	LogI("league", "Steam %s match %lld ended (%s), %s", t.queue.c_str(), t.id, r.endedBy.c_str(), game.status.c_str());
	Idle(false);
	Save();
	History();
	Upload(team);
}

void Reconnect(bool disconnected)
{
	if (g.rejoinUntil) return;
	g.forfeitOnExpiry = disconnected;
	g.rejoinUntil = NowMs() + kLeagueTeamDropWaitMs;
	Save();
}

void Forfeit(telemetry::Flag reason)
{
	const auto &t = g.active;
	telemetry::RankedMenu(telemetry::MatchRef(LeagueTicketLobby(t), 0, t.id),
		t.host == g.own ? telemetry::Role::Host : telemetry::Role::Guest, reason);
	LeagueReport r;
	r.kind = LeagueMatchKind::Ranked;
	r.matchId = t.id;
	r.startedAt = t.startedAt;
	r.key = LeagueMatchKey(LeagueTicketLobby(t), r.startedAt);
	r.endedBy = "surrender";
	r.contentKey = t.contentKey;
	// Only the wall clock is available after a disconnect. The in-game duration is unknown.
	for (const auto &card : t.players) {
		LeagueReportPlayer p;
		p.steamId = card.steamId;
		p.team = card.team;
		p.result = p.steamId == g.own ? "left" : t.mySide && t.mySide == p.team ? "loss" : "win";
		r.players.push_back(p);
	}
	Finish(r, {}, false);
}

const char *RankedContentProblem()
{
	const ModProfile mounted = ModsMountedProfile();
	for (const ModInfo &mod : ModsSummaries()) {
		if (!mod.gameplay || _stricmp(mod.id.c_str(), "community-mod") != 0) continue;
		for (const auto &folder : mounted.mods) {
			if (_stricmp(folder.c_str(), mod.folder.c_str()) != 0) continue;
			for (const auto &mode : GameTypesOfContent()) {
				if (steamleague::IsConquest(mode.key)) return nullptr;
			}
			return "Competitive Conquest is missing. Check Community Mod and restart the game.";
		}
	}
	return "Activate Community Mod in Content and restart before searching.";
}

// Match callbacks may run before the first ranked tick after the deadline.
bool ExpireRejoin()
{
	if (!g.rejoinUntil || NowMs() < g.rejoinUntil) return false;
	if (g.forfeitOnExpiry) Forfeit(telemetry::Timeout);
	else {
		Idle(false);
		Save();
	}
	return true;
}

}

namespace leagueclient_impl {

void RankedTick()
{
	const uint64_t id = SteamOwnId();
	if (!id) return;
	const int64_t tick = TickMs();
	std::lock_guard<std::mutex> lock(g_mx);
	if (tick - g.lastTick < 160) return;
	if (g.own != std::to_string(id)) Load(std::to_string(id), SteamOnlinePlayerName());
	g.lastTick = tick;
	if (g.active.startedAt) {
		if (g.rejoinUntil) ExpireRejoin();
		else if (tick - g.lastSaved > 30000) Save();
	}
	else if (g.view.phase != Phase::Idle) SyncQueue();
	Upload(false);
	Upload(true);
	if (!g.active.startedAt || g.rejoinUntil) RefreshViews();
}

void RankedGameStarted(int64_t id, uint64_t lobby)
{
	std::lock_guard<std::mutex> lock(g_mx);
	if (!id || id != g.active.id || g.own != OwnId() || (g.active.startedAt && !g.rejoinUntil)) return;
	if (g.view.phase != Phase::Ready && g.view.phase != Phase::Playing) return;
	if (ExpireRejoin()) return;
	if (g.rejoinUntil && (!lobby || lobby != LeagueTicketLobby(g.active) || SteamOwnGameplayKey() != g.active.contentKey)) return;
	if (!g.active.startedAt) {
		const auto q = SteamQueueState();
		if (q.matchId != id || !lobby || q.room != lobby || q.phase != SteamQueuePhase::Ready) return;
		g.active.lobby = std::to_string(q.room);
		g.active.startedAt = NowMs();
	}
	g.rejoinUntil = 0;
	g.forfeitOnExpiry = true;
	g.active.status = LeagueMatchStatus::Playing;
	g.view.phase = Phase::Playing;
	ShowTicket();
	SteamQueueLeave(true);
	Save();
}

bool RankedTicketOf(int64_t id, LeagueMatchTicket &out)
{
	std::lock_guard<std::mutex> lock(g_mx);
	if (!id || id != g.active.id) return false;
	out = g.active;
	return true;
}

void RankedGameEnded(int64_t id, bool allowReconnect)
{
	std::lock_guard<std::mutex> lock(g_mx);
	if (!id || g.active.id != id || !g.active.startedAt) return;
	if (allowReconnect) Reconnect(false);
	else {
		Idle(false);
		Save();
	}
}

void RankedGameReported(const LeagueReport &report, const std::string &own, const GameRecordFacts &facts, bool read)
{
	std::lock_guard<std::mutex> lock(g_mx);
	if (own != g.own || report.matchId != g.active.id || !g.active.startedAt) return;
	if (ExpireRejoin()) return;
	if (report.endedBy == "disconnect") Reconnect(true);
	else Finish(report, facts, read);
}

void RankedReportAnswered(const Json &, const std::string &) {}

}

std::shared_ptr<const LeagueMeView> LeagueMeShared()
{
	std::lock_guard<std::mutex> lock(g_mx);
	return g.profile;
}

LeagueRankedView LeagueRankedState()
{
	std::lock_guard<std::mutex> lock(g_mx);
	return g.view;
}

void LeagueMeRefresh(bool force)
{
	if (!SteamOwnId()) return;
	std::lock_guard<std::mutex> lock(g_mx);
	SteamLeagueBoardRefresh(LeagueQueueIsTeam(g.view.queue), force);
}

void LeagueSeasonRefresh(bool)
{
	std::lock_guard<std::mutex> lock(g_mx);
	if (!g.view.seasonLoaded) {
		g.view.lang = LangCode();
		g.view.seasonLoaded = true;
		g.view.season = steamleague::Season();
	}
}

void LeagueBoardRefresh(bool force)
{
	LeagueMeRefresh(force);
}

void LeagueRankedSelectQueue(const std::string &queue)
{
	std::lock_guard<std::mutex> lock(g_mx);
	if (g.view.phase != Phase::Idle) return;
	g.view.queue = LeagueQueueId(queue);
	g.view.notice.clear();
	if (SteamOwnId()) SteamLeagueBoardRefresh(LeagueQueueIsTeam(queue));
	RefreshViews();
	History();
}

void LeagueBoardRequest(const LeagueBoardQuery &query)
{
	std::lock_guard<std::mutex> lock(g_mx);
	g.view.pageQuery = query;
	g.view.pageQuery.queue = g.view.queue;
	g.view.pageLoading = true;
	g.view.pageLoaded = false;
	SteamLeagueBoardPage(LeagueQueueIsTeam(g.view.queue), query.offset, query.limit, query.aroundMe, query.friends);
}

void LeagueQueueJoin()
{
	const char *problem = RankedContentProblem();
	std::lock_guard<std::mutex> lock(g_mx);
	auto &v = g.view;
	if (v.phase != Phase::Idle) return;
	if (problem) {
		v.notice = problem;
		v.noticeBad = true;
		return;
	}
	const bool team = LeagueQueueIsTeam(v.queue);
	const auto board = SteamLeagueBoardState(team);
	if (g.own.empty() || g.own != OwnId() || !CanSearch(board, team)) {
		v.notice = !SteamOwnId() ? "Steam is not available. Open Steam and try again." :
			g.records[team].pending.lastMatch ? "Waiting to upload your score to Steam." : "Steam leaderboard unavailable.";
		v.noticeBad = true;
		if (SteamOwnId()) SteamLeagueBoardRefresh(team);
		return;
	}
	v.notice.clear();
	v.noticeBad = false;
	v.calledOff = 0;
	v.phase = Phase::Joining;
	v.searchQueue = v.queue;
	v.since = LeagueServerNowMs();
	const auto &standing = board.Standing();
	g.pendingAtJoin = board.HasConfirmed() ? board.me.lastMatch : 0;
	SteamQueueJoin(v.queue, standing.score, standing.wins, standing.losses);
}

void LeagueQueueLeave()
{
	std::lock_guard<std::mutex> lock(g_mx);
	if (g.view.phase != Phase::Idle && !g.active.startedAt) Stop("");
}

void LeagueMatchAnswer(bool accept)
{
	std::lock_guard<std::mutex> lock(g_mx);
	if (g.view.phase != Phase::Found && g.view.phase != Phase::Accepted) return;
	if (!accept) return Stop("");
	if (g.view.phase != Phase::Found || LeagueServerNowMs() >= g.view.found.acceptBy) return;
	g.view.answering = true;
	SteamQueueAnswer(true);
}

void LeagueRankedRoomOpened(uint64_t lobby)
{
	std::lock_guard<std::mutex> lock(g_mx);
	if (!lobby || !g.view.host || g.view.phase != Phase::Ready || g.joiningRoom || g.view.roomRegistered) return;
	g.joiningRoom = true;
	SteamQueueRoom(lobby);
}

void LeagueRankedReady(bool ready)
{
	std::lock_guard<std::mutex> lock(g_mx);
	if (g.view.phase != Phase::Ready || !g.view.roomRegistered || g.ready == static_cast<int>(ready)) return;
	g.ready = ready;
	SteamQueueReady(ready);
}

void LeagueRankedRetryRoom()
{
	std::lock_guard<std::mutex> lock(g_mx);
	g.joiningRoom = false;
}

void LeagueMatchAbandon(bool)
{
	LeagueQueueLeave();
}

void LeagueRankedSurrender()
{
	std::lock_guard<std::mutex> lock(g_mx);
	if (g.active.startedAt && g.rejoinUntil && g.active.queue == "1v1") Forfeit(telemetry::QuitConfirmed);
}

void LeagueRankedResultSeen()
{
	std::lock_guard<std::mutex> lock(g_mx);
	g.view.result.state = LeagueResultState::None;
}

void LeagueRankedClearNotice()
{
	std::lock_guard<std::mutex> lock(g_mx);
	g.view.notice.clear();
	g.view.noticeBad = false;
}

int64_t LeagueServerNowMs()
{
	const int64_t base = g_clockBase.load();
	return base ? base + TickMs() : NowMs();
}

int64_t LeagueServerClockOffsetMs() { return LeagueServerNowMs() - NowMs(); }

// History is part of the account's local Steam League record. There are no web-only actions in this build.
void LeagueRecentRefresh(bool) {}
void LeagueHistoryRequest(int64_t) {}
void LeagueRankedInRoom() {}
void LeagueStatsRefresh() {}
void LeagueMatchDetailRequest(int64_t) {}
void LeagueHeadToHeadRequest(const std::string &, const std::string &) {}
LeagueHeadToHeadView LeagueHeadToHeadState() { return {}; }
void LeagueMatchDispute(int64_t, const std::string &) {}
void LeagueBadgeChoose(const std::string &, const std::string &) {}
void LeagueRankedPracticeBot() {}
#endif
