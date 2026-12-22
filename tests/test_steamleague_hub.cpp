// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 JoiKKo
// Part of Imperivm Liga Steam. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#ifdef IMPERIVM_TEST_STEAM_HUB
#include "net/steamnet_internal.h"
#include "net/steamleague_queue.h"
#else
#define NOMINMAX
#endif
#include "check.h"
#include "net/steamleague_hub.h"

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstring>
#include <functional>
#include <map>
#include <string>
#include <vector>

namespace {
void MessageText()
{
	using steamhub::Clean;
	CHECK_EQ(Clean("\t ¡Hola!\n\r  ¿2v2? "), std::string("¡Hola! ¿2v2?"));
	CHECK(Clean(" \t\r\n").empty());
	CHECK(Clean(std::string("a\0b", 3)).empty());
	CHECK(Clean("a\x80").empty());
	CHECK(Clean("\xc0\xaf").empty());
	CHECK(Clean("\xed\xa0\x80").empty());
	CHECK(Clean("\xf4\x90\x80\x80").empty());
	CHECK(Clean("\xe2\x82").empty());
	CHECK_EQ(Clean("x\xe2\x80\xaey"), std::string("x y"));
	const std::string exact = std::string(238, 'a') + "ñ";
	CHECK_EQ(Clean(exact), exact);
	const std::string limited = Clean(std::string(239, 'a') + "ñ");
	CHECK_EQ(limited, std::string(239, 'a'));
}

void History()
{
	using steamhub::Append;
	std::map<uint64_t, uint64_t> last;
	SteamHubView view;
	CHECK(Append(view, {1, 101, "Ana", "  hola  "}, 10000, last));
	CHECK(!Append(view, {2, 101, "Ana", "too soon"}, 10999, last));
	CHECK(Append(view, {3, 102, "Luis", "¡Hola!"}, 10999, last));
	CHECK(Append(view, {4, 101, "Ana", "¿Jugamos?"}, 11000, last));
	CHECK(!Append(view, {4, 102, "Luis", "duplicate"}, 12000, last));
	CHECK(!Append(view, {5, 0, "Luis", "no sender"}, 12000, last));
	CHECK(!Append(view, {5, 101, "Ana", " \t "}, 12000, last));
	CHECK_EQ(int(view.lines.size()), 3);
	if (!view.lines.empty()) CHECK_EQ(view.lines.front().text, std::string("hola"));
	for (uint64_t id = 6; id <= 68; ++id) {
		CHECK(Append(view, {id, 101, "Ana", "mensaje " + std::to_string(id)}, 10000 + id * 1000, last));
	}
	CHECK_EQ(int(view.lines.size()), 60);
	if (!view.lines.empty()) {
		CHECK_EQ(view.lines.front().id, 9ull);
		CHECK_EQ(view.lines.back().id, 68ull);
	}
}
}

#ifdef IMPERIVM_TEST_STEAM_HUB
// The lobby is shared, but each simulated client runs its own hub against the same Steam API.
namespace hubtest {
using MM = ISteamMatchmaking;
constexpr uint64 lobby = 109775241900000001ull;
constexpr uint64 alice = 76561198000000001ull, bob = alice + 1;
uint64 clockMs = 100000;
uint64 Ticks() { return clockMs; }
bool browser = false, matchmaking = false;
std::function<void()> delayed;
bool delayNext = false;
SteamQueueView queue;
uint64 nextCall = 1, listCall = 0, createCall = 0, joinCall = 0;
std::map<std::string, std::string> meta;
std::vector<uint64> members;
std::map<uint64, std::map<std::string, std::string>> cards;
std::string wire;
uint64 author = 0;
}

#define GetTickCount64 hubtest::Ticks
#include "net/steamnet_league_hub.cpp"
#undef GetTickCount64

namespace steamnet_impl {
SteamFns S;
SteamHandles g_steam;
uint64 g_lobby = 0;
std::atomic<long long> g_startedAt{0};
SpectatorLobbyState g_spectate;
bool SteamQueueListing() { return hubtest::matchmaking; }
void Post(std::function<void()> fn)
{
	if (hubtest::delayNext) {
		hubtest::delayNext = false;
		hubtest::delayed = std::move(fn);
	} else fn();
}
std::string Name(uint64 id) { return id == hubtest::alice ? "Ana" : "Luis"; }
std::string Data(uint64 id, const char *key)
{
	const auto it = hubtest::meta.find(key);
	return id == hubtest::lobby && it != hubtest::meta.end() ? it->second : "";
}
bool InLobby(uint64 id, uint64 who)
{
	const auto &people = hubtest::members;
	return id == hubtest::lobby && std::find(people.begin(), people.end(), who) != people.end();
}
}

bool SteamLobbiesLoading() { return hubtest::browser; }
SteamQueueView SteamQueueState() { return hubtest::queue; }
bool SteamQueueOwnsLobby(uint64_t id) { return id == hubtest::lobby + 1; }

namespace hubtest {
using namespace steamnet_impl;

void Bind()
{
	g_steam.mm = reinterpret_cast<MM *>(&g_steam);
	S.SteamAPI_SteamUtils_v011 = []() { return reinterpret_cast<ISteamUtils *>(&g_steam); };
	S.SteamAPI_ISteamUtils_GetAppID = [](ISteamUtils *) -> uint32 { return 752580; };
	S.SteamAPI_ISteamMatchmaking_AddRequestLobbyListStringFilter = [](MM *, const char *key, const char *value, ELobbyComparison comparison) {
		CHECK(std::string(key) == "ls_hub" && std::string(value) == "v2" && comparison == k_ELobbyComparisonEqual);
	};
	S.SteamAPI_ISteamMatchmaking_AddRequestLobbyListDistanceFilter = [](MM *, ELobbyDistanceFilter filter) {
		CHECK(filter == k_ELobbyDistanceFilterWorldwide);
	};
	S.SteamAPI_ISteamMatchmaking_AddRequestLobbyListResultCountFilter = [](MM *, int) {};
	S.SteamAPI_ISteamMatchmaking_RequestLobbyList = [](MM *) {
		CHECK(!browser && !matchmaking && !listCall);
		return listCall = nextCall++;
	};
	S.SteamAPI_ISteamMatchmaking_GetLobbyByIndex = [](MM *, int index) -> uint64 { return index == 0 ? lobby : 0; };
	S.SteamAPI_ISteamMatchmaking_CreateLobby = [](MM *, ELobbyType type, int size) {
		CHECK(type == k_ELobbyTypeInvisible && size == 250);
		return createCall = nextCall++;
	};
	S.SteamAPI_ISteamMatchmaking_JoinLobby = [](MM *, uint64 id) {
		CHECK_EQ(id, lobby);
		return joinCall = nextCall++;
	};
	S.SteamAPI_ISteamMatchmaking_LeaveLobby = [](MM *, uint64 id) {
		CHECK_EQ(id, lobby);
		members.erase(std::remove(members.begin(), members.end(), g_steam.me), members.end());
		cards.erase(g_steam.me);
	};
	S.SteamAPI_ISteamMatchmaking_SetLobbyData = [](MM *, uint64 id, const char *key, const char *value) {
		CHECK(id == lobby && g_steam.me == alice);
		meta[key] = value;
		return true;
	};
	S.SteamAPI_ISteamMatchmaking_SetLobbyMemberData = [](MM *, uint64 id, const char *key, const char *value) {
		CHECK(InLobby(id, g_steam.me));
		cards[g_steam.me][key] = value;
	};
	S.SteamAPI_ISteamMatchmaking_GetLobbyMemberData = [](MM *, uint64, uint64 who, const char *key) { return cards[who][key].c_str(); };
	S.SteamAPI_ISteamMatchmaking_GetLobbyMemberLimit = [](MM *, uint64) { return 250; };
	S.SteamAPI_ISteamMatchmaking_GetLobbyOwner = [](MM *, uint64) -> uint64 { return members.empty() ? 0 : members.front(); };
	S.SteamAPI_ISteamMatchmaking_GetNumLobbyMembers = [](MM *, uint64 id) { return id == lobby ? int(members.size()) : 0; };
	S.SteamAPI_ISteamMatchmaking_GetLobbyMemberByIndex = [](MM *, uint64, int index) { return members.at(index); };
	S.SteamAPI_ISteamMatchmaking_SendLobbyChatMsg = [](MM *, uint64 id, const void *data, int count) {
		CHECK(InLobby(id, g_steam.me));
		author = g_steam.me;
		wire.assign(static_cast<const char *>(data), count);
		return true;
	};
	S.SteamAPI_ISteamMatchmaking_GetLobbyChatEntry = [](MM *, uint64 id, int, CSteamID *user, void *data, int bytes, EChatEntryType *type) {
		if (!InLobby(id, g_steam.me) || int(wire.size()) > bytes) return 0;
		*user = CSteamID(author);
		*type = k_EChatEntryTypeChatMsg;
		std::memcpy(data, wire.data(), wire.size());
		return int(wire.size());
	};
}

template <typename T>
void Return(uint64 &call, const T &payload)
{
	const uint64 handle = call;
	call = 0;
	CHECK(handle != 0 && SteamHubCallback(handle, T::k_iCallback, &payload, sizeof(payload)));
}

void Tick(bool league = true, bool rooms = false, bool browsing = false, bool sendAllowed = true)
{
	clockMs += 1100;
	SteamHubWatch(league, rooms, browsing, sendAllowed);
	SteamHubTick();
	if (listCall && InLobby(lobby, g_steam.me)) {
		LobbyMatchList_t refresh = {};
		refresh.m_nLobbiesMatching = 1;
		Return(listCall, refresh);
	}
}

void ExpectCounts(int online, int duels, int teams)
{
	const auto view = SteamHubState();
	CHECK(view.status == SteamHubStatus::Ready);
	CHECK_EQ(view.online, online);
	CHECK_EQ(view.duels, duels);
	CHECK_EQ(view.teams, teams);
}

void Search(const char *mode)
{
	queue.phase = SteamQueuePhase::Searching;
	queue.queue = mode;
	Tick();
}

void CreateHub()
{
	Return(listCall, LobbyMatchList_t{});
	LobbyCreated_t created = {};
	created.m_eResult = k_EResultOK;
	created.m_ulSteamIDLobby = lobby;
	members.push_back(g_steam.me);
	Return(createCall, created);
	CHECK(meta["ls_hub"] == "v2" && !meta.count("imperivm") && !meta.count("irq"));
	CHECK(SteamHubOwnsLobby(lobby) && !SteamHubOwnsLobby(lobby + 1));
}

void JoinHub()
{
	LobbyMatchList_t found = {};
	found.m_nLobbiesMatching = 1;
	Return(listCall, found);
	LobbyEnter_t joined = {};
	joined.m_EChatRoomEnterResponse = k_EChatRoomEnterResponseSuccess;
	joined.m_ulSteamIDLobby = lobby;
	members.push_back(g_steam.me);
	Return(joinCall, joined);
}

void Simulation()
{
	Bind();
	g_steam.me = alice;
	SteamHubConnected();
	CHECK(!SteamHubSend("sin conexión"));
	CHECK(!SteamHubCallback(9000000, 0, nullptr, 0));
	browser = true;
	Tick();
	CHECK(!listCall);
	browser = false;
	matchmaking = true;
	Tick();
	CHECK(!listCall);
	matchmaking = false;
	Tick();
	CreateHub();
	Tick();
	ExpectCounts(1, 0, 0);
	Search("1v1");
	ExpectCounts(1, 1, 0);
	const auto first = steamhub_impl::h;

	steamhub_impl::h = {};
	queue = {};
	g_steam.me = bob;
	Tick();
	JoinHub();
	Tick();
	ExpectCounts(2, 1, 0);
	Search("2v2");
	ExpectCounts(2, 1, 1);
	CHECK(!SteamHubSend(" \n "));
	CHECK(SteamHubSend("¿Quién juega?"));
	CHECK(!SteamHubSend("spam"));
	Tick();
	CHECK(wire == "L¿Quién juega?" && author == bob);
	CHECK(SteamHubState().lines.empty());
	LobbyChatMsg_t event = {};
	event.m_ulSteamIDLobby = lobby;
	event.m_ulSteamIDUser = bob;
	event.m_eChatEntryType = k_EChatEntryTypeChatMsg;
	event.m_iChatID = 1;
	SteamHubMessage(event);
	CHECK_EQ(int(SteamHubState().lines.size()), 1);
	const auto second = steamhub_impl::h;

	steamhub_impl::h = first;
	g_steam.me = alice;
	Search("1v1");
	ExpectCounts(2, 1, 1);
	event.m_ulSteamIDUser = alice;
	SteamHubMessage(event);
	CHECK(SteamHubState().lines.empty());
	event.m_ulSteamIDUser = bob;
	SteamHubMessage(event);
	clockMs += 2000; // Duplicate callbacks can arrive after the sender's rate limit has expired.
	SteamHubMessage(event);
	const auto view = SteamHubState();
	CHECK_EQ(int(view.lines.size()), 1);
	if (!view.lines.empty()) {
		CHECK_EQ(view.lines.front().sender, bob);
		CHECK_EQ(view.lines.front().name, std::string("Luis"));
		CHECK_EQ(view.lines.front().text, std::string("¿Quién juega?"));
	}
	event.m_iChatID = 2;
	SteamHubMessage(event);
	event.m_iChatID = 3;
	SteamHubMessage(event);
	clockMs += 1100;
	event.m_iChatID = 4;
	SteamHubMessage(event);
	const auto accepted = SteamHubState();
	CHECK_EQ(int(accepted.lines.size()), 3);
	if (accepted.lines.size() == 3) CHECK_EQ(accepted.lines.back().id, accepted.lines.front().id + 2);
	delayNext = true;
	CHECK(SteamHubSend("pendiente"));
	const auto before = wire;
	const auto savedHub = steamhub_impl::h;
	steamhub_impl::h.lobby = lobby + 10;
	if (delayed) delayed();
	CHECK(SteamHubState().sendFailed && before == wire);
	steamhub_impl::h = savedHub;
	// Closing the panel while searching still advertises this user. A match offer removes them from the hub.
	Tick(false);
	ExpectCounts(2, 1, 1);
	queue.phase = SteamQueuePhase::Found;
	Tick();
	CHECK(!InLobby(lobby, alice));
	CHECK(SteamHubState().status != SteamHubStatus::Ready);

	steamhub_impl::h = second;
	g_steam.me = bob;
	queue = {};
	g_lobby = lobby + 100; // Returning to the league panel from a room keeps that room intact.
	Tick();
	ExpectCounts(1, 0, 0);
	Tick(false);
	CHECK(members.empty() && g_lobby == lobby + 100);
	g_lobby = 0;
	CHECK(!SteamHubSend("fuera"));
	CHECK(SteamHubState().lines.empty());
}

void RoomBrowser()
{
	constexpr auto rooms = SteamHubChannel::Rooms;
	steamhub_impl::h = {};
	g_steam.me = alice;
	queue = {};
	browser = true;
	Tick(false, true);
	CHECK(!listCall);
	browser = false;
	Tick(false, true);
	CreateHub();
	Tick(false, true);
	CHECK(SteamHubState(rooms).status == SteamHubStatus::Ready);
	CHECK_EQ(SteamHubState(rooms).online, 1);
	ExpectCounts(0, 0, 0);
	CHECK(!SteamHubSend("fuera de la Liga"));
	CHECK_EQ(cards[alice]["ls_queue"], std::string("rooms"));
	const auto first = steamhub_impl::h;

	steamhub_impl::h = {};
	g_steam.me = bob;
	Tick(false, true);
	JoinHub();
	Tick(false, true);
	CHECK_EQ(SteamHubState(rooms).online, 2);
	CHECK(SteamHubSend("¿Quién crea sala?", rooms));
	CHECK(wire == "R¿Quién crea sala?" && author == bob);
	CHECK(!SteamHubSend("spam", rooms));
	auto deliver = [](uint32_t serial, uint64_t target = lobby) {
		LobbyChatMsg_t event = {};
		event.m_ulSteamIDLobby = target;
		event.m_ulSteamIDUser = author;
		event.m_eChatEntryType = k_EChatEntryTypeChatMsg;
		event.m_iChatID = serial;
		SteamHubMessage(event);
	};
	deliver(1);
	CHECK_EQ(int(SteamHubState(rooms).lines.size()), 1);
	CHECK_EQ(SteamHubUnreadAfter(rooms, 0), 0);
	CHECK(SteamHubState().lines.empty());
	const auto second = steamhub_impl::h;

	steamhub_impl::h = first;
	g_steam.me = alice;
	Tick(false, true);
	deliver(1, lobby + 100);
	CHECK(SteamHubState(rooms).lines.empty());
	deliver(1);
	const auto received = SteamHubState(rooms);
	CHECK_EQ(int(received.lines.size()), 1);
	CHECK_EQ(SteamHubUnreadAfter(rooms, 0), 1);
	if (!received.lines.empty()) {
		CHECK_EQ(received.lines.front().sender, bob);
		CHECK_EQ(received.lines.front().text, std::string("¿Quién crea sala?"));
	}
	clockMs += 1100;
	wire = "Lsolo Liga";
	deliver(2);
	CHECK_EQ(int(SteamHubState().lines.size()), 1);
	CHECK_EQ(SteamHubUnreadAfter(SteamHubChannel::League, 0), 1);
	CHECK_EQ(int(SteamHubState(rooms).lines.size()), 1);

	// Browsing while searching keeps League presence without enabling sends from the wrong field.
	queue.phase = SteamQueuePhase::Searching;
	queue.queue = "2v2";
	Tick();
	ExpectCounts(1, 0, 1);
	delayNext = true;
	const auto lastPacket = wire;
	CHECK(SteamHubSend("pendiente en Liga"));
	Tick(false, true);
	if (delayed) delayed();
	CHECK_EQ(wire, lastPacket);
	ExpectCounts(1, 0, 1);
	CHECK_EQ(SteamHubState(rooms).online, 2);
	CHECK_EQ(cards[alice]["ls_queue"], std::string("rooms+2v2"));
	CHECK(!SteamHubSend("canal oculto"));
	const std::string exact = std::string(238, 'a') + "ñ";
	CHECK(SteamHubSend(exact, rooms));
	CHECK_EQ(wire, "R" + exact);
	const auto waiting = steamhub_impl::h;

	steamhub_impl::h = second;
	g_steam.me = bob;
	queue = {};
	Tick(false, true);
	deliver(3);
	const auto reply = SteamHubState(rooms);
	CHECK_EQ(int(reply.lines.size()), 2);
	if (reply.lines.size() == 2) CHECK_EQ(reply.lines.back().text, exact);
	Tick();
	ExpectCounts(2, 0, 1);
	CHECK(SteamHubState(rooms).status == SteamHubStatus::Ready && SteamHubState(rooms).lines.size() == 2);
	CHECK_EQ(SteamHubUnreadAfter(rooms, 0), 1);
	CHECK(!SteamHubSend("sala oculta", rooms));
	CHECK(SteamHubSend("¡Ya estoy en Liga!"));

	steamhub_impl::h = waiting;
	g_steam.me = alice;
	queue.phase = SteamQueuePhase::Searching;
	queue.queue = "2v2";
	Tick(false, true);
	ExpectCounts(2, 0, 1);
	CHECK_EQ(SteamHubState(rooms).online, 1);
	deliver(4);
	const auto league = SteamHubState();
	CHECK_EQ(int(league.lines.size()), 2);
	if (league.lines.size() == 2) {
		CHECK_EQ(league.lines.front().text, std::string("solo Liga"));
		CHECK_EQ(league.lines.back().text, std::string("¡Ya estoy en Liga!"));
		CHECK_EQ(SteamHubUnreadAfter(SteamHubChannel::League, league.lines.front().id), 1);
	}
	CHECK_EQ(int(SteamHubState(rooms).lines.size()), 1);
	clockMs += 1100;
	const std::vector<std::string> invalid = {"", "R", "Xhola", "L\t", "R\xff", std::string("Ra\0b", 4), "L" + std::string(241, 'a')};
	uint32_t serial = 5;
	for (const auto &packet : invalid) {
		wire = packet;
		deliver(serial++);
	}
	CHECK_EQ(int(SteamHubState().lines.size()), 2);
	CHECK_EQ(int(SteamHubState(rooms).lines.size()), 1);
	cards[bob]["ls_queue"] = "rooms+1v1junk";
	Tick(false, true);
	ExpectCounts(1, 0, 1);
	CHECK_EQ(SteamHubState(rooms).online, 1);
	cards[bob]["ls_queue"] = "rooms";
	Tick(false, true);
	ExpectCounts(1, 0, 1);
	CHECK_EQ(SteamHubState(rooms).online, 2);

	// A send posted before switching tabs must not escape after the field has disappeared.
	delayNext = true;
	const auto before = wire;
	CHECK(SteamHubSend("sala anterior", rooms));
	queue = {};
	Tick();
	ExpectCounts(1, 0, 0);
	if (delayed) delayed();
	CHECK_EQ(wire, before);
	CHECK_EQ(int(SteamHubState(rooms).lines.size()), 1);
	Tick(false, true);
	CHECK(SteamHubState().status == SteamHubStatus::Ready && SteamHubState().lines.size() == 2);
	CHECK(SteamHubState(rooms).status == SteamHubStatus::Ready && SteamHubState(rooms).lines.size() == 1);
	CHECK_EQ(SteamHubState(rooms).session, received.session);
	CHECK_EQ(SteamHubState().session, league.session);
	Tick(false);
	CHECK(!InLobby(lobby, alice));
	CHECK(SteamHubState().lines.empty() && SteamHubState(rooms).lines.empty());
	CHECK_EQ(SteamHubUnreadAfter(rooms, 0), 0);
	steamhub_impl::h = second;
	g_steam.me = bob;
	Tick(false);
	CHECK(members.empty() && !SteamHubSend("fuera", rooms));
}

void BackgroundNavigation()
{
	constexpr auto rooms = SteamHubChannel::Rooms, league = SteamHubChannel::League;
	steamhub_impl::h = {};
	g_steam.me = alice;
	queue = {};
	Tick(false, false, true);
	CreateHub();
	ExpectCounts(0, 0, 0);
	CHECK_EQ(SteamHubState(rooms).online, 0);
	CHECK_EQ(cards[alice]["ls_queue"], std::string("browse"));
	CHECK(!SteamHubSend("sin pestaña", rooms) && !SteamHubSend("sin pestaña", league));
	const auto session = SteamHubState(rooms).session;
	CHECK(session != 0);
	members.push_back(bob);
	cards[bob]["ls_queue"] = "browse";
	author = bob;
	LobbyChatMsg_t event = {};
	event.m_ulSteamIDLobby = lobby;
	event.m_ulSteamIDUser = bob;
	event.m_eChatEntryType = k_EChatEntryTypeChatMsg;
	for (int i = 1; i <= 63; ++i) {
		Tick(false, false, true); // Other multiplayer pages, including multiple discovery refreshes.
		for (char prefix : {'L', 'R'}) {
			wire = prefix + std::to_string(i);
			++event.m_iChatID;
			SteamHubMessage(event);
		}
	}
	CHECK_EQ(int(members.size()), 2);
	ExpectCounts(0, 0, 0);
	for (const auto channel : {rooms, league}) {
		const auto view = SteamHubState(channel);
		CHECK_EQ(int(view.lines.size()), 60);
		CHECK_EQ(SteamHubUnreadAfter(channel, 0), 60);
		CHECK_EQ(SteamHubUnreadAfter(channel, 61), 2);
		CHECK_EQ(SteamHubUnreadAfter(channel, 63), 0);
		if (!view.lines.empty()) {
			CHECK_EQ(view.lines.front().text, std::string("4"));
			CHECK_EQ(view.lines.back().text, std::string("63"));
		}
	}
	Tick(false, true, true);
	CHECK_EQ(SteamHubState(rooms).online, 1);
	ExpectCounts(0, 0, 0);
	Tick(true, false, true);
	CHECK_EQ(SteamHubState(rooms).online, 0);
	ExpectCounts(1, 0, 0);
	CHECK_EQ(SteamHubState(rooms).session, session);
	delayNext = true;
	CHECK(SteamHubSend("no enviar"));
	const auto previous = wire;
	Tick(true, false, true, false);
	ExpectCounts(1, 0, 0);
	CHECK(!SteamHubSend("clasificación"));
	Tick(true, false, true);
	if (delayed) delayed();
	CHECK_EQ(wire, previous);
	delayNext = true;
	CHECK(SteamHubSend("tampoco"));
	queue.phase = SteamQueuePhase::Searching;
	queue.queue = "1v1";
	Tick(false, false, true);
	if (delayed) delayed();
	CHECK_EQ(wire, previous);
	ExpectCounts(1, 1, 0);
	CHECK(!SteamHubSend("oculto"));
	CHECK_EQ(SteamHubUnreadAfter(rooms, 0), 60);
	queue = {};
	steamhub_impl::Retry(SteamHubStatus::Retry, true);
	CHECK(SteamHubState(rooms).status == SteamHubStatus::Retry);
	CHECK_EQ(SteamHubUnreadAfter(rooms, 0), 60);
	clockMs += 5000;
	Tick(false, false, true);
	JoinHub();
	CHECK_EQ(SteamHubState(rooms).session, session);
	CHECK_EQ(SteamHubUnreadAfter(league, 0), 60);
	SteamHubDisconnected();
	CHECK(!InLobby(lobby, alice) && SteamHubState(rooms).lines.empty() && SteamHubState().lines.empty());
	SteamHubConnected();
	Tick(false, true, true);
	JoinHub();
	CHECK(SteamHubState(rooms).session != session);
	wire = "Rnuevo";
	++event.m_iChatID;
	SteamHubMessage(event);
	CHECK_EQ(SteamHubUnreadAfter(rooms, 63), 1);
	SteamHubWatch(true, false, true, true);
	CHECK(!SteamHubSend("oculto", rooms));
	CHECK(SteamHubSend("borrador", league));
	CHECK_EQ(wire, std::string("Lborrador"));
	Search("1v1");
	delayNext = true;
	CHECK(SteamHubSend("caducado"));
	clockMs += 13000;
	if (delayed) delayed();
	CHECK_EQ(wire, std::string("Lborrador"));
	SteamHubTick();
	ExpectCounts(1, 1, 0);
	CHECK(SteamHubState(rooms).status == SteamHubStatus::Offline);
	queue = {};
	g_startedAt = 1;
	Tick(false, false, true);
	CHECK(!InLobby(lobby, alice) && SteamHubState(rooms).lines.empty());
	g_startedAt = 0;
	members.clear();
	cards.clear();
}

void CancelledCallbacks()
{
	// Matchmaking can supersede an in-flight discovery without its late response creating a chat lobby.
	Tick();
	CHECK(listCall != 0);
	matchmaking = true;
	Tick();
	Return(listCall, LobbyMatchList_t{});
	CHECK(!createCall && !joinCall);
	matchmaking = false;
	clockMs += 5000;
	Tick();
	// A browser search both started and finished before the hub got its old list.
	++g_lobbySearchEpoch;
	Return(listCall, LobbyMatchList_t{});
	CHECK(!createCall && !joinCall);
	clockMs += 5000;
	Tick();
	LobbyMatchList_t found = {};
	found.m_nLobbiesMatching = 1;
	Return(listCall, found);
	CHECK(joinCall != 0 && SteamHubOwnsLobby(lobby));
	Tick(false);
	members.push_back(bob);
	LobbyEnter_t joined = {};
	joined.m_ulSteamIDLobby = lobby;
	joined.m_EChatRoomEnterResponse = k_EChatRoomEnterResponseSuccess;
	Return(joinCall, joined);
	CHECK(members.empty() && !SteamHubOwnsLobby(lobby));
	CHECK(SteamHubState().status == SteamHubStatus::Offline);

	Tick();
	Return(listCall, LobbyMatchList_t{});
	SteamHubDisconnected();
	members.push_back(bob);
	LobbyCreated_t created = {};
	created.m_eResult = k_EResultOK;
	created.m_ulSteamIDLobby = lobby;
	Return(createCall, created);
	CHECK(members.empty() && SteamHubState().status == SteamHubStatus::Offline);
	Tick();
	CHECK(!listCall);
	SteamHubConnected();
	Tick();
	CHECK(listCall != 0);
	clockMs += 13000;
	SteamHubTick();
	Return(listCall, LobbyMatchList_t{});
	CHECK(!createCall && !joinCall && SteamHubState().status == SteamHubStatus::Offline);
}

void RefusedLobby()
{
	Tick();
	LobbyMatchList_t found = {};
	found.m_nLobbiesMatching = 1;
	Return(listCall, found);
	CHECK(joinCall != 0);
	LobbyEnter_t denied = {};
	denied.m_ulSteamIDLobby = lobby;
	denied.m_EChatRoomEnterResponse = k_EChatRoomEnterResponseNotAllowed;
	Return(joinCall, denied);
	CHECK(SteamHubState().status == SteamHubStatus::Retry);
	clockMs += 5000;
	Tick();
	Return(listCall, found);
	CHECK(!joinCall && createCall != 0);
	Tick(false);
	Return(createCall, LobbyCreated_t{});
	CHECK(SteamHubState().status == SteamHubStatus::Offline);
}
}
#endif

int main()
{
	MessageText();
	History();
#ifdef IMPERIVM_TEST_STEAM_HUB
	hubtest::Simulation();
	hubtest::RoomBrowser();
	hubtest::CancelledCallbacks();
	hubtest::RefusedLobby();
	hubtest::BackgroundNavigation();
#endif
	return test::Summary("steamleague_hub");
}
