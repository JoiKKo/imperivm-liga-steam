// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 JoiKKo
// Part of Imperivm Liga Steam. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#include "net/steamnet_internal.h"
#include <algorithm>
#include <cstdint>
#include <cstring>
#include <deque>
#include <map>
#include <mutex>
#include <string>
#include <utility>
#include "net/steamleague_hub.h"
#include "net/steamleague_queue.h"

namespace steamhub_impl {
using namespace steamnet_impl;
using Status = SteamHubStatus;
using Channel = SteamHubChannel;
constexpr int kLimit = 250;
constexpr char kProtocolId[] = "v2";
enum class Op { List, Join, Create };
struct Pending {
	Op op;
	uint64_t until, target;
};

struct Audience {
	bool league = false, rooms = false, browsing = false;
	bool Any() const { return league || rooms || browsing; }
	bool Has(Channel channel) const { return channel == Channel::League ? league : channel == Channel::Rooms && rooms; }
	bool Receives(Channel channel) const { return Has(channel) || (browsing && (channel == Channel::League || channel == Channel::Rooms)); }
};

struct Feed {
	uint64_t serial = 0, lastQueued = 0, epoch = 0, session = 1;
	std::map<uint64_t, uint64_t> lastReceived;
	SteamHubView view;

	void Close()
	{
		++epoch;
		++session;
		lastReceived.clear();
		lastQueued = 0;
		view = {};
	}
};

// Only the Steam thread touches lobby IDs and callbacks. The UI shares a snapshot and an expiring interest in the hub.
struct Hub {
	uint64_t lobby = 0, call = 0, nextSearch = 0, nextCount = 0;
	std::map<uint64_t, Pending> calls;
	std::map<uint64_t, uint64_t> skipUntil;
	bool disconnected = false;
	uint64_t listEpoch = 0, nextPoll = 0;
	std::string queue;
	std::deque<uint32_t> seen;
	uint64_t publishedLobby = 0, ownId = 0, watchUntil = 0;
	bool sendAllowed = false;
	Audience watching, active;
	Status status = Status::Offline;
	Feed league, rooms;

	Feed &For(Channel channel) { return channel == Channel::League ? league : rooms; }
	bool CanSend(Channel channel, uint64_t now) const { return sendAllowed && active.Receives(channel) && watching.Has(channel) && now < watchUntil; }
};
Hub h;
std::mutex viewLock;

Audience Wanted(const SteamQueueView &q)
{
	if (h.disconnected || g_startedAt || !g_steam.me || !g_steam.mm) return {};
	const bool searching = q.phase == SteamQueuePhase::Searching;
	if (!searching && q.phase != SteamQueuePhase::Idle && q.phase != SteamQueuePhase::Failed) return {};
	Audience result;
	{
		std::lock_guard<std::mutex> lock(viewLock);
		if (GetTickCount64() < h.watchUntil) result = h.watching;
	}
	result.league |= searching;
	// A paused trip back to the menu keeps the room open. Only the host sets g_startedAt.
	if (result.Any() && g_lobby && Data(g_lobby, "playing") == "1") return {};
	return result;
}

void WatchChannels(Audience next)
{
	if (h.active.league == next.league && h.active.rooms == next.rooms && h.active.browsing == next.browsing) return;
	std::lock_guard<std::mutex> lock(viewLock);
	if (!next.Receives(Channel::League) && h.active.Receives(Channel::League)) h.league.Close();
	if (!next.Receives(Channel::Rooms) && h.active.Receives(Channel::Rooms)) h.rooms.Close();
	if (h.status == Status::Offline) h.status = Status::Connecting;
	h.active = next;
	h.nextCount = 0;
}

void Drop(Status status)
{
	if (h.lobby) S.SteamAPI_ISteamMatchmaking_LeaveLobby(g_steam.mm, h.lobby);
	h.lobby = h.call = h.nextCount = 0;
	h.queue.clear();
	h.seen.clear();
	std::lock_guard<std::mutex> lock(viewLock);
	h.publishedLobby = 0;
	h.status = status;
	h.league.view.online = h.league.view.duels = h.league.view.teams = h.rooms.view.online = 0;
	if (status == Status::Offline) {
		h.ownId = 0;
		h.active = {};
		h.league.Close();
		h.rooms.Close();
		h.skipUntil.clear();
		h.nextSearch = 0;
	}
}

void Retry(Status status = Status::Retry, bool leave = false)
{
	h.call = 0;
	h.nextSearch = GetTickCount64() + 3000 + g_steam.me % 1000;
	if (leave || !h.lobby) Drop(status);
}

void Track(Op op, uint64_t call, uint64_t target = 0)
{
	if (!call) return Retry();
	h.call = call;
	h.calls[call] = {op, GetTickCount64() + 22000, target};
}

bool OtherList()
{
	return SteamQueueListing() || SteamLobbiesLoading();
}

bool IsHub(uint64_t id)
{
	return id && id != g_lobby && id != g_spectate.lobby && !SteamQueueOwnsLobby(id) &&
		Data(id, kHubKey) == kProtocolId && Data(id, "irq").empty() && Data(id, "imperivm").empty() && Data(id, "irm").empty();
}

void Discover()
{
	if (OtherList()) return;
	h.listEpoch = g_lobbySearchEpoch;
	S.SteamAPI_ISteamMatchmaking_AddRequestLobbyListStringFilter(g_steam.mm, kHubKey, kProtocolId, k_ELobbyComparisonEqual);
	S.SteamAPI_ISteamMatchmaking_AddRequestLobbyListDistanceFilter(g_steam.mm, k_ELobbyDistanceFilterWorldwide);
	S.SteamAPI_ISteamMatchmaking_AddRequestLobbyListResultCountFilter(g_steam.mm, 100);
	Track(Op::List, S.SteamAPI_ISteamMatchmaking_RequestLobbyList(g_steam.mm));
}

void Listed(unsigned count)
{
	const uint64_t now = GetTickCount64();
	for (auto it = h.skipUntil.begin(); it != h.skipUntil.end();) {
		if (it->second <= now) it = h.skipUntil.erase(it);
		else ++it;
	}
	// Concurrent creators converge on the lowest ID. Leave first: the second invisible lobby belongs to matchmaking.
	uint64_t best = h.lobby;
	for (unsigned i = 0; i < count && i < 100; ++i) {
		const uint64_t id = S.SteamAPI_ISteamMatchmaking_GetLobbyByIndex(g_steam.mm, static_cast<int>(i));
		if ((best && id >= best) || h.skipUntil.count(id) || !IsHub(id)) continue;
		// Steam may not have cached the limit before joining. Never leave a working chat for a known mismatch.
		const int limit = S.SteamAPI_ISteamMatchmaking_GetLobbyMemberLimit(g_steam.mm, id);
		if (!limit || limit == kLimit) best = id;
	}
	if (!best) Track(Op::Create, S.SteamAPI_ISteamMatchmaking_CreateLobby(g_steam.mm, k_ELobbyTypeInvisible, kLimit));
	else if (best != h.lobby) {
		if (h.lobby) Drop(Status::Connecting);
		Track(Op::Join, S.SteamAPI_ISteamMatchmaking_JoinLobby(g_steam.mm, best), best);
	} else h.nextSearch = GetTickCount64() + 20000 + g_steam.me % 5000;
}

void Count(const SteamQueueView &q)
{
	const uint64_t now = GetTickCount64();
	// Share one invisible lobby so a player can browse rooms while the second slot is used by matchmaking.
	// Browsing a different page is a listener only. Older clients also ignore unrecognised presence values.
	const bool searching = q.phase == SteamQueuePhase::Searching && (q.queue == "1v1" || q.queue == "2v2");
	std::string mode = searching ? q.queue : h.active.league ? "idle" : "browse";
	if (h.active.rooms) mode = h.active.league ? "rooms+" + mode : "rooms";
	if (mode != h.queue) {
		h.queue = mode;
		S.SteamAPI_ISteamMatchmaking_SetLobbyMemberData(g_steam.mm, h.lobby, "ls_queue", mode.c_str());
	} else if (now < h.nextCount) return;
	h.nextCount = now + 1000;
	const int count = S.SteamAPI_ISteamMatchmaking_GetNumLobbyMembers(g_steam.mm, h.lobby);
	bool own = false;
	int online = 0, rooms = 0, duels = 0, teams = 0;
	for (int i = 0; i < count && i < kLimit; ++i) {
		const uint64_t id = S.SteamAPI_ISteamMatchmaking_GetLobbyMemberByIndex(g_steam.mm, h.lobby, i);
		if (!id) continue;
		own |= id == g_steam.me;
		const char *value = id == g_steam.me ? mode.c_str() :
			S.SteamAPI_ISteamMatchmaking_GetLobbyMemberData(g_steam.mm, h.lobby, id, "ls_queue");
		if (!value) continue;
		if (!std::strcmp(value, "rooms")) {
			++rooms;
			continue;
		}
		const bool both = !std::strncmp(value, "rooms+", 6);
		if (both) value += 6;
		if (!std::strcmp(value, "1v1")) ++duels;
		else if (!std::strcmp(value, "2v2")) ++teams;
		else if (std::strcmp(value, "idle")) continue;
		if (both) ++rooms;
		++online;
	}
	if (!own || !IsHub(h.lobby)) return Retry(Status::Retry, true);
	std::lock_guard<std::mutex> lock(viewLock);
	h.publishedLobby = h.lobby;
	h.ownId = g_steam.me;
	h.status = Status::Ready;
	h.league.view.online = online;
	h.league.view.duels = duels;
	h.league.view.teams = teams;
	h.rooms.view.online = rooms;
}

void Enter(uint64_t id, bool created)
{
	h.lobby = id;
	if (created && !S.SteamAPI_ISteamMatchmaking_SetLobbyData(g_steam.mm, id, kHubKey, kProtocolId)) return Retry(Status::Retry, true);
	if (!IsHub(id) || S.SteamAPI_ISteamMatchmaking_GetLobbyMemberLimit(g_steam.mm, id) != kLimit) {
		h.skipUntil[id] = GetTickCount64() + 60000;
		return Retry(Status::Retry, true);
	}
	// A full lobby vanishes from Steam's search. Leave its last seat free so newcomers can find it and retry.
	if (S.SteamAPI_ISteamMatchmaking_GetNumLobbyMembers(g_steam.mm, id) >= kLimit) return Retry(Status::Full, true);
	h.nextSearch = GetTickCount64() + 5000 + g_steam.me % 2000;
	const auto q = SteamQueueState();
	const auto audience = Wanted(q);
	if (!audience.Any()) return Drop(Status::Offline);
	WatchChannels(audience);
	Count(q);
}

}

void SteamHubWatch(bool league, bool rooms, bool browsing, bool sendAllowed)
{
	using namespace steamhub_impl;
	std::lock_guard<std::mutex> lock(viewLock);
	const auto now = GetTickCount64();
	const bool fieldChanged = sendAllowed != h.sendAllowed || now >= h.watchUntil;
	if (league != h.watching.league || fieldChanged) ++h.league.epoch;
	if (rooms != h.watching.rooms || fieldChanged) ++h.rooms.epoch;
	h.sendAllowed = sendAllowed;
	h.watching = {league, rooms, browsing || league || rooms};
	h.watchUntil = now + 12000;
}

SteamHubView SteamHubState(SteamHubChannel channel)
{
	using namespace steamhub_impl;
	std::lock_guard<std::mutex> lock(viewLock);
	if (!h.active.Receives(channel)) return {};
	const auto &feed = h.For(channel);
	auto snapshot = feed.view;
	snapshot.status = h.status;
	snapshot.session = feed.session;
	return snapshot;
}

int SteamHubUnreadAfter(SteamHubChannel channel, uint64_t readThrough)
{
	using namespace steamhub_impl;
	std::lock_guard<std::mutex> lock(viewLock);
	if (!h.active.Receives(channel)) return 0;
	const auto &lines = h.For(channel).view.lines;
	int unread = 0;
	for (auto it = lines.rbegin(); it != lines.rend() && it->id > readThrough; ++it) {
		if (it->sender != h.ownId) ++unread;
	}
	return unread;
}

bool SteamHubSend(const std::string &text, SteamHubChannel channel)
{
	using namespace steamhub_impl;
	const std::string clean = steamhub::Clean(text);
	if (clean.empty()) return false;
	uint64_t target, epoch;
	{
		std::lock_guard<std::mutex> lock(viewLock);
		const auto now = GetTickCount64();
		if (!h.CanSend(channel, now)) return false;
		target = h.publishedLobby;
		auto &feed = h.For(channel);
		if (!target || (feed.lastQueued && now - feed.lastQueued < steamhub::kSendIntervalMs)) return false;
		feed.lastQueued = now;
		epoch = feed.epoch;
	}
	Post([target, channel, epoch, clean] {
		if (!Wanted(SteamQueueState()).Has(channel)) return;
		{
			std::lock_guard<std::mutex> lock(viewLock);
			// Presence can stay active on a ranking page without the chat field.
			if (!h.CanSend(channel, GetTickCount64()) || h.For(channel).epoch != epoch) return;
		}
		const std::string wire = (channel == Channel::League ? 'L' : 'R') + clean;
		// Steam echoes successful sends through the same callback as every other member.
		const bool ok = h.lobby == target &&
			S.SteamAPI_ISteamMatchmaking_SendLobbyChatMsg(g_steam.mm, target, wire.data(), static_cast<int>(wire.size()));
		std::lock_guard<std::mutex> lock(viewLock);
		if (h.For(channel).epoch == epoch) h.For(channel).view.sendFailed = !ok;
	});
	return true;
}

namespace steamnet_impl {
using namespace steamhub_impl;

bool SteamHubOwnsLobby(uint64_t id)
{
	if (!id) return false;
	if (id == h.lobby) return true;
	for (const auto &call : h.calls) {
		if (call.second.target == id) return true;
	}
	return false;
}

void SteamHubMessage(const LobbyChatMsg_t &msg)
{
	if (!h.lobby || msg.m_ulSteamIDLobby != h.lobby) return;
	if (std::find(h.seen.begin(), h.seen.end(), msg.m_iChatID) != h.seen.end()) return;
	CSteamID user;
	EChatEntryType type = k_EChatEntryTypeInvalid;
	char body[steamhub::kMessageBytes + 2] = {};
	int n = S.SteamAPI_ISteamMatchmaking_GetLobbyChatEntry(g_steam.mm, h.lobby, static_cast<int>(msg.m_iChatID), &user, body, sizeof(body), &type);
	const uint64_t id = user.ConvertToUint64();
	if (n <= 0 || n > static_cast<int>(sizeof(body)) || type != k_EChatEntryTypeChatMsg || !id ||
		msg.m_ulSteamIDUser != id || !InLobby(h.lobby, id)) return;
	if (!body[n - 1]) --n;
	if (n < 2 || n > steamhub::kMessageBytes + 1 || (body[0] != 'L' && body[0] != 'R')) return;
	if (h.seen.size() >= 60) h.seen.pop_front();
	h.seen.push_back(msg.m_iChatID);
	const Channel channel = body[0] == 'L' ? Channel::League : Channel::Rooms;
	if (!h.active.Receives(channel) || !Wanted(SteamQueueState()).Receives(channel)) return;
	if (g_steam.friends && S.SteamAPI_ISteamFriends_HasFriend &&
		S.SteamAPI_ISteamFriends_HasFriend(g_steam.friends, id, k_EFriendFlagBlocked | k_EFriendFlagIgnored | k_EFriendFlagIgnoredFriend)) return;
	SYSTEMTIME now;
	GetLocalTime(&now);
	auto &feed = h.For(channel);
	SteamHubLine line{feed.serial + 1, id, Name(id), std::string(body + 1, n - 1), now.wHour * 60 + now.wMinute};
	std::lock_guard<std::mutex> lock(viewLock);
	if (steamhub::Append(feed.view, std::move(line), GetTickCount64(), feed.lastReceived)) ++feed.serial;
}

void SteamHubDisconnected()
{
	h.disconnected = true;
	Drop(Status::Offline);
}

void SteamHubConnected()
{
	h.disconnected = false;
}

bool SteamHubCallback(uint64_t call, int callback, const void *data, unsigned bytes)
{
	const auto found = h.calls.find(call);
	if (found == h.calls.end()) return false;
	const auto pending = found->second;
	h.calls.erase(found);
	const bool current = h.call == call && Wanted(SteamQueueState()).Any();
	if (h.call == call) h.call = 0;
	if (pending.op == Op::List) {
		if (!current) return true;
		if (h.listEpoch != g_lobbySearchEpoch || OtherList() || !data || callback != LobbyMatchList_t::k_iCallback || bytes != sizeof(LobbyMatchList_t))
			Retry();
		else Listed(static_cast<const LobbyMatchList_t *>(data)->m_nLobbiesMatching);
		return true;
	}
	uint64_t id = 0;
	bool full = false;
	if (pending.op == Op::Create && data && callback == LobbyCreated_t::k_iCallback && bytes == sizeof(LobbyCreated_t)) {
		const auto *r = static_cast<const LobbyCreated_t *>(data);
		if (r->m_eResult == k_EResultOK) id = r->m_ulSteamIDLobby;
	}
	if (pending.op == Op::Join && data && callback == LobbyEnter_t::k_iCallback && bytes == sizeof(LobbyEnter_t)) {
		const auto *r = static_cast<const LobbyEnter_t *>(data);
		if (r->m_EChatRoomEnterResponse == k_EChatRoomEnterResponseSuccess) id = r->m_ulSteamIDLobby;
		full = r->m_EChatRoomEnterResponse == k_EChatRoomEnterResponseFull;
	}
	const bool separate = id && id != g_lobby && id != g_spectate.lobby && !SteamQueueOwnsLobby(id) && (current || !SteamHubOwnsLobby(id));
	if (!current || !separate || (pending.target && pending.target != id)) {
		if (separate) S.SteamAPI_ISteamMatchmaking_LeaveLobby(g_steam.mm, id);
		if (current && pending.target && !full) h.skipUntil[pending.target] = GetTickCount64() + 30000;
		if (current) Retry(full ? Status::Full : Status::Retry);
	} else Enter(id, pending.op == Op::Create);
	return true;
}

void SteamHubTick()
{
	const auto now = GetTickCount64();
	if (now < h.nextPoll) return;
	h.nextPoll = now + 100;
	for (auto it = h.calls.begin(); it != h.calls.end();) {
		// The browser and queue may supersede hub discovery, never the reverse. Consume its late result by handle.
		const bool list = it->second.op == Op::List;
		if (it->first == h.call && (now >= it->second.until || (list && (h.listEpoch != g_lobbySearchEpoch || OtherList())))) Retry();
		if (now >= it->second.until + 180000) it = h.calls.erase(it);
		else ++it;
	}
	const auto q = SteamQueueState();
	const auto audience = Wanted(q);
	bool wanted = audience.Any();
	if (wanted) {
		auto *utils = S.SteamAPI_SteamUtils_v011();
		wanted = utils && S.SteamAPI_ISteamUtils_GetAppID(utils) == 752580;
		if (wanted && S.SteamAPI_ISteamUser_BLoggedOn) {
			auto *user = S.SteamAPI_SteamUser_v023();
			wanted = user && S.SteamAPI_ISteamUser_BLoggedOn(user);
		}
	}
	if (!wanted) {
		if (h.active.Any()) Drop(Status::Offline);
		return;
	}
	WatchChannels(audience);
	if (h.lobby) Count(q);
	if (!h.call && now >= h.nextSearch) Discover();
}

}
