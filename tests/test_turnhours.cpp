// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Imperivm Liga Steam contributors
// Part of Imperivm Liga Steam. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#include "net/turnpause.h"
#include "net/turnrejoin.h"
#include "net/turnscope.h"
#include "net/turnreload.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <deque>
#include <iterator>
#include <map>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {
using namespace turns;

constexpr unsigned first = 20, all = (1u << kSeats) - 1;
constexpr unsigned hour = 3600000;
unsigned Bit(unsigned seat) { return 1u << seat; }

// Each computer runs its own state machine. Only the save at a successful
// reload is copied between computers. Normal turns share packets exclusively.
struct World {
	unsigned clock = 0, turns = 0, toggles = 0, digest = 0;
	bool paused = false;
	std::array<unsigned, kSeats> orders{};
	bool Same(const World &other) const
	{
		return clock == other.clock && turns == other.turns && paused == other.paused &&
			toggles == other.toggles && digest == other.digest && orders == other.orders;
	}
};

struct Peer {
	Session session;
	World world;
	unsigned next = first, sent = 0, due = 0, stalled = 0;
	int frozen = -1;
	std::array<char, 0x404> transport{};
	std::deque<Input> held;
	std::deque<std::pair<unsigned, std::string>> inbox;
};

struct Delivery {
	unsigned from, to;
	std::string wire;
};

struct View { unsigned active, owner; };

struct Match {
	unsigned seed, rng, now = 0, active = all, owner = 0, visitor = 0, slow, rtt;
	unsigned departures = 0, returns = 0, cancels = 0, pauses = 0, moves = 0, replays = 0, deliveries = 0;
	unsigned issued = 0, retired = 0, spikes = 0, orderPeriod, untilClock = 0;
	bool traffic = true;
	std::string stage = "start";
	ReturnRoster original;
	std::array<Peer, kSeats> peers{};
	std::multimap<unsigned, Delivery> transit;
	std::array<std::array<unsigned, kSeats>, kSeats> tail{};
	std::map<unsigned, View> changes;
	std::array<unsigned, kSeats> visibility{};
	std::array<unsigned, kSeats> sentOnExit{};

	explicit Match(unsigned id) : seed(id), rng(12345u + id * 731u), slow((id * 3) % kSeats),
		rtt(500 + (id - 1) % 5 * 250), orderPeriod(550 + (id % 4) * 250)
	{
		original.lobby = 700 + id;
		original.match = 1900000000000ull + id;
		owner = id % kSeats;
		for (unsigned i = 0; i < kSeats; ++i) {
			original.players[i] = 10000 + i;
			visibility[i] = Random(5) * 125;
		}
		Start({});
	}

	unsigned Random(unsigned bound)
	{
		rng = rng * 1664525u + 1013904223u;
		return (rng >> 8) % bound;
	}

	void Require(bool ok, const std::string &why, unsigned seat = kSeats) const
	{
		if (ok) return;
		std::string detail = stage + " t=" + std::to_string(now) + "ms mask=" + std::to_string(active) +
			" host=" + std::to_string(owner) + " " + why;
		if (seat < kSeats) {
			const auto &p = peers[seat];
			detail += " seat=" + std::to_string(seat) + " tick=" + std::to_string(p.next) +
				" coordinator=" + std::to_string(p.session.Coordinator()) + " destinations=" +
				std::to_string(p.session.Destinations()) + " " + p.session.Error();
		}
		throw std::runtime_error(detail);
	}

	unsigned Latency(unsigned a, unsigned b) const
	{
		if (a == b) return 0;
		if (a == slow || b == slow) return rtt / 2;
		return 15 + ((a + b + seed) % 5) * 10;
	}

	void Send(unsigned from)
	{
		auto &s = peers[from].session;
		for (const auto &wire : s.TakeOutput()) {
			const auto targets = s.Recipients(wire) & active & ~Bit(from);
			if (static_cast<Kind>(wire.at(5)) == Kind::Replay) ++replays;
			for (unsigned to = 0; to < kSeats; ++to) {
				if (!(targets & Bit(to))) continue;
				// A retransmit holds up the rest of that reliable link only.
				unsigned delay = Latency(from, to) + Random(35);
				if (Random(6000) == 0) {
					delay += 400 + Random(900);
					++spikes;
				}
				auto &last = tail[from][to];
				last = std::max(last, now + delay);
				transit.emplace(last, Delivery{from, to, wire});
			}
		}
	}

	void Start(const World &save)
	{
		changes.clear();
		changes.emplace(0, View{active, owner});
		for (unsigned i = 0; i < kSeats; ++i) {
			auto &p = peers[i];
			p = Peer{};
			if (!(active & Bit(i))) continue;
			p.world = save;
			p.sent = save.orders[i];
			p.due = now + Random(orderPeriod);
			Room room;
			room.lobby = original.lobby;
			room.match = original.SessionId();
			room.local = i;
			room.host = owner;
			for (unsigned j = 0; j < kSeats; ++j) {
				if (!(active & Bit(j))) continue;
				room.roster[j] = original.players[j];
				room.costs[j] = static_cast<uint16_t>(Latency(i, j) * 2);
			}
			Require(p.session.Start(room, first, now), "start", i);
			Send(i);
		}
	}

	void Apply(unsigned i, const Frame &frame)
	{
		auto &p = peers[i];
		auto &w = p.world;
		Require(frame.tick == p.next++, "skipped turn", i);
		for (const auto &in : frame.inputs) {
			if (IsPause(in)) continue;
			if (in.packet.compare(0, 4, "#RJ:") == 0) {
				Require(in.seat == owner && p.frozen < 0 && in.packet.size() == 5, "invalid stop", i);
				p.frozen = in.packet.back() - '0';
			} else {
				const unsigned n = ++w.orders[in.seat];
				Require(in.packet == std::to_string(in.seat) + "/" + std::to_string(n), "lost or repeated order", i);
				w.digest = w.digest * 16777619u + n * 17 + in.seat + w.turns;
			}
		}
		if (ApplyPause(p.transport.data(), frame, i, w.paused)) {
			w.paused = !w.paused;
			++w.toggles;
		}
		if (!w.paused) w.clock += kStepMs;
		++w.turns;
		SyncSnapshot state;
		state.tick = frame.tick;
		state.clock = w.clock;
		state.speed = 1000;
		state.turn = kStepMs;
		for (unsigned j = 0; j < kSeats; ++j) state.counters[j] = w.orders[j];
		state.counters[5] ^= w.digest;
		state.counters[7] ^= w.toggles << 16;
		Require(p.session.Record(state), "record", i);
	}

	void Step()
	{
		while (!transit.empty() && transit.begin()->first <= now) {
			auto &d = transit.begin()->second;
			if (active & Bit(d.to)) {
				peers[d.to].inbox.emplace_back(d.from, std::move(d.wire));
				++deliveries;
			}
			transit.erase(transit.begin());
		}
		for (unsigned i = 0; i < kSeats; ++i) {
			if (!(active & Bit(i))) continue;
			auto &p = peers[i];
			if (p.stalled > now || p.frozen >= 0) continue;
			auto &s = p.session;
			for (const auto &msg : p.inbox)
				Require(s.Receive(original.players[msg.first], msg.second, now), "receive from " + std::to_string(msg.first), i);
			p.inbox.clear();
			if (now % 250 == 0) {
				auto view = std::prev(changes.upper_bound(now - std::min(now, visibility[i])))->second;
				view.active |= visitor;
				if (PlayingMembers(view.active, view.owner, i, s.Mask(), s.Excluded()))
					Require(s.Observe(view.active, view.owner, now), "Steam membership", i);
				else s.ForgetObservation();
			}
			Require(!s.Removed() && !s.LastPlayer(), "unexpected exclusion or victory", i);
			if (traffic && !p.world.paused && p.next > first && now >= p.due) {
				p.due = now + orderPeriod / 2 + Random(orderPeriod);
				p.held.push_back({i, 0, 1, std::to_string(i) + "/" + std::to_string(++p.sent)});
				++issued;
			}
			while (!p.held.empty() && p.next > first && s.HasInputCredit()) {
				Require(s.Submit(std::move(p.held.front()), now), "submit", i);
				p.held.pop_front();
			}
			if (!untilClock || p.world.clock < untilClock) {
				Frame frame;
				if (s.Next(now, frame)) Apply(i, frame);
			}
			Require(s.Error().empty(), "advance", i);
			Send(i);
		}
		now += 10;
	}

	void Run(unsigned ms)
	{
		const unsigned end = now + ms;
		while (now < end) Step();
	}

	template<class F> void Wait(F ready, unsigned timeout = 20000)
	{
		const unsigned end = now + timeout;
		for (;;) {
			bool done = true;
			for (unsigned i = 0; i < kSeats; ++i)
				if ((active & Bit(i)) && !ready(peers[i])) done = false;
			if (done) return;
			Require(now < end, "condition timed out", owner);
			Step();
		}
	}

	unsigned Other(unsigned except) const
	{
		for (unsigned n = 1; n < kSeats; ++n) {
			const unsigned candidate = (except + n) % kSeats;
			if (active & Bit(candidate)) return candidate;
		}
		throw std::runtime_error("no other player");
	}

	void Toggle(unsigned seat, bool pause)
	{
		auto &p = peers[seat];
		Require(p.world.paused != pause, "wrong local pause state", seat);
		transportstart::SetRequest(p.transport.data(), {1, 1});
		Input input;
		Require(CapturePause(p.transport.data(), seat, p.world.paused, input), "capture pause", seat);
		p.held.push_back(std::move(input));
	}

	void Pause(bool pause, unsigned seat, bool duplicate = false)
	{
		stage = pause ? "pause" : "resume";
		Toggle(seat, pause);
		if (duplicate) Toggle(Other(seat), pause);
		if (pause) ++pauses;
		Wait([&](const Peer &p) { return p.world.paused == pause; });
	}

	void Drop(unsigned seat)
	{
		Require((active & Bit(seat)) != 0, "inactive departure", seat);
		sentOnExit[seat] = peers[seat].sent;
		active &= ~Bit(seat);
		if (owner == seat) owner = Other(seat);
		changes[now] = {active, owner};
		++departures;
	}

	void Agree()
	{
		Wait([&](const Peer &p) {
			return p.session.Mask() == active && !p.session.Migrating() && p.session.Owner() == owner &&
				p.session.Coordinator() == peers[owner].session.Coordinator();
		});
		++moves;
	}

	void Cancel(unsigned slot, bool loseHost)
	{
		stage = loseHost ? "host left before GO" : "cancelled transfer";
		const auto previous = owner;
		if (loseHost) {
			Drop(owner);
			std::array<ReloadHostWatch, kSeats> watches;
			unsigned resumed = 0;
			const auto began = now;
			while (resumed != active) {
				Require(now - began <= 5000, "orphaned reload");
				for (unsigned i = 0; i < kSeats; ++i) {
					if (!(active & Bit(i)) || (resumed & Bit(i)) || now - began < visibility[i]) continue;
					OnlineRoom lobby;
					lobby.id = original.lobby;
					lobby.info.owner = original.players[owner];
					lobby.info.coordinatedTurns = lobby.info.playing = true;
					lobby.info.startedMs = original.match;
					for (unsigned j = 0; j < kSeats; ++j) {
						if (!(active & Bit(j))) continue;
						OnlineMember member;
						member.id = original.players[j];
						member.me = i == j;
						member.owner = j == owner;
						lobby.members.push_back(member);
					}
					if (watches[i].Lost(lobby, original.players[previous], now)) {
						resumed |= Bit(i);
						peers[i].frozen = -1;
						peers[i].session.ResumeAfterReloadCancel(now);
					}
				}
				Run(50);
			}
		} else {
			Require(CanCancelReturn(true, false, false), "cancel before ACK");
			Run(seed % 2 ? 90000 : 4500);
			for (unsigned i = 0; i < kSeats; ++i) {
				if (!(active & Bit(i))) continue;
				peers[i].frozen = -1;
				peers[i].session.ResumeAfterReloadCancel(now);
			}
		}
		visitor = 0;
		++cancels;
		if (loseHost) Agree();
		Run(4000);
		Require(!(peers[owner].session.Mask() & Bit(slot)), "cancelled seat became active");
		traffic = true;
	}

	void Return(unsigned slot, bool cancel = false, bool loseHost = false)
	{
		stage = "return " + std::to_string(slot);
		// Stop issuing new orders before the checkpoint. All orders already
		// in flight from surviving players must be applied before the save.
		traffic = false;
		Run(3500);
		auto &host = peers[owner];
		Require(!host.world.paused && original.Check(original.players[slot], slot, host.session.Mask(),
			host.session.Migrating(), false) == ReturnStatus::Allow, "admission", owner);
		visitor = Bit(slot);
		Run(1250);
		host.held.push_back({owner, 0, 1, "#RJ:" + std::to_string(slot)});
		Wait([&](const Peer &p) { return p.frozen == static_cast<int>(slot); });
		const World save = host.world;
		for (unsigned i = 0; i < kSeats; ++i) {
			if (!(active & Bit(i))) continue;
			const auto &p = peers[i];
			Require(p.next == host.next && p.world.Same(save), "divergent freeze", i);
			Require(p.sent == save.orders[i], "pending order at save", i);
		}
		if (cancel) return Cancel(slot, loseHost);
		// Only the departing seat may lose its unpublished suffix. Charge it
		// once, against the agreed saved state, even across intervening reloads.
		Require(sentOnExit[slot] >= save.orders[slot], "unissued order in save", slot);
		retired += sentOnExit[slot] - save.orders[slot];
		sentOnExit[slot] = 0;
		auto restored = original;
		++restored.generation;
		const unsigned mask = transportstart::ReloadMask(active, owner, slot);
		std::array<uint32_t, kSeats> addresses{};
		std::vector<SeatMember> members;
		for (unsigned i = 0; i < kSeats; ++i) {
			addresses[i] = 0x7f4d0001u + i;
			if (mask & Bit(i)) members.push_back({original.players[i], {}, static_cast<int>(i + 1)});
		}
		const auto targets = transportstart::ReloadPeers(active, owner, slot, addresses.data(), members,
			original.players[owner], original.players[slot]);
		Require(targets.size() + 1 == members.size(), "incomplete reload");
		const std::string wire = "settings" + std::string(reinterpret_cast<const char *>(&restored), sizeof restored);
		for (auto id : targets) {
			ReturnRoster read;
			Require(ReadReturnRoster(wire, 8, mask, read) && read.Follows(original, 0), "invalid reload");
			Require(read.players[slot] == original.players[slot] && id != original.players[owner], "wrong army");
			Require(!CanCancelReturn(true, true, false), "cancel after ACK");
		}
		Run(2000 + Random(10000));
		original = restored;
		active = mask;
		visitor = 0;
		++returns;
		traffic = true;
		Start(save);
		Run(5000);
		Wait([&](const Peer &p) { return p.next > first && p.session.Mask() == active; });
	}

	void Finish(unsigned goal)
	{
		stage = "end";
		Require(active == all && visitor == 0 && !peers[owner].world.paused, "incomplete roster");
		untilClock = goal;
		while (peers[owner].world.clock + 6000 < goal) {
			Require(now < goal + 900000, "no progress");
			Step();
		}
		traffic = false;
		Wait([&](const Peer &p) { return p.world.clock >= goal; });
		Wait([&](const Peer &p) { return p.session.Checked() == p.next - first; });
		const World &final = peers[owner].world;
		unsigned applied = 0;
		for (unsigned i = 0; i < kSeats; ++i) {
			const auto &p = peers[i];
			Require(final.Same(p.world) && !p.world.paused && p.world.toggles == 2 * pauses, "final state", i);
			Require(p.sent == final.orders[i] && p.held.empty(), "pending order", i);
			applied += final.orders[i];
		}
		Require(applied + retired == issued, "unaccounted orders");
		Require(final.clock == goal && departures == returns, "incomplete match");
		std::printf("PASS,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u\n",
			seed, slow, rtt, final.clock, now, final.turns, pauses, departures, moves, returns, cancels,
			issued, applied, retired, deliveries, spikes, replays, final.digest);
	}

	void Play(bool full)
	{
		Run(full ? 70000 : 6000);
		Pause(true, slow, true);
		Run(full ? 30000 : 1500);
		Pause(false, Other(slow));
		stage = "slow guest left";
		Run(full ? 110000 : 4000);
		Drop(slow);
		Agree();
		if (full) Return(slow, true);
		Return(slow);
		if (!full) return Finish(60000);
		Run(190000);
		Pause(true, owner);
		stage = "owner left while paused";
		const auto former = owner;
		Drop(former);
		Agree();
		Run(8000);
		Pause(false, owner);
		Return(former);
		Run(190000);
		stage = "coordinator left";
		const auto coordinator = peers[owner].session.Coordinator();
		Drop(coordinator);
		Agree();
		Return(coordinator);
		Run(180000);
		stage = "three departures";
		const unsigned a = Other(owner), b = Other(a), c = Other(b);
		Drop(a);
		Run(seed % 2 ? 1700 : 350);
		Drop(b);
		Run(seed % 3 ? 2650 : 700);
		Drop(c);
		Agree();
		Return(b);
		Return(a);
		Return(c);
		Run(165000);
		stage = "transfer preparation";
		const auto guest = Other(owner), oldHost = owner;
		Drop(guest);
		Agree();
		Return(guest, true, true);
		Return(guest);
		Return(oldHost);
		for (unsigned j = 0; j < 5; ++j) {
			stage = "jitter and temporary stall";
			peers[(seed + j) % kSeats].stalled = now + 500 + Random(2500);
			Run(380000);
			Pause(true, (owner + j) % kSeats, j % 2 != 0);
			Run(5000 + Random(55000));
			Pause(false, (slow + j) % kSeats);
		}
		Finish(hour);
	}
};
}

int main(int argc, char **argv)
{
	const bool full = argc == 3 && std::string(argv[1]) == "--hour";
	if (argc != 1 && !full) return 2;
	const unsigned seed = full ? std::strtoul(argv[2], nullptr, 10) : 1;
	if (!seed || seed > 20) return 2;
	try {
		Match match(seed);
		match.Play(full);
		return 0;
	} catch (const std::exception &error) {
		std::printf("FAIL,%u,%s\n", seed, error.what());
		return 1;
	}
}
