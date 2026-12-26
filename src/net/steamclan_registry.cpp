// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Imperivm Liga Steam contributors
// Part of Imperivm Liga Steam. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#include "net/steamclan_registry.h"

#define NOMINMAX
#include <windows.h>
#include <algorithm>
#include <charconv>
#include <cstdint>
#include <ctime>
#include <map>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "core/warclans.h"
#include "core/winpath.h"
#include "core/warreport.h"
#include "net/steamclans.h"
#include "net/steamnet.h"
#include "net/warlocal.h"

namespace steamclans {
namespace {
// One Steam-owned row per account, at most 64 int32s. An invitation alone cannot enrol a player.
constexpr uint32_t kFormat = 0x0143534c;
// 1.3.4 treats the revision as an opaque nonzero counter. Reserve a marked high
// byte for leaders' crests without taking space from invitations or WAR results.
constexpr uint32_t kRevisionMask = 0x00ffffff, kCrestBase = 0x40;
constexpr uint64_t kBase = 76561197960265728ULL;
constexpr size_t kSlots = 16, kRecent = 4;
constexpr const char *kUnavailable = "Could not load clans from Steam.";
constexpr const char *kSaveFailed = "Steam could not confirm the change. Refresh your clan before trying again.";
constexpr const char *kRosterChanged = "Check your roster and set up WAR CLANS again.";
constexpr const char *kNotLeader = "Only the leader can edit the clan. The leader cannot be moved or removed.";

struct Invitation {
	uint16_t token = 0;
	ClanRole role = ClanRole::None;
};

struct Match {
	uint64_t other = 0, witness = 0;
	int64_t at = 0;
	uint32_t seconds = 0;
	bool won = false, surrender = false, paired = false;
};

struct Card {
	uint32_t revision = 0, created = 0;
	int crest = -1;
	std::string tag;
	std::map<uint64_t, Invitation> invites;
	uint64_t joined = 0;
	uint16_t token = 0;
	int wins = 0, losses = 0;
	int64_t through = 0;
	std::vector<Match> recent;
};

struct Packet {
	std::vector<int32_t> words;
	size_t pos = 0;
	bool valid = true;

	void Put(uint64_t value, int bytes)
	{
		for (int n = 0; n < bytes; ++n, ++pos) {
			if (!(pos % 4)) words.push_back(0);
			words.back() |= static_cast<int32_t>(static_cast<uint32_t>(value & 255) << (pos % 4 * 8));
			value >>= 8;
		}
	}

	uint64_t Get(int bytes)
	{
		uint64_t value = 0;
		for (int n = 0; n < bytes; ++n, ++pos) {
			if (pos / 4 >= words.size()) {
				valid = false;
				return 0;
			}
			const uint32_t byte = (static_cast<uint32_t>(words[pos / 4]) >> (pos % 4 * 8)) & 255;
			value |= static_cast<uint64_t>(byte) << (n * 8);
		}
		return value;
	}
};

Row Encode(uint64_t id, const Card &c)
{
	Packet p;
	p.Put(kFormat, 4);
	const auto marker = c.crest < 0 ? 0u : (kCrestBase + static_cast<uint32_t>(c.crest)) << 24;
	p.Put(marker | c.revision, 4);
	p.Put(c.created, 4);
	if (!c.created) {
		p.Put(c.joined ? c.joined - kBase : 0, 4);
		p.Put(c.token, 2);
	}
	else {
		p.Put(c.wins, 2);
		p.Put(c.losses, 2);
		p.Put(c.through, 8);
		p.Put(c.tag.size(), 1);
		for (unsigned char ch : c.tag) p.Put(ch, 1);
		p.Put(c.invites.size(), 1);
		for (const auto &[player, invite] : c.invites) {
			p.Put(player - kBase, 4);
			p.Put(invite.token | (invite.role == ClanRole::Academy ? 0x8000 : 0), 2);
		}
		p.Put(c.recent.size(), 1);
		for (const Match &m : c.recent) {
			p.Put(m.other - kBase, 4);
			p.Put(m.witness, 8);
			const uint64_t flags = (m.won ? 1 : 0) | (m.surrender ? 2 : 0) | (m.paired ? 4 : 0);
			p.Put(m.at | (static_cast<uint64_t>(m.seconds) << 44) | (flags << 61), 8);
		}
	}
	// The Steam sort key is constant. The client computes standings from both leaders' receipts.
	return {id, 1000, std::move(p.words)};
}

bool Decode(const Row &r, Card &c)
{
	if (r.data.size() > 64 || r.score != 1000 || !ClanParseSteamId(std::to_string(r.id))) return false;
	Packet p{r.data};
	if (p.Get(4) != kFormat) return false;
	c.revision = static_cast<uint32_t>(p.Get(4));
	c.created = static_cast<uint32_t>(p.Get(4));
	if (!c.revision) return false;
	if (!c.created) {
		const auto id = p.Get(4);
		c.joined = id ? id + kBase : 0;
		c.token = static_cast<uint16_t>(p.Get(2));
		if (c.joined == r.id || (!c.joined != !c.token) || c.token == 0x8000) return false;
	}
	else {
		const auto marker = c.revision >> 24;
		if (marker >= kCrestBase && marker < kCrestBase + 64) {
			c.crest = static_cast<int>(marker - kCrestBase);
			c.revision &= kRevisionMask;
		}
		c.wins = static_cast<int>(p.Get(2));
		c.losses = static_cast<int>(p.Get(2));
		c.through = static_cast<int64_t>(p.Get(8));
		if (c.through < 0 || c.through > 9999999999999LL || (!c.through && (c.wins || c.losses))) return false;
		const size_t length = static_cast<size_t>(p.Get(1));
		if (length > 40) return false;
		for (size_t i = 0; i < length; ++i) c.tag.push_back(static_cast<char>(p.Get(1)));
		if (!ClanTagValid(c.tag)) return false;
		const auto n = p.Get(1);
		if (n > kSlots) return false;
		for (size_t i = 0; i < n; ++i) {
			const auto player = kBase + p.Get(4), field = p.Get(2);
			Invitation invite{static_cast<uint16_t>(field & 32767), field & 32768 ? ClanRole::Academy : ClanRole::Member};
			if (player == kBase || player == r.id || !invite.token || !c.invites.emplace(player, invite).second) return false;
		}
		const auto games = p.Get(1);
		if (games > kRecent) return false;
		int64_t last = c.through;
		for (size_t i = 0; i < games; ++i) {
			Match m;
			m.other = kBase + p.Get(4);
			m.witness = p.Get(8);
			const auto value = p.Get(8);
			m.at = static_cast<int64_t>(value & ((1ULL << 44) - 1));
			m.seconds = static_cast<uint32_t>(value >> 44) & 131071;
			m.won = (value >> 61) & 1;
			m.surrender = (value >> 62) & 1;
			m.paired = (value >> 63) != 0;
			if (m.other == kBase || m.other == r.id || m.at <= last || m.at < 1000000000000LL || m.at > 9999999999999LL) return false;
			last = m.at;
			c.recent.push_back(m);
		}
	}
	return p.valid && Encode(r.id, c).data == r.data;
}

struct Registry {
	std::map<uint64_t, Card> cards;
	ClanRoster roster;
	std::map<uint64_t, size_t> byLeader;
	std::map<uint64_t, uint64_t> membership;

	bool Left(uint64_t player, uint64_t leader, const Invitation &invite) const
	{
		const auto it = cards.find(player);
		return it != cards.end() && it->second.joined == leader && it->second.token == (invite.token | 0x8000);
	}

	const Clan *Leader(uint64_t id) const
	{
		const auto it = byLeader.find(id);
		return it == byLeader.end() ? nullptr : &roster.clans[it->second];
	}

	const Clan *Of(uint64_t id) const
	{
		const auto it = membership.find(id);
		return it == membership.end() ? nullptr : Leader(it->second);
	}

	void Build()
	{
		roster.clans.clear();
		byLeader.clear();
		membership.clear();
		std::vector<std::pair<uint32_t, uint64_t>> order;
		for (const auto &[id, c] : cards) if (c.created) order.emplace_back(c.created, id);
		std::sort(order.begin(), order.end());
		// If two clients race for a tag, every client sees the same winner. The other can rename.
		struct Less {
			bool operator()(const std::wstring &a, const std::wstring &b) const
			{
				return CompareStringOrdinal(a.c_str(), -1, b.c_str(), -1, TRUE) == CSTR_LESS_THAN;
			}
		};
		std::set<std::wstring, Less> tags;
		for (const auto &entry : order) {
			const auto id = entry.second;
			const Card &c = cards.at(id);
			const auto name = winpath::Widen(c.tag, CP_UTF8);
			if (tags.count(name) || tags.count(L"ℭ." + name)) continue;
			tags.insert(name);
			tags.insert(L"ℭ." + name);
			byLeader[id] = roster.clans.size();
			roster.clans.push_back({id, c.tag});
			membership[id] = id;
			Clan &clan = roster.clans.back();
			for (const auto &[player, invite] : c.invites) {
				const auto member = cards.find(player);
				if (member == cards.end() || member->second.joined != id || member->second.token != invite.token) continue;
				membership[player] = id;
				(invite.role == ClanRole::Member ? clan.members : clan.academy).push_back(player);
			}
		}
	}
};

Registry g_cached;
uint64_t g_owner = 0;
ULONGLONG g_updated = 0;

// The clan client already serializes all access. Only label lookups may use a cached directory.
bool Load(uint64_t actor, bool labels = false)
{
	if (labels && actor == g_owner && GetTickCount64() - g_updated < 15000) return true;
	g_owner = 0;
	std::vector<Row> rows;
	if (!Read(actor, rows) || actor != SteamOwnId()) return false;
	Registry next;
	for (const Row &r : rows) {
		Card c;
		if (!Decode(r, c)) {
			if (r.id == actor) return false;
			continue;
		}
		if (!next.cards.emplace(r.id, std::move(c)).second) return false;
	}
	next.Build();
	g_cached = std::move(next);
	g_owner = actor;
	g_updated = GetTickCount64();
	return true;
}

bool Save(uint64_t actor, Card c)
{
	if (actor != SteamOwnId()) return false;
	c.revision = (c.revision + 1) & kRevisionMask;
	if (!c.revision) c.revision = 1;
	const auto row = Encode(actor, c);
	Card check;
	if (!Decode(row, check)) return false;
	g_owner = 0;
	if (!Write(row) || actor != SteamOwnId()) return false;
	g_cached.cards[actor] = std::move(c);
	g_cached.Build();
	g_owner = actor;
	g_updated = GetTickCount64();
	return true;
}

const Match *Peer(uint64_t actor, const Match &match)
{
	const auto it = g_cached.cards.find(match.other);
	if (it == g_cached.cards.end()) return nullptr;
	for (const auto &o : it->second.recent) {
		if (o.other == actor && o.at == match.at && o.witness == match.witness && o.won != match.won) return &o;
	}
	return nullptr;
}

bool Counted(uint64_t actor, const Match &match)
{
	if (const auto *peer = Peer(actor, match)) return match.paired && peer->paired;
	const auto it = g_cached.cards.find(match.other);
	return match.paired && it != g_cached.cards.end() && it->second.through >= match.at;
}

ClanDirectory Directory(uint64_t actor)
{
	const auto &db = g_cached;
	ClanDirectory out;
	const auto *me = db.Of(actor);
	if (me) out.mine = *me;
	for (const Clan &c : db.roster.clans) {
		// Registry::Build pairs the leader's invitation with the player's acceptance.
		if (&c != me) out.rosters.emplace(c.leader, c);
		const Card &card = db.cards.at(c.leader);
		ClanSummary s{c.leader, c.tag, static_cast<int>(c.members.size()), static_cast<int>(c.academy.size())};
		s.crest = card.crest;
		s.wins = card.wins;
		s.losses = card.losses;
		for (const auto &m : card.recent) if (Counted(c.leader, m)) ++(m.won ? s.wins : s.losses);
		s.points = 1000 + (s.wins - s.losses) * 20;
		out.clans.push_back(std::move(s));
		if (actor == c.leader) {
			for (const auto &[player, invite] : card.invites) {
				if (c.Role(player) == ClanRole::None && !db.Left(player, actor, invite)) out.pending[player] = invite.role;
			}
		}
		else if (!me) {
			auto invite = card.invites.find(actor);
			if (invite != card.invites.end() && !db.Left(actor, c.leader, invite->second)) out.invitations[c.leader] = invite->second.role;
		}
	}
	std::stable_sort(out.clans.begin(), out.clans.end(), [](const ClanSummary &a, const ClanSummary &b) {
		if (a.points != b.points) return a.points > b.points;
		if (a.wins != b.wins) return a.wins > b.wins;
		return a.tag < b.tag;
	});
	return out;
}

const char *Edit(const ClanQuery &q)
{
	const Registry &db = g_cached;
	const auto it = db.cards.find(q.actor);
	Card c = it == db.cards.end() ? Card{} : it->second;
	const Clan *me = db.Of(q.actor);
	const char *changed = "This invitation is no longer available. Refresh the directory.";
	switch (q.op) {
	case ClanOp::Tag: {
		if (me && me->leader != q.actor) return kNotLeader;
		if (q.crest < -1 || q.crest >= 64) return kSaveFailed;
		auto check = db.roster;
		const auto result = check.SetTag(q.actor, q.tag);
		if (result == ClanResult::TagTaken) return "This clan tag is already taken.";
		if (result != ClanResult::Ok) return "Use 1 to 10 visible characters without spaces.";
		if (c.tag == q.tag && (q.crest < 0 || q.crest == c.crest)) return nullptr;
		if (q.crest >= 0) c.crest = q.crest;
		if (!c.created) c.created = static_cast<uint32_t>(std::time(nullptr));
		c.tag = q.tag;
		c.joined = c.token = 0;
		break;
	}
	case ClanOp::Role: {
		if (!db.Leader(q.actor) || q.target == q.actor) return kNotLeader;
		if (!ClanParseSteamId(std::to_string(q.target))) return "Enter a 17-digit SteamID64.";
		if (q.role == ClanRole::None) {
			if (!c.invites.erase(q.target)) return "This account is not in your clan.";
			break;
		}
		for (auto i = c.invites.begin(); i != c.invites.end();) {
			if (db.Left(i->first, q.actor, i->second)) i = c.invites.erase(i);
			else ++i;
		}
		if (q.role != ClanRole::Member && q.role != ClanRole::Academy) return kNotLeader;
		const auto *other = db.Of(q.target);
		if (other && other->leader != q.actor) return "This account already belongs to another clan.";
		if (!c.invites.count(q.target) && c.invites.size() >= kSlots) return "Your clan has 16 members or pending invitations. Remove one first.";
		Invitation &invite = c.invites[q.target];
		if (invite.role == q.role) return nullptr;
		// Expelled members must accept a new invitation, even if they have not been online since removal.
		if (!invite.token) {
			invite.token = static_cast<uint16_t>(c.revision % 32767 + 1);
			const auto previous = db.cards.find(q.target);
			if (previous != db.cards.end() && (previous->second.token & 32767) == invite.token)
				invite.token = static_cast<uint16_t>(invite.token % 32767 + 1);
		}
		invite.role = q.role;
		break;
	}
	case ClanOp::Accept: {
		if (me || c.created || !db.Leader(q.target)) return changed;
		const auto &invitations = db.cards.at(q.target).invites;
		const auto invite = invitations.find(q.actor);
		if (invite == invitations.end() || db.Left(q.actor, q.target, invite->second)) return changed;
		c.joined = q.target;
		c.token = invite->second.token;
		break;
	}
	case ClanOp::Leave:
		if (!me || c.created || q.target != me->leader) return "This account is not in your clan.";
		c.token |= 0x8000;
		break;
	default: return kUnavailable;
	}
	return Save(q.actor, std::move(c)) ? nullptr : kSaveFailed;
}

ClanResponse Error(const char *error)
{
	ClanResponse reply;
	reply.error = error;
	return reply;
}

ClanResponse History(const ClanQuery &q, const std::string &dir)
{
	const Clan *featured = g_cached.Leader(q.target);
	if (!featured) return Error(kRosterChanged);
	ClanResponse reply;
	if (g_cached.Of(q.actor) == featured) {
		reply = LocalWarHistory(dir, q);
		if (!reply.error.empty()) return reply;
	}
	auto &games = reply.history.games;
	const auto &card = g_cached.cards.at(q.target);
	for (const auto &m : card.recent) {
		const int64_t id = m.at * 100;
		if ((q.before && id >= q.before) || !Counted(q.target, m)) continue;
		if (std::any_of(games.begin(), games.end(), [&](const WarGame &g) { return g.at == m.at; })) continue;
		const Clan *other = g_cached.Leader(m.other);
		if (!other) continue;
		WarGame g;
		g.publicSummary = true;
		g.id = id;
		g.at = m.at;
		g.durationMs = m.seconds * 1000;
		g.tag = featured->tag;
		g.result = m.won ? "win" : "loss";
		g.endedBy = m.surrender ? "surrender" : "victory";
		g.players.push_back({featured->tag, featured->tag, {}, g.result, 1, true});
		g.players.push_back({other->tag, other->tag, {}, m.won ? "loss" : "win", 2, false});
		games.push_back(std::move(g));
	}
	std::sort(games.begin(), games.end(), [](const auto &a, const auto &b) { return a.id > b.id; });
	if (games.size() > 10) {
		reply.history.more = true;
		games.resize(10);
	}
	return reply;
}

bool Select(const std::string &mode, ClanRoster &out)
{
	const auto tags = WarClanList(mode);
	if (tags.empty() || tags.size() > 2) return false;
	for (const auto &tag : tags) {
		const auto &clans = g_cached.roster.clans;
		auto it = std::find_if(clans.begin(), clans.end(), [&](const Clan &c) { return c.tag == tag; });
		if (it == clans.end()) return false;
		out.clans.push_back(*it);
	}
	return true;
}

// The same room, start and seats must be reported independently by both leaders.
// Names, client clocks and the ordering of the lobby list can differ across PCs.
uint64_t Witness(const Json &body, const ClanRoster &frozen)
{
	uint64_t hash = 14695981039346656037ULL;
	auto mix = [&](const std::string &s) {
		for (unsigned char ch : s) hash = (hash ^ ch) * 1099511628211ULL;
		hash = (hash ^ 255) * 1099511628211ULL;
	};
	mix(body.GetString("key"));
	mix(body.GetString("steamWar"));
	std::map<uint64_t, uint64_t> seats;
	for (const auto &p : body.Get("players")->arr) {
		const auto id = ClanParseSteamId(p.GetString("steamId"));
		seats[id] = frozen.Find(id)->leader;
	}
	for (const auto &[id, leader] : seats) {
		mix(std::to_string(id));
		mix(std::to_string(leader));
	}
	return hash;
}

WarDelivery Record(uint64_t actor, Match m)
{
	if (!Load(actor)) return WarDelivery::Retry;
	if (!g_cached.Leader(actor) || !g_cached.Leader(m.other)) return WarDelivery::Rejected;
	Card c = g_cached.cards.at(actor);
	if (m.at <= c.through) return WarDelivery::Sent;
	auto existing = std::find_if(c.recent.begin(), c.recent.end(), [&](const Match &item) { return item.at == m.at; });
	const bool paired = Peer(actor, m) != nullptr;
	if (existing != c.recent.end()) {
		if (existing->other != m.other || existing->witness != m.witness || existing->won != m.won) return WarDelivery::Rejected;
		if (existing->paired) return WarDelivery::Sent;
		if (!paired) return WarDelivery::Retry;
		existing->paired = true;
	}
	else {
		if (c.recent.size() == kRecent) {
			const auto &first = c.recent.front();
			if (m.at < first.at) return WarDelivery::Rejected;
			// Archiving a pending receipt also acknowledges it if the other leader has already confirmed it.
			const auto *peer = Peer(actor, first);
			if ((peer && peer->paired) || Counted(actor, first)) {
				++(first.won ? c.wins : c.losses);
			}
			else {
				const auto now = static_cast<int64_t>(std::time(nullptr)) * 1000;
				if (std::max(m.at, now) - first.at < 600000) return WarDelivery::Retry;
			}
			c.through = first.at;
			c.recent.erase(c.recent.begin());
		}
		m.paired = paired;
		c.recent.push_back(m);
		std::sort(c.recent.begin(), c.recent.end(), [](const auto &a, const auto &b) { return a.at < b.at; });
	}
	if (!Save(actor, std::move(c))) return WarDelivery::Retry;
	// Retry via the existing durable outbox. Pending rows have no effect on standings until both sides agree.
	return paired ? WarDelivery::Sent : WarDelivery::Retry;
}
}

ClanResponse Fetch(const ClanQuery &q, const std::string &dir)
{
	if (q.op == ClanOp::Screenshot || q.op == ClanOp::Replay) return LocalWarHistory(dir, q);
	if (!Load(q.actor, q.op == ClanOp::Labels)) return Error(kUnavailable);
	ClanResponse reply;
	switch (q.op) {
	case ClanOp::Tag:
	case ClanOp::Role:
	case ClanOp::Accept:
	case ClanOp::Leave:
		if (auto error = Edit(q)) return Error(error);
		break;
	case ClanOp::Directory: break;
	case ClanOp::Labels:
		for (auto id : q.ids) {
			if (const auto *clan = g_cached.Of(id)) reply.names[id] = {clan->tag, clan->Role(id) == ClanRole::Academy};
		}
		return reply;
	case ClanOp::History: return History(q, dir);
	case ClanOp::War: {
		if (q.ids.empty() || q.ids.size() > 2 || !q.ids.count(q.actor)) return Error(kRosterChanged);
		for (auto leader : q.ids) {
			const Clan *c = g_cached.Leader(leader);
			if (!c) return Error(kRosterChanged);
			reply.war.clans.push_back(*c);
		}
		WarClans war;
		if (!war.Configure(reply.war, q.actor, q.ids, q.academy)) return Error(kRosterChanged);
		reply.ticket = war.Mode();
		return reply;
	}
	}
	reply.directory = Directory(q.actor);
	return reply;
}

WarDelivery Deliver(const std::string &dir, uint64_t actor, bool start, const Json &body)
{
	const auto mode = body.GetString("steamWar");
	if (!IsWarClans(mode)) return WarDelivery::Rejected;
	ClanRoster roster;
	const bool academy = WarClansAcademy(mode);
	if (start) {
		if (!Load(actor)) return WarDelivery::Retry;
		if (!Select(mode, roster)) return WarDelivery::Rejected;
		const Json *ids = body.Get("ids");
		if (!ids || ids->type != Json::Array) return WarDelivery::Rejected;
		for (const auto &value : ids->arr) {
			const auto id = ClanParseSteamId(value.str);
			const Clan *clan = roster.Find(id);
			if (!clan || (!academy && clan->Role(id) == ClanRole::Academy)) return WarDelivery::Rejected;
		}
		return LocalWarSend(dir, actor, roster, true, body);
	}
	if (!LocalWarSnapshot(dir, actor, body, roster)) return WarDelivery::Rejected;
	const auto saved = LocalWarSend(dir, actor, roster, false, body);
	if (saved != WarDelivery::Sent) return saved;
	Match m;
	if (!WarClanOutcome(body, roster, academy, actor, m.other, m.won)) return WarDelivery::Sent;
	const auto key = body.GetString("key");
	const auto split = key.find(':');
	if (split == std::string::npos || std::from_chars(key.data() + split + 1, key.data() + key.size(), m.at).ec != std::errc())
		return WarDelivery::Rejected;
	m.seconds = static_cast<uint32_t>(std::clamp<int64_t>(body.GetInt64("durationMs") / 1000, 0, 131071));
	m.witness = Witness(body, roster);
	m.surrender = body.GetString("endedBy") == "surrender";
	return Record(actor, m);
}
}
