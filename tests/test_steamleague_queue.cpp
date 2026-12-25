// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 THIONG
// Part of Imperivm Liga Steam. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#ifdef IMPERIVM_TEST_STEAM_QUEUE
// The simulation swaps the implementation's private queue state between peers without any hooks in the game build.
#include "net/steamnet_league_queue.cpp"
#else
#define NOMINMAX
#endif
#include "check.h"
#include "game/roomcountdown.h"
#include "net/steamleague_queue.h"

namespace {
using namespace steamqueue;

LeaguePlayerCard Player(int id, int score)
{
	LeaguePlayerCard p;
	p.steamId = std::to_string(id);
	p.glory = score;
	return p;
}

void Metadata()
{
	CHECK_EQ(Number("76561198000000001"), 76561198000000001ull);
	CHECK_EQ(Number("0", 99), 0ull);
	CHECK_EQ(Number("", 99), 99ull);
	CHECK_EQ(Number(" 123"), 0ull);
	CHECK_EQ(Number("123x"), 0ull);
	CHECK_EQ(Number("-2"), 0ull);
	CHECK_EQ(Number("18446744073709551616"), 0ull);
	const auto id = MatchId(109775241900000001ull, 1800000000000LL);
	CHECK(id > 0 && id <= 999999999999999LL);
	CHECK(id != MatchId(109775241900000002ull, 1800000000000LL));
	CHECK(id != MatchId(109775241900000001ull, 1800000001000LL));
}

void Matchmaking()
{
	CHECK(InWindow(Window(1000, 0), 1200));
	CHECK(!InWindow(Window(1000, 0), 1201));
	CHECK(InWindow(Window(1000, 20000), 1201));
	CHECK_EQ(Window(100, 100000).from, 0);
	CHECK_EQ(Window(1000, -10000).from, 800);
	CHECK(InWindow(Window(1000, 120000), 3100));
	CHECK(!BetterLobby(10, 10, 0, 0, 0));
	CHECK(!BetterLobby(10, 12, 0, 0, 0));
	CHECK(BetterLobby(12, 10, 0, 0, 0));
	CHECK(BetterLobby(0, 12, 10, 50, 100));
	CHECK(!BetterLobby(0, 12, 10, 100, 100));
	CHECK(BetterLobby(0, 10, 12, 100, 100));
}

void LastFrameOfCountdown()
{
	SteamQueueView q;
	q.queue = "1v1";
	q.phase = SteamQueuePhase::Ready;
	q.matchId = 42;
	q.room = 9;
	q.players = {Player(1, 1000), Player(2, 1000)};
	q.players[0].host = true;
	for (auto &card : q.players) card.accepted = card.ready = card.inRoom = true;
	RoomCountdown clock;
	RoomCountdownInput input;
	input.allReady = true;
	auto step = [&](uint32_t at, const std::vector<uint64_t> &members) {
		input.blocked = !CanStart(q, 42, 9, 1, false, 2, members);
		return clock.HostStep(input, at, true).event;
	};
	CHECK(step(0, {1, 2}) == CountdownEvent::Start);
	CHECK(step(kRoomCountdownMs, {1}) == CountdownEvent::Cancel);
	CHECK(step(6000, {1, 3}) == CountdownEvent::None);
	CHECK(step(6100, {1, 1}) == CountdownEvent::None);
	CHECK(step(6200, {1, 2, 3}) == CountdownEvent::None);
	q.players[1].ready = false;
	CHECK(step(6300, {1, 2}) == CountdownEvent::None);
	q.players[1].ready = true;
	CHECK(step(7000, {2, 1}) == CountdownEvent::Start);
	q.players[1].inRoom = false;
	CHECK(step(7000 + kRoomCountdownMs, {1, 2}) == CountdownEvent::Cancel);
	q.players[1].inRoom = true;
	CHECK(step(13000, {1, 2}) == CountdownEvent::Start);
	CHECK(step(13000 + kRoomCountdownMs, {1, 2}) == CountdownEvent::Fire);
}

void SameRosterOnEveryPeer()
{
	std::vector<LeaguePlayerCard> four = {Player(2, 980), Player(4, 1150), Player(1, 960), Player(3, 1040)};
	CHECK(Arrange(four, "3", "2", 4));
	CHECK(four[2].host);
	CHECK_EQ(four[0].team, 2);
	CHECK_EQ(four[3].team, 2);
	CHECK_EQ(four[2].team, 1);
	CHECK_EQ(four[1].team, 1);
	const auto signature = Roster(four);
	std::reverse(four.begin(), four.end());
	CHECK(Arrange(four, "3", "1", 4));
	four[1].name = "Another spelling";
	CHECK_EQ(Roster(four), signature);
	four[1].glory++;
	CHECK(Roster(four) != signature);
	for (auto &p : four) p.glory = 1000;
	CHECK(Arrange(four, "3", "1", 4));
	CHECK_EQ(four[0].team, four[3].team);
	CHECK(four[1].team != four[0].team);
	CHECK_EQ(four[1].team, four[2].team);
	CHECK(!Arrange(four, "3", "1", 2));
	CHECK(!Arrange(four, "9", "2", 4));
	CHECK(!Arrange(four, "3", "9", 4));
	four.front() = four.back();
	CHECK(!Arrange(four, "3", "2", 4));
	std::vector<LeaguePlayerCard> two = {Player(1, 980), Player(2, 990)};
	CHECK(Arrange(two, "1", "2", 2));
	CHECK_EQ(two.front().team, 0);
	CHECK_EQ(two.back().team, 0);
	CHECK(!Arrange(two, "1", "2", 4));
}
}

#ifdef IMPERIVM_TEST_STEAM_QUEUE
namespace {
const uint64 room = 109775241900000001ull, actual = room + 100;
const uint64 me = 76561198000000001ull;
uint64 nextCall = 1;
unsigned now = 1800000000;
int64_t subsecond = 0;
int seats = 2, refreshed = 0;
uint32 app = 752580;
std::vector<uint64> participants, inGameRoom;
std::map<std::string, std::string> meta;
std::map<uint64, std::map<std::string, std::string>> otherLobbies;
std::vector<uint64> listed;
std::map<uint64, std::map<std::string, std::string>> cards;
bool held = false, online = true;
std::string roomTag;
}

namespace steamnet_impl {
SteamFns S;
SteamHandles g_steam;
uint64 g_lobby = 0;
std::atomic<long long> g_startedAt{0};
std::mutex g_lock;
LobbySearchState g_search;
SpectatorLobbyState g_spectate;
unsigned SteamServerSeconds() { return now; }
void Post(std::function<void()> fn) { fn(); }
std::string OwnKey() { return "key"; }
std::string Fnv(const std::string &v) { return "hash[" + v + "]"; }
std::string Data(uint64 id, const char *key)
{
	if (id == actual) return std::string(key) == "irm" ? roomTag : "";
	return id == room ? meta[key] : otherLobbies[id][key];
}
std::string Name(uint64 id) { return std::to_string(id); }
void RequestLobbySearch() { refreshed++; }
bool InLobby(uint64 id, uint64 who)
{
	const auto &members = id == actual ? inGameRoom : participants;
	return (id == room || id == actual) && std::find(members.begin(), members.end(), who) != members.end();
}
}

namespace steamnet_impl {
int64_t SteamTickMs() { return (now - 1800000000LL) * 1000 + 50000 + subsecond; }
}

bool SteamOnlineReady() { return true; }
std::string LeagueRankedRoomTag(int64_t id) { return "ranked:" + std::to_string(id); }
int LeagueDivisionIndex(int i) { return i; }
int LeagueIndexDivision(int i) { return i; }
LeagueTier LeagueIndexTier(int) { return LeagueTier::Centurion; }
void LogI(const char *, const char *, ...) {}
void LogW(const char *, const char *, ...) {}
const char *ModVersionText() { return "1.0"; }
const std::string &BuildSha256()
{
	static const std::string v = "foo";
	return v;
}
bool BuildShaValid(const std::string &) { return true; }
std::string NetRulesLevel() { return "1"; }
namespace {
using MM = ISteamMatchmaking;

void BindSteam()
{
	g_steam.mm = reinterpret_cast<MM *>(&g_steam);
	S.SteamAPI_SteamUtils_v011 = []() { return reinterpret_cast<ISteamUtils *>(&g_steam); };
	S.SteamAPI_SteamUser_v023 = []() { return reinterpret_cast<ISteamUser *>(&g_steam); };
	S.SteamAPI_ISteamUser_BLoggedOn = [](ISteamUser *) { return online; };
	S.SteamAPI_ISteamUtils_GetAppID = [](ISteamUtils *) { return app; };
	S.SteamAPI_ISteamMatchmaking_GetLobbyOwner = [](MM *, uint64) { return me; };
	S.SteamAPI_ISteamMatchmaking_GetLobbyMemberLimit = [](MM *, uint64) { return seats; };
	S.SteamAPI_ISteamMatchmaking_GetNumLobbyMembers = [](MM *, uint64 id) { return InLobby(id, g_steam.me) ? int(participants.size()) : 0; };
	S.SteamAPI_ISteamMatchmaking_GetLobbyMemberByIndex = [](MM *, uint64, int index) { return participants[index]; };
	S.SteamAPI_ISteamMatchmaking_SetLobbyData = [](MM *, uint64, const char *key, const char *value) {
		CHECK(g_steam.me == me);
		meta[key] = value;
		return true;
	};
	S.SteamAPI_ISteamMatchmaking_GetLobbyMemberData = [](MM *, uint64, uint64 id, const char *key) { return cards[id][key].c_str(); };
	S.SteamAPI_ISteamMatchmaking_SetLobbyMemberData = [](MM *, uint64, const char *key, const char *value) { cards[g_steam.me][key] = value; };
	S.SteamAPI_ISteamMatchmaking_SetLobbyJoinable = [](MM *, uint64, bool allowed) {
		held = !allowed;
		return true;
	};
	S.SteamAPI_ISteamMatchmaking_CreateLobby = [](MM *, ELobbyType type, int size) {
		CHECK(type == k_ELobbyTypeInvisible);
		CHECK_EQ(size, seats);
		return nextCall++;
	};
	S.SteamAPI_ISteamMatchmaking_JoinLobby = [](MM *, uint64 id) {
		CHECK(id == room || otherLobbies.count(id));
		return nextCall++;
	};
	S.SteamAPI_ISteamMatchmaking_LeaveLobby = [](MM *, uint64 id) {
		CHECK(id == room);
		participants.erase(std::remove(participants.begin(), participants.end(), g_steam.me), participants.end());
	};
	S.SteamAPI_ISteamMatchmaking_GetLobbyByIndex = [](MM *, int index) { return listed.at(index); };
	S.SteamAPI_ISteamMatchmaking_AddRequestLobbyListStringFilter = [](MM *, const char *key, const char *value, ELobbyComparison) {
		CHECK(std::string(key) == "irq");
		CHECK(std::string(value).find("ir-s1-") == 0);
	};
	S.SteamAPI_ISteamMatchmaking_AddRequestLobbyListDistanceFilter = [](MM *, ELobbyDistanceFilter) {};
	S.SteamAPI_ISteamMatchmaking_AddRequestLobbyListResultCountFilter = [](MM *, int) {};
	S.SteamAPI_ISteamMatchmaking_RequestLobbyList = [](MM *) { return nextCall++; };
}

// The SDK callbacks of two or four users visit the same in-memory lobby. Switch the per-client
// state only once all outstanding callbacks have been delivered.
struct Client {
	Search search;
	SteamQueueView saved;
	unsigned gen = 0;
	uint64 id = 0;
	void Load()
	{
		CHECK(calls.empty());
		g_steam.me = id;
		g_lobby = 0;
		q = search;
		shown = saved;
		generation = gen;
		q.nextStep = 0;
	}
	void Save()
	{
		search = q;
		saved = shown;
		gen = generation;
	}
};

template <typename T>
void Return(uint64 call, const T &value)
{
	CHECK(SteamQueueCallback(call, T::k_iCallback, &value, sizeof(value)));
}

void ResetWorld()
{
	participants.clear();
	inGameRoom.clear();
	g_startedAt = 0;
	meta.clear();
	listed = {room};
	otherLobbies.clear();
	cards.clear();
	held = false;
	roomTag.clear();
	g_search.loading = false;
	retiring = 0;
	CHECK_EQ(int(calls.size()), 0);
}

void FindMatch(std::vector<Client> &people, bool anotherPlaying = false)
{
	for (int i = 0; i < seats; i++) {
		auto &p = people[i];
		p.id = me + i;
		p.Load();
		SteamQueueJoin(seats == 2 ? "1v1" : "2v2", 990 + i * 30, 1, 1);
		SteamQueueTick();
		CHECK(shown.phase == Phase::Searching);
		CHECK(q.call != 0);
		CHECK(!SteamQueueCallback(8000000000, 0, nullptr, 0));
		LobbyMatchList_t list = {};
		list.m_nLobbiesMatching = (i == 0 ? 0 : 1);
		if (anotherPlaying) {
			// A stale list includes the earlier match and its queue before the available lobby.
			const auto old = room - 20;
			otherLobbies[old] = {{"irq", q.key}, {"lead", std::to_string(me + 6)}, {"since", std::to_string(q.view.since)},
				{"glory", "1000"}, {"playing", "1"}, {"irm", "ranked:123"}};
			otherLobbies[old + 1] = otherLobbies[old];
			otherLobbies[old + 1].erase("playing");
			otherLobbies[old + 1].erase("irm");
			otherLobbies[old + 1]["room"] = std::to_string(old);
			listed = {old, old + 1, room};
			list.m_nLobbiesMatching += 2;
			g_search.loading = true;
			CHECK(SteamQueueDelayLobbySearch() && !g_search.loading);
		}
		Return(q.call, list);
		CHECK(q.call && calls.at(q.call).target == (!i ? 0 : room));
		participants.push_back(p.id);
		if (i == 0) {
			LobbyCreated_t c = {};
			c.m_eResult = k_EResultOK;
			c.m_ulSteamIDLobby = room;
			Return(q.call, c);
		} else {
			LobbyEnter_t e = {};
			e.m_EChatRoomEnterResponse = k_EChatRoomEnterResponseSuccess;
			e.m_ulSteamIDLobby = room;
			Return(q.call, e);
		}
		CHECK(q.lobby == room);
		p.Save();
	}
	for (auto &p : people) {
		p.Load();
		SteamQueueTick();
		CHECK(held);
		CHECK(shown.phase == Phase::Found);
		CHECK_EQ(int(shown.players.size()), seats);
		CHECK(shown.matchId == people.front().search.view.matchId || p.id == me);
		CHECK(shown.acceptBy == now * 1000LL + 30000LL);
		const int64_t initial = Now();
		subsecond = 615;
		CHECK(Now() == initial + 615);
		subsecond = 0;
		p.Save();
	}
}

enum class Scenario { Start, Expire, Missing, OtherGame, QueueDrop, Loading };

void PlayOrExpire(int n, Scenario scenario)
{
	ResetWorld();
	seats = n;
	std::vector<Client> people(seats);
	FindMatch(people);
	for (auto &p : people) {
		p.Load();
		SteamQueueAnswer(true);
		CHECK(shown.phase == Phase::Accepted);
		p.Save();
	}
	for (auto &p : people) {
		p.Load();
		SteamQueueTick();
		CHECK(shown.phase == Phase::Ready);
		if (p.id == me) {
			g_lobby = actual;
			roomTag = LeagueRankedRoomTag(shown.matchId);
			SteamQueueRoom(actual);
		} else {
			q.nextStep = 0;
			SteamQueueTick();
		}
		CHECK(shown.room == actual);
		CHECK(shown.roomAt == now * 1000LL);
		CHECK(SteamQueueRoomMatches(actual));
		CHECK(!SteamQueueRoomMatches(actual + 1));
		auto tag = roomTag;
		roomTag = "ranked:4";
		CHECK(!SteamQueueRoomMatches(actual));
		roomTag = tag;
		p.Save();
	}
	if (scenario == Scenario::Expire) {
		now += 60;
		people[0].Load();
		g_lobby = actual;
		SteamQueueReady(true);
		CHECK(!q.ready);
		SteamQueueTick();
		CHECK(shown.phase == Phase::Failed);
		return;
	}
	inGameRoom = participants;
	for (auto &p : people) {
		p.Load();
		g_lobby = actual;
		SteamQueueReady(true);
		SteamQueueTick();
		p.Save();
	}
	people.front().Load();
	g_lobby = actual;
	SteamQueueTick();
	const auto match = shown.matchId;
	auto canStart = [&] { return CanStart(shown, match, actual, me, n == 4, n, inGameRoom); };
	CHECK(canStart());
	CHECK(!CanStart(shown, match + 1, actual, me, n == 4, n, inGameRoom));
	CHECK(!CanStart(shown, match, actual + 1, me, n == 4, n, inGameRoom));
	CHECK(!CanStart(shown, match, actual, me + 1, n == 4, n, inGameRoom));
	CHECK(!CanStart(shown, match, actual, me, n == 4, n - 1, inGameRoom));
	const auto guest = inGameRoom.back();
	inGameRoom.back() = me + 100;
	CHECK(!canStart());
	inGameRoom.back() = me;
	CHECK(!canStart());
	inGameRoom.back() = guest;
	if (scenario == Scenario::OtherGame) {
		people.back().Load();
		g_lobby = actual + 1;
		otherLobbies[g_lobby]["playing"] = "1";
		SteamQueueTick();
		CHECK(shown.phase == Phase::Failed);
		people.front().Load();
		g_lobby = actual;
		SteamQueueTick();
		CHECK(!canStart());
		q.lostSince = GetTickCount64() - 6000;
		q.nextStep = 0;
		SteamQueueTick();
		CHECK(shown.phase == Phase::Failed);
		return;
	}
	if (scenario == Scenario::Missing || scenario == Scenario::Loading) {
		// Still in the invisible queue with a stale seat. The game room knows the player left.
		inGameRoom.pop_back();
		if (scenario == Scenario::Loading) g_startedAt = now;
		q.nextStep = 0;
		SteamQueueTick();
		CHECK(shown.phase == Phase::Ready && !canStart());
		CHECK(!CanStart(shown, match, actual, me, n == 4, n, participants));
		cards[guest]["seat"] = "playing";
		now += 66;
		q.nextStep = 0;
		SteamQueueTick();
		CHECK(shown.phase == (scenario == Scenario::Loading ? Phase::Ready : Phase::Failed));
		return;
	}
	if (scenario == Scenario::QueueDrop) {
		online = false;
		SteamQueueDisconnected();
		CHECK(!canStart());
		q.nextStep = 0;
		SteamQueueTick();
		CHECK(shown.phase == Phase::Ready && !canStart());
		online = true;
		q.nextStep = 0;
		SteamQueueTick();
		CHECK(canStart());
		participants.pop_back();
		q.nextStep = 0;
		SteamQueueTick();
		CHECK(shown.phase == Phase::Ready && !canStart());
		participants.push_back(guest);
		q.nextStep = 0;
		SteamQueueTick();
		CHECK(canStart());
	}
	now += 70;
	for (auto &p : people) {
		p.Load();
		g_lobby = actual;
		SteamQueueTick();
		CHECK(shown.phase == Phase::Ready);
		for (auto &s : shown.players) CHECK(s.ready && s.accepted && s.inRoom);
		p.Save();
	}
	for (auto &p : people) {
		p.Load();
		g_lobby = actual;
		SteamQueueLeave(true);
		CHECK(shown.phase == Phase::Idle);
		CHECK(retiring == room);
		retireAt = 0;
		SteamQueueTick();
		CHECK(retiring == 0);
	}
	CHECK(participants.empty());
}

void ParallelSearch(int n)
{
	ResetWorld();
	seats = n;
	std::vector<Client> peers(n);
	FindMatch(peers, true);
	CHECK(otherLobbies[room - 20]["playing"] == "1");
	CHECK(otherLobbies[room - 19]["room"] == std::to_string(room - 20));
	for (auto &p : peers) {
		p.Load();
		SteamQueueAnswer(true);
		p.Save();
	}
	for (auto &p : peers) {
		p.Load();
		SteamQueueTick();
		CHECK(shown.phase == Phase::Ready && meta["irq"] == "matched");
		CHECK(shown.matchId != 123 && !shown.room);
		p.Save();
	}
	for (auto &p : peers) {
		p.Load();
		SteamQueueLeave();
	}
	refreshBrowser = false;
}

void AsymmetricListing()
{
	ResetWorld();
	seats = 2;
	Client a;
	a.id = me;
	a.Load();
	SteamQueueJoin("1v1", 1000, 0, 0);
	g_search.loading = true;
	g_search.loadingSince = GetTickCount() - 1500;
	SteamQueueTick();
	CHECK(!g_search.loading && q.call);
	Return(q.call, LobbyMatchList_t{});
	participants.push_back(me);
	LobbyCreated_t c = {};
	c.m_eResult = k_EResultOK;
	c.m_ulSteamIDLobby = room;
	Return(q.call, c);
	const auto other = room + 1;
	otherLobbies[other] = meta;
	otherLobbies[other]["lead"] = std::to_string(me + 1);
	listed = {other};
	for (int i = 0; i < 3; ++i) {
		CHECK(q.lobby == room && !q.call);
		Matches(1);
	}
	CHECK(!q.lobby && !q.call && participants.empty());
	Matches(1);
	CHECK(q.call && calls.at(q.call).target == other);
	LobbyEnter_t e = {};
	e.m_EChatRoomEnterResponse = k_EChatRoomEnterResponseFull;
	Return(q.call, e);
	CHECK(q.skipUntil.count(other) && q.view.phase == Phase::Searching);
	Matches(1);
	CHECK(q.call && calls.at(q.call).operation == Operation::Create);
	SteamQueueLeave();
	Return(calls.begin()->first, c);
	refreshBrowser = false;
}

void QueueSimulation()
{
	BindSteam();
	ParallelSearch(2);
	ParallelSearch(4);
	AsymmetricListing();
	for (int n : {2, 4}) {
		for (auto scenario : {Scenario::Start, Scenario::Expire, Scenario::Missing, Scenario::OtherGame, Scenario::QueueDrop, Scenario::Loading})
			PlayOrExpire(n, scenario);
	}
	ResetWorld();
	seats = 2;
	std::vector<Client> duel(2);
	FindMatch(duel);
	duel[1].Load();
	SteamQueueAnswer(false);
	CHECK(shown.phase == Phase::Idle);
	duel[0].Load();
	SteamQueueTick();
	CHECK(shown.phase == Phase::Failed);
	CHECK(participants.empty());
	ResetWorld();
	duel = std::vector<Client>(2);
	FindMatch(duel);
	now += 30;
	duel[0].Load();
	SteamQueueAnswer(true);
	CHECK(shown.phase == Phase::Found);
	CHECK(cards[me]["accept"].empty());
	SteamQueueTick();
	CHECK(shown.phase == Phase::Failed);
	ResetWorld();
	// Everyone clicked just before the deadline. Deliver the answers just after it, then let room creation expire.
	duel = std::vector<Client>(2);
	FindMatch(duel);
	now += 29;
	subsecond = 999;
	for (auto &p : duel) {
		p.Load();
		SteamQueueAnswer(true);
		CHECK(shown.phase == Phase::Accepted);
		p.Save();
	}
	subsecond = 0;
	now += 2;
	for (auto &p : duel) {
		p.Load();
		SteamQueueTick();
		CHECK(shown.phase == Phase::Ready && shown.readyAt == shown.acceptBy);
		p.Save();
	}
	now += 89;
	duel[0].Load();
	g_lobby = actual;
	roomTag = LeagueRankedRoomTag(shown.matchId);
	SteamQueueRoom(actual);
	CHECK(shown.phase == Phase::Failed && !shown.room);
	ResetWorld();
	Client a;
	a.id = me;
	a.Load();
	app = 480;
	SteamQueueJoin("1v1", 1000, 0, 0);
	CHECK(shown.phase == Phase::Failed);
	CHECK(calls.empty());
	app = 752580;
	SteamQueueJoin("1v1", 1000, 0, 0);
	SteamQueueTick();
	CHECK(SteamQueueDelayLobbySearch());
	LobbyMatchList_t list = {};
	Return(q.call, list);
	const auto req = q.call;
	SteamQueueLeave();
	CHECK(shown.phase == Phase::Idle);
	participants.push_back(me);
	LobbyCreated_t c = {};
	c.m_eResult = k_EResultOK;
	c.m_ulSteamIDLobby = room;
	Return(req, c);
	CHECK(participants.empty());
	SteamQueueTick();
	CHECK_EQ(refreshed, 1);
	ResetWorld();
	SteamQueueJoin("1v1", 1000, 0, 0);
	SteamQueueTick();
	CHECK(SteamQueueCallback(q.call, LobbyMatchList_t::k_iCallback, nullptr, 0));
	CHECK(shown.phase == Phase::Failed);
	CHECK(calls.empty());
}
}
#endif

int main()
{
	Metadata();
	Matchmaking();
	LastFrameOfCountdown();
	SameRosterOnEveryPeer();
#ifdef IMPERIVM_TEST_STEAM_QUEUE
	QueueSimulation();
#endif
	return test::Summary("steamleague_queue");
}
