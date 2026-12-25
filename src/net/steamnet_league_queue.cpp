// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 THIONG
// Part of Imperivm Liga Steam. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#include "net/steamnet_internal.h"
#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <ctime>
#include <map>
#include <mutex>
#include <string>
#include <vector>
#include "core/buildid.h"
#include "core/league.h"
#include "core/log.h"
#include "core/version.h"
#include "net/nettune.h"
#include "net/steamleague.h"
#include "net/steamleague_queue.h"

using namespace steamnet_impl;

namespace {
using steamqueue::Number;
using Phase = SteamQueuePhase;
constexpr auto kStopped = "The search stopped. Search again when you are ready.";
constexpr auto kCancelled = "The match was called off before it started. Nobody is penalised.";
constexpr auto kOffline = "Steam is not available. Open Steam and try again.";
// The extra time is only for Steam to deliver actions made before the displayed deadline.
constexpr int64_t kDeliveryMs = 5000;

struct Search {
	SteamQueueView view;
	unsigned generation = 0;
	uint64_t lobby = 0, owner = 0, call = 0;
	int seats = 0, glory = 0, wins = 0, losses = 0;
	std::string key, offer, seat;
	uint64_t nextStep = 0, nextSearch = 0, fullSince = 0, lostSince = 0;
	std::map<uint64_t, uint64_t> skipUntil;
	unsigned oneWay = 0;
	bool ready = false;
};
Search q;
std::mutex viewLock;
SteamQueueView shown;
unsigned generation = 0;

// Steam may complete a creation or an entry after the player cancelled. Keep its handle until then to leave the correct lobby.
enum class Operation { List, Create, Join };
struct Pending {
	Operation operation;
	uint64_t until, target;
};
std::map<uint64_t, Pending> calls;
uint64_t listCall = 0;
bool refreshBrowser = false;
uint64_t retiring = 0, retireAt = 0;

int64_t Now()
{
	return q.view.clockBase + SteamTickMs();
}

void Publish()
{
	std::lock_guard<std::mutex> lock(viewLock);
	if (generation == q.generation) shown = q.view;
}

bool Set(const char *key, const std::string &value)
{
	return S.SteamAPI_ISteamMatchmaking_SetLobbyData(g_steam.mm, q.lobby, key, value.c_str());
}

void Say(const char *key, const std::string &value)
{
	S.SteamAPI_ISteamMatchmaking_SetLobbyMemberData(g_steam.mm, q.lobby, key, value.c_str());
}

std::string Member(uint64_t id, const char *key)
{
	const char *v = S.SteamAPI_ISteamMatchmaking_GetLobbyMemberData(g_steam.mm, q.lobby, id, key);
	return v ? v : "";
}

void Drop()
{
	if (q.lobby) S.SteamAPI_ISteamMatchmaking_LeaveLobby(g_steam.mm, q.lobby);
	q.lobby = q.owner = q.call = q.fullSince = q.lostSince = 0;
	q.oneWay = 0;
}

void Reset(bool started)
{
	if (started && q.lobby && q.view.room && q.view.phase == Phase::Ready) {
		// During loading, some peers still see the ready panel. A disappearing host here looks like a cancelled match.
		Say("seat", "playing");
		if (retiring) S.SteamAPI_ISteamMatchmaking_LeaveLobby(g_steam.mm, retiring);
		retiring = q.lobby;
		retireAt = GetTickCount64() + 15000;
		q.lobby = 0;
	}
	Drop();
	q = {};
}

void Fail(const char *error)
{
	LogW("league", "Steam queue: %s", error);
	Drop();
	q.view.phase = Phase::Failed;
	q.view.error = error;
	Publish();
}

void Retry(uint64_t rejected = 0)
{
	if (rejected) q.skipUntil[rejected] = GetTickCount64() + 15000;
	Drop();
	q.nextSearch = GetTickCount64() + 1000 + g_steam.me % 1000;
}

void Track(Operation op, uint64_t call, uint64_t target = 0)
{
	if (!call) {
		Fail(kStopped);
		return;
	}
	q.call = call;
	if (op == Operation::List) listCall = call;
	calls[call] = {op, GetTickCount64() + 22000, target};
}

void SearchList()
{
	if (listCall) return;
	{
		std::lock_guard<std::mutex> lock(g_lock);
		// Give an already running browser query one second to finish. Steam supersedes it with the league query.
		if (g_search.loading) {
			if (GetTickCount() - g_search.loadingSince < 1000) return;
			refreshBrowser = true;
			g_search.loading = false;
		}
	}
	++g_lobbySearchEpoch;
	S.SteamAPI_ISteamMatchmaking_AddRequestLobbyListStringFilter(g_steam.mm, "irq", q.key.c_str(), k_ELobbyComparisonEqual);
	S.SteamAPI_ISteamMatchmaking_AddRequestLobbyListDistanceFilter(g_steam.mm, k_ELobbyDistanceFilterWorldwide);
	S.SteamAPI_ISteamMatchmaking_AddRequestLobbyListResultCountFilter(g_steam.mm, 100);
	Track(Operation::List, S.SteamAPI_ISteamMatchmaking_RequestLobbyList(g_steam.mm));
}

int MemberCount(uint64_t id)
{
	return S.SteamAPI_ISteamMatchmaking_GetNumLobbyMembers(g_steam.mm, id);
}

void Matches(unsigned count)
{
	if (q.view.phase != Phase::Searching || (q.lobby && MemberCount(q.lobby) >= q.seats)) return;
	int seen = q.lobby ? MemberCount(q.lobby) : 1;
	uint64_t best = 0;
	int bestGap = 0;
	const int64_t now = Now();
	const auto tick = GetTickCount64();
	for (auto it = q.skipUntil.begin(); it != q.skipUntil.end();) {
		if (it->second <= tick) it = q.skipUntil.erase(it);
		else ++it;
	}
	unsigned compatible = 0;
	for (unsigned i = 0; i < (std::min)(count, 100u); ++i) {
		const uint64_t id = S.SteamAPI_ISteamMatchmaking_GetLobbyByIndex(g_steam.mm, static_cast<int>(i));
		if (!id || id == q.lobby || id == retiring || q.skipUntil.count(id) || Data(id, "irq") != q.key ||
			!Data(id, "offer").empty() || !Data(id, "room").empty() || !Data(id, "irm").empty() ||
			Data(id, "playing") == "1" || Data(id, "imperivm") == "1") continue;
		const auto lead = Number(Data(id, "lead"));
		if (!lead || lead == g_steam.me || (q.seats == 2 && SteamDuelExcluded(lead))) continue;
		// The search returns only open lobbies, but some Steam clients have no cached member count before JoinLobby.
		const int n = (std::max)(1, MemberCount(id));
		if (n >= q.seats) continue;
		const uint64_t score = Number(Data(id, "glory"), UINT64_MAX);
		const uint64_t since = Number(Data(id, "since"));
		if (score > 1000000 || !since || since > static_cast<uint64_t>(now + 10000)) continue;
		const int glory = static_cast<int>(score);
		if (!steamqueue::InWindow(q.view.window, glory) ||
			!steamqueue::InWindow(steamqueue::Window(glory, now - static_cast<int64_t>(since)), q.glory)) continue;
		seen += n;
		++compatible;
		const int gap = std::abs(glory - q.glory);
		if (steamqueue::BetterLobby(q.lobby, id, best, gap, bestGap)) {
			best = id;
			bestGap = gap;
		}
	}
	q.view.searching = seen;
	q.nextSearch = tick + 4000 + g_steam.me % 1500;
	const bool alone = q.lobby && q.owner == g_steam.me && MemberCount(q.lobby) == 1;
	if (!alone || !compatible || best) q.oneWay = 0;
	LogI("league", "Steam queue %s: %u listed, %u compatible, %d waiting, target %s", q.view.queue.c_str(), count, compatible, seen, best ? "found" : "none");
	// The larger lobby normally joins us. If it cannot see us, withdraw our empty listing and try as a guest.
	if (alone && compatible && !best && ++q.oneWay >= 3) {
		if (S.SteamAPI_ISteamMatchmaking_SetLobbyJoinable(g_steam.mm, q.lobby, false)) {
			if (MemberCount(q.lobby) == 1) {
				LogI("league", "retrying a one-sided Steam listing as a guest");
				Retry();
			}
			else S.SteamAPI_ISteamMatchmaking_SetLobbyJoinable(g_steam.mm, q.lobby, true);
		}
	} else if (best && !(q.lobby && q.owner == g_steam.me && MemberCount(q.lobby) > 1)) {
		Drop();
		Track(Operation::Join, S.SteamAPI_ISteamMatchmaking_JoinLobby(g_steam.mm, best), best);
	} else if (!q.lobby) {
		// Steam only allows one regular lobby. Invisible lobbies are searchable and coexist with the unlisted game room.
		Track(Operation::Create, S.SteamAPI_ISteamMatchmaking_CreateLobby(g_steam.mm, k_ELobbyTypeInvisible, q.seats));
	}
}

void Enter(uint64_t id, bool created)
{
	q.lobby = id;
	q.owner = S.SteamAPI_ISteamMatchmaking_GetLobbyOwner(g_steam.mm, id);
	if (created) {
		if (q.owner != g_steam.me || !Set("lead", std::to_string(q.owner)) || !Set("since", std::to_string(q.view.since)) ||
			!Set("glory", std::to_string(q.glory)) || !Set("irq", q.key)) {
			Fail(kStopped);
			return;
		}
	} else if (!q.owner || q.owner != Number(Data(id, "lead")) || Data(id, "irq") != q.key ||
		S.SteamAPI_ISteamMatchmaking_GetLobbyMemberLimit(g_steam.mm, id) != q.seats) {
		Retry(id);
		return;
	}
	Say("glory", std::to_string(q.glory));
	Say("wins", std::to_string(q.wins));
	Say("losses", std::to_string(q.losses));
	Say("irq", q.key);
	LogI("steam", "%s queue in lobby %llu", q.view.queue.c_str(), id);
}

bool ReadCards(std::vector<LeaguePlayerCard> &cards)
{
	for (int i = 0; i < q.seats; ++i) {
		const uint64_t id = S.SteamAPI_ISteamMatchmaking_GetLobbyMemberByIndex(g_steam.mm, q.lobby, i);
		if (!id || (q.seats == 2 && SteamDuelExcluded(id)) || Member(id, "irq") != q.key) return false;
		const auto glory = Number(Member(id, "glory"), UINT64_MAX);
		const auto wins = Number(Member(id, "wins"), UINT64_MAX);
		const auto losses = Number(Member(id, "losses"), UINT64_MAX);
		if (glory > 1000000 || wins > 10000000 || losses > 10000000) return false;
		LeaguePlayerCard card;
		card.steamId = std::to_string(id);
		card.name = Name(id);
		card.glory = static_cast<int>(glory);
		card.wins = static_cast<int>(wins);
		card.losses = static_cast<int>(losses);
		card.standing = true;
		card.tier = LeagueIndexTier(LeagueDivisionIndex(card.glory));
		card.division = LeagueIndexDivision(LeagueDivisionIndex(card.glory));
		cards.push_back(card);
	}
	return steamqueue::Arrange(cards, std::to_string(q.owner), std::to_string(g_steam.me), q.seats);
}

void Offer(int64_t now)
{
	std::vector<LeaguePlayerCard> cards;
	if (!ReadCards(cards)) return;
	const std::string roster = Fnv(steamqueue::Roster(cards));
	std::string offer = Data(q.lobby, "offer");
	if (q.owner == g_steam.me && offer.empty()) {
		offer = std::to_string(now + kSteamAcceptMs) + "/" + roster;
		if (!S.SteamAPI_ISteamMatchmaking_SetLobbyJoinable(g_steam.mm, q.lobby, false) || !Set("offer", offer)) {
			Fail(kStopped);
			return;
		}
	}
	if (offer.empty()) return;
	const auto slash = offer.find('/');
	if (slash == std::string::npos || offer.substr(slash + 1) != roster) return;
	const auto deadline = Number(offer.substr(0, slash));
	if (deadline <= static_cast<uint64_t>(now) || deadline > static_cast<uint64_t>(now + kSteamAcceptMs + 10000)) {
		Fail(kCancelled);
		return;
	}
	q.offer = offer;
	// A list request may still be in flight when the last seat fills. Its timeout no longer cancels this offer.
	q.call = 0;
	q.view.players = cards;
	q.view.acceptBy = static_cast<int64_t>(deadline);
	q.view.matchId = steamqueue::MatchId(q.lobby, q.view.acceptBy);
	q.view.phase = Phase::Found;
	LogI("league", "Steam %s match %lld offered", q.view.queue.c_str(), q.view.matchId);
}

bool GameStarted()
{
	return g_lobby && g_lobby == q.view.room && (g_startedAt || Data(g_lobby, "playing") == "1");
}

void Answers(int64_t now)
{
	const bool host = q.owner == g_steam.me;
	auto &view = q.view;
	const bool ready = view.phase == Phase::Ready;
	if (Data(q.lobby, "offer") != q.offer) {
		Fail(kCancelled);
		return;
	}
	const bool here = view.room && g_lobby == view.room && SteamQueueRoomMatches(view.room);
	bool everyone = view.phase == Phase::Accepted, allReady = true;
	for (auto &card : view.players) {
		const uint64_t id = Number(card.steamId);
		if (!InLobby(q.lobby, id)) {
			Fail(kCancelled);
			return;
		}
		if (!ready) {
			card.accepted = Member(id, "accept") == q.offer;
			everyone &= card.accepted;
		}
		const auto seat = Member(id, "seat");
		card.inRoom = here && (seat == "in" || seat == "ready" || seat == "playing") && InLobby(view.room, id);
		card.ready = card.inRoom && (seat == "ready" || seat == "playing") && (id != g_steam.me || q.ready);
		allReady &= card.ready;
	}
	if (!ready) {
		if (everyone) {
			uint64_t at = Number(Data(q.lobby, "accepted"));
			if (host && !at && now < view.acceptBy + kDeliveryMs) {
				at = static_cast<uint64_t>((std::min)(now, view.acceptBy));
				if (!Set("accepted", std::to_string(at))) {
					Fail(kCancelled);
					return;
				}
			}
			if (at && at <= static_cast<uint64_t>(view.acceptBy) && at >= static_cast<uint64_t>(view.acceptBy - kSteamAcceptMs)) {
				view.phase = Phase::Ready;
				// Stop matching the search filter even if Steam still lists this closed lobby during play.
				if (host && !Set("irq", "matched")) LogW("league", "could not retire the Steam queue listing");
				view.readyAt = static_cast<int64_t>(at);
				LogI("league", "Steam match %lld accepted", view.matchId);
				return;
			}
		}
		if (view.phase == Phase::Found && now >= view.acceptBy) Fail("You did not accept in time.");
		else if (now >= view.acceptBy + kDeliveryMs) Fail(kCancelled);
		return;
	}
	if (!view.room) {
		const uint64_t room = Number(Data(q.lobby, "room"));
		const uint64_t at = Number(Data(q.lobby, "roomAt"));
		if (room && room != q.lobby && CSteamID(room).IsLobby() && at >= static_cast<uint64_t>(view.readyAt) &&
			at < static_cast<uint64_t>(view.readyAt + kSteamRoomMs) && at <= static_cast<uint64_t>(now + 10000)) {
			view.roomAt = static_cast<int64_t>(at);
			view.room = room;
		} else if (now >= view.readyAt + kSteamRoomMs + (host ? 0 : kDeliveryMs)) Fail(kCancelled);
		return;
	}
	if (!allReady && now >= view.roomAt + kSteamReadyMs + (q.ready ? kDeliveryMs : 0) && !GameStarted()) {
		LogW("league", "Steam match %lld cancelled: missing a ready player in the game room", view.matchId);
		Fail(kCancelled);
		return;
	}
	const std::string seat = !here ? "out" : q.ready ? "ready" : "in";
	if (seat != q.seat) {
		Say("seat", seat);
		q.seat = seat;
	}
}

void Step(uint64_t tick)
{
	const int64_t now = Now();
	auto &view = q.view;
	view.window = steamqueue::Window(q.glory, now - view.since);
	if (g_lobby && g_lobby != view.room && (g_startedAt || Data(g_lobby, "playing") == "1")) {
		LogW("league", "Steam queue cancelled: already playing in another room");
		Fail(kCancelled);
		return;
	}
	if (q.lobby) {
		const int count = MemberCount(q.lobby);
		const bool owner = q.owner == S.SteamAPI_ISteamMatchmaking_GetLobbyOwner(g_steam.mm, q.lobby);
		const bool searching = view.phase == Phase::Searching;
		bool online = true;
		if (view.room && S.SteamAPI_ISteamUser_BLoggedOn) {
			auto *user = S.SteamAPI_SteamUser_v023();
			online = user && S.SteamAPI_ISteamUser_BLoggedOn(user);
		}
		if (!online || !owner || !InLobby(q.lobby, g_steam.me) || (!searching && count != q.seats)) {
			if (searching) Retry();
			else if (!view.room) Fail(kCancelled);
			else {
				// Keep the delivery grace period, but withdraw permission to start immediately.
				for (auto &card : view.players) card.ready = false;
				if (!q.lostSince) q.lostSince = tick;
				else if (tick - q.lostSince > kDeliveryMs && !GameStarted()) Fail(kCancelled);
			}
			return;
		}
		q.lostSince = 0;
		if (!searching) {
			Answers(now);
			return;
		}
		if (count >= q.seats) {
			if (!q.fullSince) q.fullSince = tick;
			if (tick - q.fullSince > 12000) Retry();
			else Offer(now);
			return;
		}
		q.fullSince = 0;
		if (!Data(q.lobby, "offer").empty()) {
			Retry();
			return;
		}
	}
	if (!q.call && tick >= q.nextSearch) SearchList();
}

}

SteamQueueView SteamQueueState()
{
	std::lock_guard<std::mutex> lock(viewLock);
	return shown;
}

void SteamQueueJoin(const std::string &queue, int glory, int wins, int losses)
{
	const bool online = SteamOnlineReady();
	unsigned ticket;
	{
		std::lock_guard<std::mutex> lock(viewLock);
		if (shown.phase != Phase::Idle && shown.phase != Phase::Failed) return;
		ticket = ++generation;
		shown = {};
		shown.queue = queue;
		shown.phase = online ? Phase::Searching : Phase::Failed;
		if (!online) {
			shown.error = kOffline;
			return;
		}
	}
	Post([=] {
		Reset(false);
		q.generation = ticket;
		q.view.queue = queue;
		ISteamUtils *utils = S.SteamAPI_SteamUtils_v011();
		if ((queue != "1v1" && queue != "2v2") || glory < 0 || glory > 1000000 || wins < 0 || losses < 0 ||
			wins > 10000000 || losses > 10000000 || !g_steam.me || !g_steam.mm || !utils ||
			S.SteamAPI_ISteamUtils_GetAppID(utils) != 752580) {
			Fail(kOffline);
			return;
		}
		if (!BuildShaValid(BuildSha256())) {
			Fail("This game could not read its own mod DLL, so it cannot join rooms that check the build. Reinstall Imperivm Liga Steam.");
			return;
		}
		const auto key = OwnKey();
		if (key.empty()) {
			Fail("Your content is still being checked: try again in a few seconds.");
			return;
		}
		q.key = "ir-s1-" + queue + "-" + Fnv(std::string(ModVersionText()) + "/" + BuildSha256() + "/" + key + "/" + NetRulesLevel());
		q.seats = queue == "2v2" ? 4 : 2;
		q.glory = glory;
		q.wins = wins;
		q.losses = losses;
		q.view.phase = Phase::Searching;
		// Sampling two whole-second clocks every frame made the countdown jump when their second boundaries differed.
		const unsigned server = SteamServerSeconds();
		q.view.since = (server ? static_cast<int64_t>(server) : static_cast<int64_t>(time(nullptr))) * 1000;
		q.view.clockBase = q.view.since - SteamTickMs();
		q.view.searching = 1;
		Publish();
	});
}

void SteamQueueLeave(bool started)
{
	{
		std::lock_guard<std::mutex> lock(viewLock);
		if (shown.phase == Phase::Idle) return;
		++generation;
		shown = {};
	}
	Post([started] { Reset(started); });
}

void SteamQueueAnswer(bool accept)
{
	if (!accept) {
		SteamQueueLeave();
		return;
	}
	Post([] {
		if (q.view.phase != Phase::Found || Now() >= q.view.acceptBy) return;
		Say("accept", q.offer);
		q.view.phase = Phase::Accepted;
		Publish();
	});
}

void SteamQueueRoom(uint64_t lobby)
{
	Post([lobby] {
		if (!lobby || lobby != g_lobby || !OwnLobby() || q.view.phase != Phase::Ready || q.view.room ||
			q.owner != g_steam.me || Data(lobby, "irm") != LeagueRankedRoomTag(q.view.matchId)) return;
		const auto now = Now();
		if (now >= q.view.readyAt + kSteamRoomMs) return Fail(kCancelled);
		if (!Set("roomAt", std::to_string(now)) || !Set("room", std::to_string(lobby))) {
			Fail(kCancelled);
			return;
		}
		q.view.roomAt = now;
		q.view.room = lobby;
		Publish();
	});
}

void SteamQueueReady(bool ready)
{
	Post([ready] {
		if (q.view.phase != Phase::Ready || !q.view.roomAt) return;
		if (Now() < q.view.roomAt + kSteamReadyMs) q.ready = ready;
	});
}

bool SteamQueueRoomMatches(uint64_t lobby)
{
	if (!Data(lobby, "irq").empty() || !Data(lobby, kHubKey).empty()) return false;
	if (q.view.phase != Phase::Ready) return true;
	return q.view.room == lobby && Data(lobby, "irm") == LeagueRankedRoomTag(q.view.matchId) &&
		S.SteamAPI_ISteamMatchmaking_GetLobbyOwner(g_steam.mm, lobby) == q.owner;
}

bool steamnet_impl::SteamQueueListing()
{
	return listCall != 0;
}

bool SteamQueueOwnsLobby(uint64_t lobby)
{
	if (!lobby) return false;
	if (lobby == q.lobby || lobby == retiring) return true;
	for (const auto &call : calls) {
		if (call.second.target == lobby) return true;
	}
	return false;
}

void SteamQueueDisconnected()
{
	if (q.view.phase == Phase::Idle || q.view.phase == Phase::Failed) return;
	if (!q.view.room) return Fail(kOffline);
	for (auto &card : q.view.players) card.ready = false;
	Publish();
}

bool SteamQueueDelayLobbySearch()
{
	if (!listCall && q.view.phase != Phase::Searching) return false;
	refreshBrowser = true;
	std::lock_guard<std::mutex> lock(g_lock);
	g_search.loading = false;
	return true;
}

bool SteamQueueCallback(uint64_t call, int callback, const void *data, unsigned bytes)
{
	const auto it = calls.find(call);
	if (it == calls.end()) return false;
	const auto pending = it->second;
	calls.erase(it);
	if (listCall == call) listCall = 0;
	const bool current = q.call == call;
	if (current) q.call = 0;
	if (pending.operation == Operation::List) {
		if (current && q.view.phase == Phase::Searching) {
			if (data && callback == LobbyMatchList_t::k_iCallback && bytes == sizeof(LobbyMatchList_t))
				Matches(static_cast<const LobbyMatchList_t *>(data)->m_nLobbiesMatching);
			else Fail(kStopped);
		}
		return true;
	}
	const bool created = pending.operation == Operation::Create;
	uint64_t id = 0;
	if (data && created && callback == LobbyCreated_t::k_iCallback && bytes == sizeof(LobbyCreated_t)) {
		const auto *r = static_cast<const LobbyCreated_t *>(data);
		if (r->m_eResult == k_EResultOK) id = r->m_ulSteamIDLobby;
	}
	if (data && !created && callback == LobbyEnter_t::k_iCallback && bytes == sizeof(LobbyEnter_t)) {
		const auto *r = static_cast<const LobbyEnter_t *>(data);
		if (r->m_EChatRoomEnterResponse == k_EChatRoomEnterResponseSuccess) id = r->m_ulSteamIDLobby;
		else if (current) LogW("league", "Steam queue join rejected (%u), skipping lobby for 15 seconds", r->m_EChatRoomEnterResponse);
	}
	if (!current || (pending.target && pending.target != id)) {
		if (id && !SteamQueueOwnsLobby(id) && id != g_lobby && id != g_spectate.lobby)
			S.SteamAPI_ISteamMatchmaking_LeaveLobby(g_steam.mm, id);
		if (current) Retry(pending.target);
	} else if (id) Enter(id, created);
	else Fail(kStopped);
	return true;
}

void SteamQueueTick()
{
	const uint64_t tick = GetTickCount64();
	if (retiring && tick >= retireAt) {
		S.SteamAPI_ISteamMatchmaking_LeaveLobby(g_steam.mm, retiring);
		retiring = 0;
	}
	for (auto it = calls.begin(); it != calls.end();) {
		if (tick >= it->second.until) {
			if (it->first == listCall) listCall = 0;
			if (it->first == q.call) Fail(kStopped);
			if (tick > it->second.until + 180000) {
				it = calls.erase(it);
				continue;
			}
		}
		++it;
	}
	if (refreshBrowser && !listCall && (q.view.phase == Phase::Idle || q.view.phase == Phase::Failed) && !g_lobby) {
		refreshBrowser = false;
		bool request = false;
		{
			std::lock_guard<std::mutex> lock(g_lock);
			request = !g_search.loading || GetTickCount() - g_search.loadingSince >= kSearchPatienceMs;
			g_search.loading = true;
			if (request) g_search.loadingSince = GetTickCount();
		}
		if (request) RequestLobbySearch();
	}
	if (q.view.phase == Phase::Idle || q.view.phase == Phase::Failed || tick < q.nextStep) return;
	q.nextStep = tick + 200;
	Step(tick);
	Publish();
}
