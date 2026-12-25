// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 THIONG
// Part of Imperivm Liga Steam. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#define NOMINMAX
#include "core/telemetry.h"
#include <windows.h>

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <map>
#include <mutex>
#include <set>
#include <string>
#include <thread>
#include <vector>

#include "net/leagueclient.h"
#include "addr/net.h"
#include "addr/state.h"
#include "addr/world.h"
#include "core/buildid.h"
#include "core/config.h"
#include "core/guard.h"
#include "core/json.h"
#include "core/league.h"
#include "core/leaguestats.h"
#include "core/leagueranked.h"
#include "core/leagueseats.h"
#include "core/leagueteam.h"
#include "core/log.h"
#include "core/tournament.h"
#include "core/version.h"
#include "core/warclans.h"
#include "core/warreport.h"
#include "game/civs.h"
#include "game/gamelayout.h"
#include "game/gamestats.h"
#include "game/roomseat.h"
#include "hooks/tweaks.h"
#include "mods/modoptions.h"
#include "net/leagueclient_internal.h"
#include "net/leagueclient_tourney.h"
#include "net/rejoin.h"
#include "net/spectator.h"
#include "net/steamclans.h"
#include "net/steamnet.h"
#include "net/steamleague.h"
#include "net/warmedia.h"
#include "net/warreports.h"
#include "net/warroom.h"

using namespace leagueclient_impl;

namespace {

// CNetTransport: the current tick, and after AdvanceTick the state hash of the tick before it, which the game has just compared with
// the one every other player sent for that tick (a difference is a desync and ends the game).
const size_t kTransportTick = 0x54, kTransportPrevHash = 0x80, kTransportLocal = 0x4c, kTransportGate = 0x50;
// The gate's bitmask of the players whose ticks it still waits for: a player who drops leaves it, one who rejoins comes back.
const size_t kGateConnected = 0x108;
const DWORD kPollMs = 1000, kSendCheckMs = 5000;
// From the game being decided to its report: the states and the statistics of that moment land first.
const DWORD kDecidedSettleMs = 1500;

void ReportIfDecided();

typedef int(__cdecl *IsDemo_t)();

struct Seat {
	int index = 0;
	std::string name, civ;
	uint64_t steamId = 0;
	bool human = false, local = false, connected = true, left = false, surrendered = false;
	int team = 0, state = 0;
	// The game's time when they left.
	uint32_t leftAt = 0;
	// They quit on purpose (a 2v2), or they left for good (they quit, or did not come back in 5 minutes).
	bool quit = false, gone = false;
};

struct Match {
	bool active = false;
	LeagueMatchInfo info;
	int64_t localStartMs = 0;
	int64_t loggedStartMs = 0;
	std::map<int, Seat> seats;
	std::set<int> surrendered;
	uint32_t clockMs = 0, decidedMs = 0;
	bool decided = false, desync = false, isolated = false;
	// Decided by the drop rules: the other side left it for good. The game then ends it with this side's victory (TeamTick), and the
	// players' states stay as they were when it was decided, so its report still says the other side left.
	bool dropDecided = false;
	// When the game was decided (GetTickCount), and whether its report went then: the winner may stay in the game for a long time.
	DWORD decidedTick = 0;
	bool reported = false;
	DWORD lastPoll = 0;
	// A ranked match (the room's tag), a ranked 2v2 (`team`), and the drop rules of a ranked or a cup game (2-clasificatoria-sistema.md
	// §8.3, 4-torneos.md §6): the game goes on, the AI plays for whoever drops and they have 5 minutes of the game's clock to come back;
	// whoever does not is gone. Known from the room's tag, the same on every computer.
	bool ranked = false, team = false, dropRules = false;
	// Noted in the list of league and cup games (the statistics tell them by it).
	bool tagged = false;
	std::set<int> quitters;
	int64_t rankedId = 0;
	// The match a team's vote belongs to: the ranked match, or the cup's.
	int64_t teamId = 0;
	// The game's record of this player as last read, for the result screen: the game is gone when it is shown.
	GameRecordFacts facts;
	bool factsRead = false;
	// Who is who: each seat's room number (the k of its address 127.77.0.k), the room's members with their numbers as seen while the game
	// lasts, and the SteamIDs of a ranked match's ticket.
	std::map<int, int> seatNumbers;
	std::vector<SeatMember> roomMembers;
	std::vector<uint64_t> ticketIds;
	uint64_t warActor = 0;
	std::string warTicket, steamWar;
	std::vector<uint64_t> warIds;
	bool replaySaved = false;
	DWORD lastReplayTry = 0;
};

struct Outbox {
	bool loaded = false, sending = false, dirty = false;
	DWORD lastCheck = 0;
	std::vector<LeagueQueuedReport> items;
};

std::mutex g_mx;
Match g_match;
Outbox g_out;
// Read from the game's hooks without the lock.
std::atomic<bool> g_rankedNow{false}, g_teamNow{false}, g_dropNow{false};

void ResetMatch()
{
	if (g_match.active) {
		const auto id = g_match.loggedStartMs ? g_match.loggedStartMs : g_match.info.startedAtMs;
		if (g_match.loggedStartMs) telemetry::End();
		if (id > 0) LogI("match", "session end id=%lld", id);
	}
	g_match = Match();
}

// A name without the "(AI)" the game puts after a player the AI plays for, so the 2v2's seats keep their names.
std::string WithoutAiSuffix(const std::string &name)
{
	const size_t open = name.find_last_of('(');
	if (open == std::string::npos || open == 0 || name.back() != ')' || name.size() - open > 6) return name;
	std::string clean = name.substr(0, open);
	while (!clean.empty() && clean.back() == ' ') clean.pop_back();
	return clean.empty() ? name : clean;
}

std::mutex g_syncMx;
LeagueCheckpoints g_checkpoints;
// The players' values at ticks of a ranked or tournament game, read where the checkpoints are (LeagueSyncAfterAdvance).
LeagueTickStats g_tickStats;

std::string TagsPath()
{
	char path[MAX_PATH];
	GetModuleFileNameA(nullptr, path, MAX_PATH);
	std::string p = path;
	return p.substr(0, p.find_last_of('\\') + 1) + "imperivm-liga-steam\\league\\games.txt";
}

// One line for each league or cup game this computer started: "<start, seconds since 1970> <league|cup>", the newest last; the
// last 500 are kept.
std::vector<MatchTag> ReadTags()
{
	std::vector<MatchTag> out;
	FILE *f = nullptr;
	if (fopen_s(&f, TagsPath().c_str(), "rb") != 0 || !f) return out;
	char line[96];
	while (fgets(line, sizeof(line), f)) {
		long long sec = 0;
		char kind[16] = {};
		if (sscanf_s(line, "%lld %15s", &sec, kind, static_cast<unsigned>(sizeof(kind))) != 2) continue;
		const std::string k = kind;
		if (k == "league" || k == "cup") out.push_back({static_cast<int64_t>(sec), k == "league" ? kMatchLeague : kMatchCup});
	}
	fclose(f);
	return out;
}

// Under g_mx: the first time the game is known to be a league or a cup one, it is noted.
void NoteTaggedGame(Match &m, LeagueMatchKind kind)
{
	if (m.tagged || (kind != LeagueMatchKind::Ranked && kind != LeagueMatchKind::Tournament)) return;
	m.tagged = true;
	std::vector<MatchTag> tags = ReadTags();
	tags.push_back({m.localStartMs / 1000, kind == LeagueMatchKind::Ranked ? kMatchLeague : kMatchCup});
	if (tags.size() > 500) tags.erase(tags.begin(), tags.end() - 500);
	const std::string path = TagsPath();
	CreateDirectoryA(path.substr(0, path.find_last_of('\\')).c_str(), nullptr);
	FILE *f = nullptr;
	if (fopen_s(&f, path.c_str(), "wb") != 0 || !f) {
		LogW("league", "could not note the league game in %s", path.c_str());
		return;
	}
	for (const MatchTag &t : tags) fprintf(f, "%lld %s\n", static_cast<long long>(t.startSec), t.league == kMatchLeague ? "league" : "cup");
	fclose(f);
}

std::string OutboxPath()
{
	char path[MAX_PATH];
	GetModuleFileNameA(nullptr, path, MAX_PATH);
	std::string p = path;
	return p.substr(0, p.find_last_of('\\') + 1) + "imperivm-liga-steam\\league\\reports.json";
}

bool ReadAll(const std::string &path, std::string &out)
{
	FILE *f = nullptr;
	if (fopen_s(&f, path.c_str(), "rb") != 0 || !f) return false;
	char buf[8192];
	for (size_t n = fread(buf, 1, sizeof(buf), f); n; n = fread(buf, 1, sizeof(buf), f)) out.append(buf, n);
	fclose(f);
	return true;
}

// Under g_mx, from the sending thread.
void SaveOutbox()
{
	const std::string path = OutboxPath(), dir = path.substr(0, path.find_last_of('\\'));
	CreateDirectoryA(dir.substr(0, dir.find_last_of('\\')).c_str(), nullptr);
	CreateDirectoryA(dir.c_str(), nullptr);
	if (g_out.items.empty()) {
		DeleteFileA(path.c_str());
		g_out.dirty = false;
		return;
	}
	const std::string text = LeagueQueueEncode(g_out.items), tmp = path + ".tmp";
	FILE *f = nullptr;
	if (fopen_s(&f, tmp.c_str(), "wb") != 0 || !f) {
		LogW("league", "could not write the reports waiting to be sent");
		return;
	}
	const bool written = fwrite(text.data(), 1, text.size(), f) == text.size();
	fclose(f);
	if (written && MoveFileExA(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) g_out.dirty = false;
	else {
		DeleteFileA(tmp.c_str());
		LogW("league", "could not write the reports waiting to be sent");
	}
}

// Under g_mx.
void LoadOutbox()
{
	if (g_out.loaded) return;
	g_out.loaded = true;
	std::string text;
	if (!ReadAll(OutboxPath(), text)) return;
	g_out.items = LeagueQueueDecode(text);
	const size_t old = LeagueQueuePrune(g_out.items, NowMs());
	if (old) g_out.dirty = true;
	if (!g_out.items.empty() || old) LogI("league", "%u game reports waiting to be sent (%u too old dropped)", static_cast<unsigned>(g_out.items.size()), static_cast<unsigned>(old));
}

// An answer cut halfway after a 200 is tried again: the server keeps one report per key.
bool Retriable(const HttpReply &r)
{
	return !r.Ok() && LeagueReportRetry(r.status, !r.failure.empty());
}

void SendDue()
{
	for (;;) {
		std::string token, steamId;
		const bool linked = AccountFor(token, steamId);
		LeagueQueuedReport item;
		bool found = false;
		{
			std::lock_guard<std::mutex> lock(g_mx);
			if (g_out.dirty) SaveOutbox();
			const int64_t now = NowMs();
			for (const LeagueQueuedReport &q : g_out.items) {
				if (linked && q.steamId == steamId && q.nextAt <= now) {
					item = q;
					found = true;
					break;
				}
			}
			if (!found) {
				g_out.sending = false;
				return;
			}
		}
		const std::string key = item.body.GetString("key");
		const HttpReply r = Http("POST", "/v1/league/matches/report", item.body.Dump(), true);
		Json answer;
		const std::string status = r.Ok() && Json::Parse(r.body, answer) ? answer.GetString("status", "recorded") : std::string();
		if (r.Ok()) {
			LogI("league", "game report sent: %s", status.empty() ? "accepted" : status.c_str());
			RankedReportAnswered(item.body, r.body);
			if (item.body.GetString("kind") == "tournament") LeagueTourneyGameReported();
		}
		else if (Retriable(r)) LogW("league", "game report not sent (%s); trying again later", r.Describe().c_str());
		else {
			LogE("league", "the server refused a game report (%s); it is dropped", r.Describe().c_str());
			// The result screen of a ranked game waits for this answer: it goes on to follow the match on the server instead, which says
			// how the game ended whatever happened to this report.
			if (item.body.GetString("kind") == "ranked") RankedReportAnswered(item.body, "{\"status\":\"awaiting_other\"}");
		}
		const bool retry = Retriable(r);
		std::lock_guard<std::mutex> lock(g_mx);
		auto it = std::find_if(g_out.items.begin(), g_out.items.end(),
			[&](const LeagueQueuedReport &q) { return q.steamId == item.steamId && q.body.GetString("key") == key; });
		if (it != g_out.items.end()) {
			if (!retry) g_out.items.erase(it);
			else {
				it->tries++;
				it->nextAt = NowMs() + LeagueRetryDelayMs(it->tries);
			}
		}
		SaveOutbox();
		if (retry) {
			g_out.sending = false;
			return;
		}
	}
}

// Under g_mx.
void KickSender()
{
	if (g_out.sending) return;
	g_out.sending = true;
	SafeThread(SendDue).detach();
}

int RankedRace(int index)
{
	if (index < 0 || index >= layout::kSettingsEntryCount) return -1;
	__try {
		const int choice = CivsPlayerCiv(index + 1);
		// The settings can keep the random choice (8). A named mod civilization, however, may appear as its base on the player.
		if ((choice >= 0 && choice < 8) || choice >= 10) return choice;
		const char *game = *reinterpret_cast<const char *const *>(addr::kGame);
		if (!game || !Field<uint32_t>(game, layout::kGameClock)) return -1;
		const char *player = layout::PlayerAt(game, index);
		if (Field<int>(player, layout::kPlayerId) != index) return -1;
		return Field<int>(player, layout::kPlayerRace);
	}
	__except (EXCEPTION_EXECUTE_HANDLER) {
		return -1;
	}
}

std::string CivOf(int index, bool steamRanked)
{
	const int race = steamRanked ? RankedRace(index) : CivsPlayerCiv(index + 1);
	if (race < 0) return std::string();
	if (const Civ *c = CivByIndex(race)) {
		if (!c->id.empty()) return c->id;
	}
	const char *name = GameCivName(race);
	if (name && *name) return name;
	return steamRanked ? std::string() : std::to_string(race);
}

bool IsWar(const Match &m)
{
	return m.info.war && m.info.roomTag.empty() && !m.dropRules;
}

void RememberMembers(Match &m, const OnlineRoom &room)
{
	if (room.id != m.info.lobby) return;
	for (const OnlineMember &member : room.members) {
		auto it = std::find_if(m.roomMembers.begin(), m.roomMembers.end(), [&](const SeatMember &x) { return x.id == member.id; });
		if (it == m.roomMembers.end()) m.roomMembers.push_back({member.id, member.name, member.number});
		else if (member.number) it->number = member.number;
	}
}

// Steam publishes the host's shared start time asynchronously. Freeze the actual lobby now, before anyone can leave.
void NoteWarStart(Match &m)
{
	if (!IsWar(m)) return;
	if (!m.warActor) {
		const OnlineRoom room = SteamCurrentRoom();
		const bool shared = steamclans::Enabled();
		if (shared && (room.id != m.info.lobby || !IsWarClans(room.info.mode))) return;
		m.warActor = SteamOwnId();
		if (!m.warActor) return;
		RememberMembers(m, room);
		if (shared) m.steamWar = room.info.mode;
		m.warTicket = shared ? m.steamWar : WarRoomTicket(m.info.lobby);
		if (!m.warTicket.empty()) {
			for (const auto &member : m.info.members) m.warIds.push_back(member.first);
		}
	}
	if (!m.info.startedAtMs && SteamCurrentRoom().id == m.info.lobby) m.info.startedAtMs = SteamGameStartedAtMs();
	if (m.warTicket.empty() || !m.info.startedAtMs) return;
	Json start = WarStartBody(m.info.lobby, m.info.startedAtMs, m.warActor, m.warTicket, m.warIds);
	if (start.type != Json::Object) return;
	// Preserve the mode across queue retries. A later change of settings must never publish an old local practice.
	if (!m.steamWar.empty()) start.Set("steamWar", Json::MakeString(m.steamWar));
	QueueWarReport(m.warActor, start);
	m.warTicket.clear();
}

void LogSessionStart(Match &m, const OnlineRoom &room, int local)
{
	// Only the Steam start time is shared. Never substitute this PC's clock.
	if (m.loggedStartMs || !room.id || room.id != m.info.lobby || room.info.lan || local < 0 || local >= 8) return;
	const auto id = m.info.startedAtMs ? m.info.startedAtMs : room.info.startedMs;
	if (id <= 0) return;
	m.loggedStartMs = id;
	int host = room.owner ? local : -1;
	for (const auto &member : room.members) {
		if (!member.owner || member.me || !member.number) continue;
		for (const auto &seat : m.seatNumbers) {
			if (seat.first != local && seat.second == member.number) host = seat.first;
		}
	}
	const char *mode = m.ranked ? "ranked" : m.dropRules ? "tournament" : IsWar(m) ? "war" : !room.info.saveName.empty() ? "saved" : "normal";
	const auto build = BuildShortId(BuildSha256());
	const char *display = "";
	if (telemetry::shareName.load()) {
		for (const auto &member : room.members) {
			if (member.me && telemetry::NameAllowed(GetConfig().telemetryNameScope, member.id)) display = member.name.c_str();
		}
	}
	const auto fallback = telemetry::MatchRef(room.id, id, m.rankedId);
	telemetry::Begin(m.ranked ? telemetry::Mode::Ranked : m.dropRules ? telemetry::Mode::Tournament :
		IsWar(m) ? telemetry::Mode::War : !room.info.saveName.empty() ? telemetry::Mode::Saved : telemetry::Mode::Casual,
		host == local ? telemetry::Role::Host : telemetry::Role::Guest, id, local + 1, display, fallback.c_str());
	LogI("match", "session start id=%lld local=%d host=%d mode=%s turns=%d version=%s build=%s", id, local, host, mode,
		room.info.coordinatedTurns ? 1 : 0, ModVersionText(), build.empty() ? "unknown" : build.c_str());
}

// Under g_mx: the room's members and the seats' numbers as they are now, kept for the whole game (who drops leaves the room), and the
// ticket's players once the ranked queue knows them.
void NoteWhoIsWho(Match &m, int local)
{
	for (int i = 0; i < 8; i++) {
		const int k = SeatNumberAt(i);
		if (k && !m.seatNumbers.count(i)) m.seatNumbers[i] = k;
	}
	const auto room = SteamCurrentRoom();
	RememberMembers(m, room);
	LogSessionStart(m, room, local);
	LeagueMatchTicket ticket;
	if (m.ranked && m.ticketIds.empty() && RankedTicketOf(m.rankedId, ticket)) {
		for (const LeaguePlayerCard &p : ticket.players) {
			const uint64_t id = _strtoui64(p.steamId.c_str(), nullptr, 10);
			if (id) m.ticketIds.push_back(id);
		}
	}
}

// By the seat's room number first, then by name; never this player's id nor another seat's, and only the ticket's players in a ranked game.
uint64_t SteamIdOf(const Match &m, const Seat &s)
{
	if (s.local) return SteamOwnId();
	std::vector<uint64_t> taken;
	for (const auto &kv : m.seats) {
		if (kv.first != s.index && kv.second.steamId) taken.push_back(kv.second.steamId);
	}
	std::vector<SeatMember> members = m.roomMembers;
	for (const auto &member : m.info.members) {
		if (std::none_of(members.begin(), members.end(), [&](const SeatMember &x) { return x.id == member.first; })) members.push_back({member.first, member.second, 0});
	}
	const auto number = m.seatNumbers.find(s.index);
	return PickSeatSteamId(number != m.seatNumbers.end() ? number->second : 0, s.name, members, SteamOwnId(), taken, m.ticketIds);
}

// The players whose ticks the lockstep still gets; -1 outside a network game.
int ConnectedMask(int &localIndex)
{
	__try {
		const char *t = *reinterpret_cast<char *const *>(addr::kTransport);
		if (!t) return -1;
		const char *gate = *reinterpret_cast<char *const *>(t + kTransportGate);
		if (!gate) return -1;
		localIndex = *reinterpret_cast<const int *>(t + kTransportLocal);
#if IMPERIVM_COORDINATED_TURNS
		// After the handoff the native gate waits for nobody, even in a full room.
		const int coordinated = RejoinTurnMask();
		if (coordinated >= 0) return coordinated;
#endif
		return *reinterpret_cast<const uint8_t *>(gate + kGateConnected);
	}
	__except (EXCEPTION_EXECUTE_HANDLER) {
		return -1;
	}
}


// On the game thread, under g_mx.
void Poll(Match &m)
{
	if (m.isolated) return;
	std::vector<StatsLivePlayer> live;
	uint32_t clock = 0;
	if (!GameStatsLive(live, clock)) return;
	int localIndex = -1;
	const int mask = ConnectedMask(localIndex);
	m.clockMs = clock;
	NoteWhoIsWho(m, localIndex);
	const bool steamRanked = SteamLeagueEnabled() && m.ranked;
	for (const StatsLivePlayer &p : live) {
		if (!p.playable || p.info.index >= 8) continue;
		const bool fresh = m.seats.find(p.info.index) == m.seats.end();
		Seat &s = m.seats[p.info.index];
		if (fresh) {
			s.index = p.info.index;
			s.human = p.info.human;
			s.local = p.info.local;
			s.state = p.state;
		}
		// The ranked tag can arrive after the first poll, when a random choice still had a numeric placeholder.
		const bool unknown = s.civ.empty() || (s.civ.front() >= '0' && s.civ.front() <= '9');
		if (fresh || (steamRanked && unknown)) s.civ = CivOf(s.index, steamRanked);
		const std::string name = m.dropRules ? WithoutAiSuffix(p.info.name) : p.info.name;
		if (s.name != name || (s.human && !s.steamId)) {
			s.name = name;
			// In a 2v2 an account once told is kept, whatever the name of a player the AI plays for turns into.
			const uint64_t id = s.human ? SteamIdOf(m, s) : 0;
			if (id || (!m.dropRules && !IsWar(m))) s.steamId = id;
		}
		s.team = p.info.team;
		const int before = s.state;
		// The states only move forward: a reload for a rejoin or the game being torn down never undo a defeat or a victory. A drop may
		// defeat the player in the same second, so leaving is judged on the state before.
		if (!m.dropDecided && p.state >= 1 && p.state <= 3 && s.state != 3 && !(s.state == 2 && p.state == 1)) s.state = p.state;
		if (m.surrendered.count(s.index)) s.surrendered = true;
		if (m.dropRules && m.quitters.count(s.index) && !s.quit) {
			s.quit = s.gone = true;
			if (!s.left) s.leftAt = clock;
			LogI("league", "player %d left the game on purpose; they are gone", s.index);
		}
		if (s.local && m.ranked) {
			GameRecordFacts facts;
			if (GameStatsRecordOf(s.index, facts)) {
				m.facts = facts;
				m.factsRead = true;
			}
		}
		if (!s.human || s.local || mask < 0 || s.index >= 8 || s.index == localIndex) continue;
		const bool connected = (mask & (1 << s.index)) != 0;
		if (s.connected && !connected && before == 1 && !m.decided) {
			s.left = true;
			if (!s.quit) s.leftAt = clock;
			LogI("league", "player %d left the game while playing", s.index);
		}
		else if (!s.connected && connected && s.left && !s.gone) {
			s.left = false;
			LogI("league", "player %d is back in the game", s.index);
		}
		s.connected = connected;
		// The five minutes to come back are over: they left the game for good, and the AI keeps their army.
		if (m.dropRules && s.left && !s.gone && !m.decided && LeagueTeamDropOver(s.leftAt, clock)) {
			s.gone = true;
			LogI("league", "player %d did not come back in %d minutes; they left the game", s.index, static_cast<int>(kLeagueTeamDropWaitMs / 60000));
		}
	}
	if (!m.decided) {
		for (const auto &kv : m.seats) {
			if (kv.second.state != 3) continue;
			m.decided = true;
			m.decidedMs = clock;
			m.decidedTick = GetTickCount();
			LogI("league", "the game has a winner at %u s", clock / 1000);
			break;
		}
	}
	// Under the drop rules, every other side's players gone for good decide it: the side that stayed won, its report goes now, and the game
	// itself ends with its victory (TeamTick queues the defeat of each player gone, which every computer runs on the same tick).
	if (m.dropRules && !m.decided && !m.desync) {
		int ownTeam = -1;
		std::set<int> sides, standing;
		for (const auto &kv : m.seats) {
			const Seat &s = kv.second;
			if (!s.human) continue;
			sides.insert(s.team);
			if (s.local) ownTeam = s.team;
			if (!s.gone && !(s.local && s.state == 2)) standing.insert(s.team);
		}
		if (ownTeam >= 0 && sides.size() >= 2 && standing.size() == 1 && standing.count(ownTeam)) {
			m.decided = true;
			m.dropDecided = true;
			m.decidedMs = clock;
			m.decidedTick = GetTickCount();
			LogI("league", "the other side left the game for good at %u s: the game is this side's", clock / 1000);
		}
	}
}

// The game's time when the other side left and did not come back; -1 when nobody did. In a 2v2, only who left for good counts.
int64_t DropAtOf(const Match &m)
{
	int64_t at = -1;
	for (const auto &kv : m.seats) {
		const Seat &s = kv.second;
		if (s.local || !s.human || !s.left || (m.dropRules && !s.gone)) continue;
		if (at < 0 || s.leftAt < at) at = s.leftAt;
	}
	return at;
}

// What the game left, under g_mx. Empty when there is nothing to report.
bool BuildReport(const Match &m, LeagueReport &r, std::string &why)
{
	std::vector<LeagueSeat> seats;
	for (const auto &kv : m.seats) {
		const Seat &s = kv.second;
		LeagueSeat seat;
		seat.index = s.index;
		seat.steamId = s.human ? s.steamId : 0;
		seat.human = s.human;
		seat.name = s.name;
		seat.civ = s.civ;
		seat.team = s.team;
		seat.state = s.state;
		seat.local = s.local;
		seat.left = s.left;
		seat.surrendered = s.surrendered;
		// Under the drop rules a player who dropped is still in it while their five minutes last, but out when it ended: when they left
		// goes with them, and the league tells an abandon from it. The one closing the game leaves it now.
		if (m.dropRules) {
			seat.left = s.gone;
			// As signed numbers: mixed with the unsigned clocks, the -1 of a player who did not leave became 4294967295, and the league
			// refused the report.
			seat.leftAtMs = s.gone || s.left || s.quit ? static_cast<int64_t>(s.leftAt) : s.local ? static_cast<int64_t>(m.clockMs) : int64_t{-1};
		}
		seats.push_back(seat);
	}
	// The ticket of a ranked match knows both accounts: a report must go, or the server keeps the queue locked for hours.
	LeagueMatchTicket ticket;
	if (m.ranked && RankedTicketOf(m.rankedId, ticket)) {
		// A seat told by a name that is not one of the ticket's players is not trusted: the ticket fills it.
		for (LeagueSeat &s : seats) {
			if (!s.human || s.local || !s.steamId || m.ticketIds.empty()) continue;
			if (std::find(m.ticketIds.begin(), m.ticketIds.end(), s.steamId) != m.ticketIds.end()) continue;
			LogW("league", "seat %d had an account that is not in the ranked match; the match's own is used", s.index);
			s.steamId = 0;
		}
		// Against the staging server's practice bots the game's AI played their seats: each seat goes as a bot, in a 2v2 one of its team.
		for (const LeaguePlayerCard &p : ticket.players) {
			const uint64_t bot = _strtoui64(p.steamId.c_str(), nullptr, 10);
			if (!TourneyIsTestBot(bot)) continue;
			LeagueSeat *seat = nullptr;
			for (LeagueSeat &s : seats) {
				if (s.human) continue;
				if (!seat || (p.team > 0 && s.team == p.team && seat->team != p.team)) seat = &s;
			}
			if (!seat) continue;
			seat->human = true;
			seat->steamId = bot;
			LogI("league", "the game's AI played a practice bot of ranked match %lld (team %d)", static_cast<long long>(m.rankedId), seat->team);
		}
		LeagueSeatsFromTicket(seats, ticket, SteamOwnId());
	}
	int unknown = 0;
	for (const LeagueSeat &s : seats) {
		if (s.human && !s.steamId) unknown++;
	}
	if (unknown) LogW("league", "%d human players of the game could not be matched to a Steam account", unknown);
	LeagueDropRules rules;
	rules.ranked = m.ranked;
	rules.team = m.dropRules;
	// A cup match against a staging test bot was played by the game's AI in its seat: that seat goes as the bot, or the league could not
	// match the game to its match.
	{
		LeagueMatchKind kind = LeagueMatchKind::Normal;
		int64_t matchId = 0;
		if (LeagueParseRoomTag(m.info.roomTag, kind, matchId) && kind == LeagueMatchKind::Tournament) {
			const auto mine = LeagueTourneyMine();
			const TourneyNext &next = mine->mine.next;
			if (next.present && next.match == matchId && TourneyIsTestBot(next.opponent.steamId)) {
				// The other side's test bots, one for each seat the AI played: a 1v1's bot, or a team's two.
				std::vector<uint64_t> bots;
				for (const TourneyMember &b : next.opponent.members) {
					if (b.steamId) bots.push_back(b.steamId);
				}
				if (bots.empty()) bots.push_back(next.opponent.steamId);
				size_t k = 0;
				for (LeagueSeat &s : seats) {
					if (s.human || k >= bots.size()) continue;
					s.human = true;
					s.steamId = bots[k++];
				}
				LogI("league", "the game's AI played %u test bot(s) of tournament match %lld", static_cast<unsigned>(k), static_cast<long long>(matchId));
			}
		}
	}
	const LeagueOutcome outcome = LeagueResolve(seats, m.desync, rules);
	r.players = LeagueReportPlayers(seats, outcome);
	// A 2v2's teams are the ticket's sides, whichever player has the lower index in the game.
	if (m.team && ticket.id) {
		const std::vector<LeagueMatchTeam> sides = LeagueTicketTeams(ticket);
		const bool known = std::all_of(r.players.begin(), r.players.end(), [&](const LeagueReportPlayer &p) { return LeagueSideOf(sides, p.steamId) != 0; });
		if (known) {
			for (LeagueReportPlayer &p : r.players) p.team = LeagueSideOf(sides, p.steamId);
		}
	}
	const bool practice = IsWar(m) && !unknown && m.info.members.size() == 1 && r.players.size() == 1;
	if (r.players.size() < 2 && !practice) {
		why = "fewer than two players with a Steam account";
		return false;
	}
	r.startedAt = m.info.startedAtMs ? m.info.startedAtMs : m.localStartMs;
	if (!m.info.startedAtMs) LogW("league", "the room never said when the host started the game; the report uses this computer's start");
	r.key = LeagueMatchKey(m.info.lobby, r.startedAt);
	LeagueParseRoomTag(m.info.roomTag, r.kind, r.matchId);
	r.map = m.info.map;
	r.contentKey = m.info.contentKey;
	r.durationMs = m.decided ? m.decidedMs : m.clockMs;
	r.endedBy = outcome.endedBy;
	r.dropAtMs = DropAtOf(m);
	{
		std::lock_guard<std::mutex> lock(g_syncMx);
		r.hashes = g_checkpoints.Hashes();
		if (r.kind != LeagueMatchKind::Normal && !g_tickStats.Empty()) {
			std::vector<LeagueStatsSeat> statSeats;
			for (const LeagueSeat &s : seats) {
				LeagueStatsSeat x;
				x.index = s.index;
				x.steamId = s.steamId ? std::to_string(s.steamId) : std::string();
				x.name = s.name;
				x.team = s.team;
				statSeats.push_back(x);
			}
			r.stats = LeagueStatsJson(g_tickStats, statSeats);
		}
	}
	if (outcome.localLeft) LogI("league", "this player left the game before it was decided");
	if (IsWar(m)) {
		Json body = WarReportBody(m.info.lobby, m.info.startedAtMs, m.warActor, r, m.decided);
		if (body.type == Json::Object && !m.steamWar.empty()) {
			body.Set("steamWar", Json::MakeString(m.steamWar));
			// LeagueReportPlayers omits bots and unrecognised seats. They cannot silently turn a practice into a ranked duel.
			if (seats.size() != r.players.size() || r.endedBy == "disconnect") body.Set("unranked", Json::MakeBool(true));
		}
		QueueWarReport(m.warActor, body);
	}
	return true;
}

}

namespace {
// Writing the engine stream can call VFS and game callbacks. Never keep the match lock during the write.
WarCaptureContext CaptureWarEnd(bool menu, const WarCaptureContext *previous = nullptr)
{
	WarCaptureContext ctx;
	bool save = false;
	{
		std::lock_guard<std::mutex> lock(g_mx);
		Match &m = g_match;
		if (!m.active || !IsWar(m) || m.desync || (!menu && (!m.decided || (!previous && m.replaySaved))) ||
			!*reinterpret_cast<void **>(addr::kGame) ||
			reinterpret_cast<IsDemo_t>(addr::kIsDemoPlayback)()) return {};
		if (previous && previous->actor == m.warActor && previous->lobby == m.info.lobby &&
			previous->startedAt == m.info.startedAtMs) return {};
		if (menu) {
			NoteWarStart(m);
			Poll(m);
		}
		if (!m.warActor || m.warActor != SteamOwnId() || !m.info.startedAtMs || SteamCurrentRoom().id != m.info.lobby) return {};
		ctx = {m.warActor, m.info.lobby, m.info.startedAtMs};
		const DWORD now = GetTickCount();
		// A defeated player's menu can appear while their allies are still playing.
		std::set<int> standing;
		for (const auto &entry : m.seats) {
			const Seat &seat = entry.second;
			if (seat.state == 1 && !seat.left && !seat.surrendered) standing.insert(seat.team);
		}
		const bool surrendered = menu && !m.surrendered.empty() && standing.size() == 1;
		if (m.desync || (!m.decided && !surrendered)) return {};
		if (!m.replaySaved && (!m.lastReplayTry || now - m.lastReplayTry >= 2000)) {
			m.lastReplayTry = now ? now : 1;
			save = true;
		}
	}
	if (save) {
		std::string path;
		if (SpectatorSaveWarReplay(ctx.lobby, ctx.startedAt, path)) {
			{
				std::lock_guard<std::mutex> lock(g_mx);
				if (g_match.info.lobby == ctx.lobby && g_match.info.startedAtMs == ctx.startedAt) g_match.replaySaved = true;
			}
			SaveWarReplay(ctx, path, (ModRulesActive() & kRuleFreeAttach) != 0);
		}
	}
	return ctx;
}
}

WarCaptureContext WarFinalState(bool endMenu, const WarCaptureContext &previous)
{
	return CaptureWarEnd(endMenu, &previous);
}

namespace leagueclient_impl {

void MatchTick()
{
	WarReportsTick();
	bool ranked = false, over = false;
	int64_t rankedId = 0;
	{
		std::lock_guard<std::mutex> lock(g_mx);
		ranked = g_match.active && g_match.ranked;
		rankedId = g_match.rankedId;
		over = g_match.decided || g_match.desync;
	}
	PauseTick(ranked, rankedId, false, over);
	TeamTick();
	ReportIfDecided();
	if (over) CaptureWarEnd(false);
	std::lock_guard<std::mutex> lock(g_mx);
	if (g_match.active && GetTickCount() - g_match.lastPoll >= kPollMs) {
		g_match.lastPoll = GetTickCount();
		NoteWarStart(g_match);
		Poll(g_match);
	}
	if (SteamLeagueEnabled() || GetTickCount() - g_out.lastCheck < kSendCheckMs) return;
	g_out.lastCheck = GetTickCount();
	LoadOutbox();
	if (g_out.sending || (g_out.items.empty() && !g_out.dirty)) return;
	const int64_t now = NowMs();
	const std::string own = std::to_string(SteamOwnId());
	bool due = g_out.dirty;
	for (const LeagueQueuedReport &q : g_out.items) due = due || (q.steamId == own && q.nextAt <= now);
	if (due && LeagueLinked()) KickSender();
}

}

std::vector<MatchTag> LeagueGameTags()
{
	std::lock_guard<std::mutex> lock(g_mx);
	return ReadTags();
}

void LeagueMatchPlaying(const LeagueMatchInfo &info)
{
	if (!info.lobby || SpectatorWatching() || SpectatorViewing() || reinterpret_cast<IsDemo_t>(addr::kIsDemoPlayback)()) return;
	LeagueMatchKind kind = LeagueMatchKind::Normal;
	int64_t matchId = 0;
	const bool ranked = LeagueParseRoomTag(info.roomTag, kind, matchId) && kind == LeagueMatchKind::Ranked;
	if (ranked) RankedGameStarted(matchId, info.lobby);
	// By the room's data only: whether the AI plays for a player who drops has to be the same on every computer. A cup game of teams
	// plays as a ranked 2v2.
	const bool team = info.team && (ranked || kind == LeagueMatchKind::Tournament);
	const bool dropRules = ranked || kind == LeagueMatchKind::Tournament;
	std::lock_guard<std::mutex> lock(g_mx);
	if (!g_match.active || g_match.info.lobby != info.lobby) {
		ResetMatch();
		g_match.active = true;
		g_match.info = info;
		g_match.localStartMs = NowMs();
		g_match.ranked = ranked;
		g_match.team = team;
		g_match.dropRules = dropRules;
		g_match.rankedId = ranked ? matchId : 0;
		g_match.teamId = team ? matchId : 0;
		g_rankedNow = ranked;
		g_teamNow = team;
		g_dropNow = dropRules;
		NoteWarStart(g_match);
		LogI("league", "recording the online game%s (%s)", team ? (ranked ? ", a ranked 2v2" : ", a cup game of teams") : "", LeagueLinked() ? "it will be reported" : "the account is not linked, so it won't be reported");
		NoteTaggedGame(g_match, kind);
		return;
	}
	Match &m = g_match;
	if (!m.info.startedAtMs) m.info.startedAtMs = info.startedAtMs;
	if (m.info.map.name.empty()) m.info.map = info.map;
	if (m.info.contentKey.empty()) m.info.contentKey = info.contentKey;
	if (m.info.roomTag.empty()) m.info.roomTag = info.roomTag;
	if (info.war) m.info.war = true;
	if (ranked && !m.ranked) {
		m.ranked = true;
		m.rankedId = matchId;
		g_rankedNow = true;
	}
	if (team && !m.team) {
		m.team = true;
		m.teamId = matchId;
		g_teamNow = true;
	}
	if (dropRules && !m.dropRules) {
		m.dropRules = true;
		g_dropNow = true;
	}
	NoteTaggedGame(m, kind);
	for (const auto &member : info.members) {
		const bool known = std::any_of(m.info.members.begin(), m.info.members.end(), [&](const std::pair<uint64_t, std::string> &k) { return k.first == member.first; });
		if (!known) m.info.members.push_back(member);
	}
	NoteWarStart(m);
}

namespace {

// Not under g_mx: the report goes to the outbox and the sender. The ranked queue learns its game was played.
void QueueReport(const LeagueReport &report, bool ranked, int64_t rankedId, const GameRecordFacts &facts, bool factsRead)
{
	// A WAR practice against the AI is visible to its clan only.
	if (report.players.size() < 2) return;
	unsigned wins = 0;
	for (const LeagueReportPlayer &p : report.players) wins += p.result == "win" ? 1 : 0;
	LogI("league", "online game over after %u s (%s, %s), %u players, %u winners, %u checkpoints", report.durationMs / 1000, report.endedBy.c_str(),
		LeagueMatchKindId(report.kind), static_cast<unsigned>(report.players.size()), wins, static_cast<unsigned>(report.hashes.size()));
	if (SteamLeagueEnabled()) {
		if (ranked && report.kind == LeagueMatchKind::Ranked) RankedGameReported(report, OwnId(), facts, factsRead);
		return;
	}
	std::string token, steamId;
	if (!AccountFor(token, steamId)) {
		LogI("league", "the account is not linked: the game is not reported");
		if (ranked) RankedGameEnded(rankedId);
		return;
	}
	if (report.kind == LeagueMatchKind::Ranked) RankedGameReported(report, steamId, facts, factsRead);
	LeagueQueuedReport item;
	item.steamId = steamId;
	item.body = LeagueReportJson(report);
	item.createdAt = NowMs();
	std::lock_guard<std::mutex> lock(g_mx);
	LoadOutbox();
	LeagueQueueAdd(g_out.items, item);
	g_out.dirty = true;
	KickSender();
}

// A game is reported once it is decided, a moment later (for what is still settling to land): who won does not change after, and
// the result is not held up by whoever stays in the game to look at it.
void ReportIfDecided()
{
	LeagueReport report;
	bool ready = false, ranked = false, factsRead = false;
	int64_t rankedId = 0;
	GameRecordFacts facts;
	{
		std::lock_guard<std::mutex> lock(g_mx);
		Match &m = g_match;
		if (!m.active || !m.decided || m.reported || m.desync || !m.decidedTick || GetTickCount() - m.decidedTick < kDecidedSettleMs) return;
		Poll(m);
		if (IsWar(m)) {
			NoteWarStart(m);
			// The registry needs the shared key and the whole roster. Let the next poll fill any seat still unknown.
			if (!m.info.startedAtMs || !m.warActor) return;
			size_t humans = 0;
			for (const auto &kv : m.seats) {
				if (!kv.second.human) continue;
				if (!kv.second.steamId) return;
				++humans;
			}
			if (humans < m.info.members.size()) return;
		}
		std::string why;
		ready = BuildReport(m, report, why);
		// Not buildable yet (an account still unknown): the game's end tries again.
		if (!ready) return;
		m.reported = true;
		ranked = m.ranked;
		rankedId = m.rankedId;
		facts = m.facts;
		factsRead = m.factsRead;
	}
	LogI("league", "the game is decided: its report goes now, while the game goes on");
	QueueReport(report, ranked, rankedId, facts, factsRead);
}

}

// Whether the online game that just ended on this computer was over (a winner, a surrender, a decided drop) rather than cut off.
std::atomic<bool> g_lastGameOver{false};

void LeagueMatchEnded()
{
	g_lastGameOver = false;
	LeagueReport report;
	std::string why;
	bool ready = false, ranked = false, factsRead = false, isolated = false;
	int64_t rankedId = 0;
	GameRecordFacts facts;
	{
		std::lock_guard<std::mutex> lock(g_mx);
		g_rankedNow = false;
		g_teamNow = false;
		g_dropNow = false;
		if (!g_match.active) {
			why = "it was not recorded";
		}
		else if (g_match.reported) {
			// Reported when it was decided.
			ResetMatch();
			g_lastGameOver = true;
			return;
		}
		else if (g_match.isolated && !g_match.decided) {
			// The match continues elsewhere. This peer cannot infer a
			// winner from its divergent state or return to its defeated seat.
			isolated = true;
			g_lastGameOver = true;
			rankedId = g_match.rankedId;
			why = "local desync after defeat before a result";
			ResetMatch();
		}
		else {
			NoteWarStart(g_match);
			Poll(g_match);
			ranked = g_match.ranked;
			rankedId = g_match.rankedId;
			facts = g_match.facts;
			factsRead = g_match.factsRead;
			ready = BuildReport(g_match, report, why);
			if (ready && report.endedBy == "disconnect")
				telemetry::Signal(telemetry::Disconnected | (report.durationMs < 1000 ? telemetry::StartFailed : 0u));
			ResetMatch();
		}
	}
	if (!ready) {
		if (!why.empty() && why != "it was not recorded") LogI("league", "the online game is not reported: %s", why.c_str());
		// Without a report the queue follows the server again instead of staying in the match.
		RankedGameEnded(rankedId, !isolated);
		return;
	}
	// Only a game this computer lost the connection to (no winner, or this player gone) is one to come back to.
	g_lastGameOver = report.endedBy != "disconnect";
	QueueReport(report, ranked, rankedId, facts, factsRead);
}

bool LeagueLastGameOver()
{
	return g_lastGameOver.exchange(false);
}

void LeagueMatchSurrendered(int player)
{
	std::lock_guard<std::mutex> lock(g_mx);
	if (g_match.active) g_match.surrendered.insert(player);
}

void LeagueMatchDesync()
{
	std::lock_guard<std::mutex> lock(g_mx);
	if (g_match.active) g_match.desync = true;
}

void LeagueMatchIsolated()
{
	std::lock_guard<std::mutex> lock(g_mx);
	if (g_match.active) g_match.isolated = true;
}

bool LeagueMatchRanked()
{
	return g_rankedNow;
}

bool LeagueMatchDropRules()
{
	return g_dropNow;
}

bool LeagueMatchRankedTeam()
{
	return g_teamNow;
}


void LeagueMatchPlayerQuit(int player)
{
	std::lock_guard<std::mutex> lock(g_mx);
	if (g_match.active && g_match.dropRules) g_match.quitters.insert(player);
}

leaguereturn::Seat LeagueReturnSeat(int player)
{
	std::lock_guard<std::mutex> lock(g_mx);
	const auto &m = g_match;
	const auto it = m.seats.find(player);
	if (!m.active || !m.dropRules || it == m.seats.end()) return {};
	const auto &s = it->second;
	return {m.info.lobby, s.steamId, s.human, s.local, s.state == layout::kStatePlaying,
		s.quit || s.surrendered || m.quitters.count(player) || m.surrendered.count(player), s.gone,
		m.decided || m.reported || m.desync || m.isolated};
}

namespace leagueclient_impl {

bool MatchTeamGame(TeamGame &out)
{
	std::lock_guard<std::mutex> lock(g_mx);
	if (!g_match.active || !g_match.dropRules) return false;
	out = TeamGame();
	out.team = g_match.team;
	out.ranked = g_match.ranked;
	// Consecutive ranked duels also need distinct drop notifications.
	out.matchId = g_match.ranked ? g_match.rankedId : g_match.teamId;
	out.clockMs = g_match.clockMs;
	out.decided = g_match.decided || g_match.desync;
	out.dropWon = g_match.dropDecided && !g_match.desync;
	for (const auto &kv : g_match.seats) {
		const Seat &s = kv.second;
		if (!s.human) continue;
		TeamSeat t;
		t.index = s.index;
		t.team = s.team;
		t.name = s.name;
		t.steamId = s.steamId;
		t.local = s.local;
		t.connected = s.local || !s.left;
		t.gone = s.gone;
		t.quit = s.quit;
		t.leftAt = s.leftAt;
		out.seats.push_back(t);
	}
	return true;
}

}

bool LeagueSurrenderLocked()
{
	std::lock_guard<std::mutex> lock(g_mx);
	return g_match.active && g_match.ranked && !g_match.decided && !LeagueSurrenderAllowed(true, g_match.clockMs);
}

void LeagueSyncAfterAdvance(void *transport)
{
	if (!transport) return;
	const char *t = static_cast<const char *>(transport);
	const uint32_t tick = *reinterpret_cast<const uint32_t *>(t + kTransportTick);
	if (!tick) return;
	std::lock_guard<std::mutex> lock(g_syncMx);
	g_checkpoints.Add(tick - 1, *reinterpret_cast<const uint32_t *>(t + kTransportPrevHash));
	// The stats of a ranked or tournament game, at the same ticks on every computer: the league compares the two reports' numbers.
	if (!g_dropNow || !g_tickStats.Due(tick)) return;
	StatSample samples[kStatMaxPlayers];
	bool active[kStatMaxPlayers];
	if (!GameStatsReadAll(samples, active)) return;
	for (int i = 0; i < kStatMaxPlayers; i++) {
		if (!active[i]) continue;
		LeagueStatsPoint p;
		p.tick = tick;
		p.ms = samples[i].ms;
		std::copy(std::begin(samples[i].values), std::end(samples[i].values), std::begin(p.values));
		g_tickStats.Add(i, p);
	}
}
