// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Imperivm Resurrected contributors
// Part of Imperivm Liga Steam. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#include "check.h"
#include "net/turnsampling.h"
#include "net/turnsession.h"
#include "net/turnvictory.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace {
using namespace turns;

constexpr unsigned kFirst = 20, kPlayers = 4, kAll = (1u << kPlayers) - 1;
constexpr uint64_t Id(unsigned seat) { return 10000000000ull + seat; }

struct View {
	unsigned mask = kAll, owner = 0;
};

struct Delivery {
	unsigned from, to;
	std::string wire;
};

struct Defeat {
	unsigned seat = kSeats, tick = 0, owner = 0;
	uint64_t holdUntil = 0;
};

enum class Fault { None, History, State, Proof, NetCommands, GuestState };

Input Batch(unsigned seat, unsigned seq)
{
	return {seat, seq, 2, std::to_string(seat) + '\0' + std::to_string(seq)};
}

struct Peer {
	Session session;
	Room room;
	View view;
	unsigned sent = 0, next = kFirst, defeated = 0;
	std::array<unsigned, kSeats> applied{};
	std::vector<std::array<unsigned, kSeats>> history;

	bool Step(uint64_t now, unsigned stop, const Defeat &loss)
	{
		// Hold only the simulation so the last sample can arrive via Record.
		if (room.local == loss.seat && next == loss.tick + 1 && now < loss.holdUntil) return true;
		Frame frame;
		if (next == stop || !session.Next(now, frame)) return session.Error().empty();
		CHECK_EQ(frame.tick, next);
		SyncSnapshot state;
		state.tick = static_cast<int32_t>(next++);
		state.clock = frame.tick * kStepMs;
		state.speed = 1000;
		state.turn = kStepMs;
		for (const Input &input : frame.inputs) {
			if (input.seat >= kSeats || !room.roster[input.seat]) return false;
			const Input expected = Batch(input.seat, ++applied[input.seat]);
			CHECK_EQ(input.sequence, expected.sequence);
			CHECK_EQ(input.packet, expected.packet);
			CHECK_EQ(input.commands, expected.commands);
		}
		history.push_back(applied);
		for (unsigned i = 0; i < kSeats; ++i) state.counters[i] = applied[i];
		if (loss.seat == kSeats || frame.tick < loss.tick) return session.Record(state, defeated);
		if (room.local == loss.seat && frame.tick > loss.tick) state.counters[0] ^= 1;
		return session.Record(state, session.StateMask() & (1u << loss.seat));
	}
};

// Each link is FIFO. The slow seat has a 500 ms round trip. Steam membership
// notifications arrive a poll later for each successive seat.
struct Match {
	unsigned slow;
	std::vector<Peer> peers;
	std::multimap<uint64_t, Delivery> transit;
	std::vector<Delivery> held;
	unsigned heldLink = 0, inputEvery = 1;
	View current, previous;
	uint64_t specLobby = 0;
	int viewers = 0;
	uint64_t now = 0, changed = 0;
	unsigned replays = 0, missing = 0, votes = 0, freezes = 0;
	Fault fault = Fault::None;
	Defeat loss;
	std::string error;

	unsigned Delay(unsigned from, unsigned to) const { return from == slow || to == slow ? 250 : 15; }
	bool Alive(unsigned seat) const { return current.mask & (1u << seat); }

	OnlineRoom Lobby(const Room &room, View view) const
	{
		OnlineRoom lobby;
		lobby.id = lobby.info.id = room.lobby;
		lobby.info.coordinatedTurns = true;
		lobby.info.owner = room.roster[view.owner];
		lobby.owner = room.local == view.owner;
		lobby.info.specLobby = specLobby;
		lobby.info.spectators = lobby.info.watching = viewers;
		lobby.info.specDelay = specLobby ? 30 : 0;
		for (unsigned i = kSeats; i-- > 0;) {
			if (!(view.mask & (1u << i))) continue;
			OnlineMember m;
			m.id = room.roster[i];
			m.owner = i == view.owner;
			m.me = i == room.local;
			lobby.members.push_back(m);
		}
		return lobby;
	}

	void Sample(Room &room) const
	{
		const auto lobby = Lobby(room, current);
		std::vector<NetPeerStat> stats;
		for (const auto &m : lobby.members) {
			if (m.me) continue;
			NetPeerStat link;
			link.id = m.id;
			link.connected = true;
			link.quality = 1.0f;
			link.ping = m.id == Id(slow) || room.local == slow ? 500 : 30;
			stats.push_back(link);
		}
		LobbySamples samples;
		samples.Observe(lobby, 17, stats, 0);
		CHECK(samples.Matches(room, 17, 100));
		room.costs = samples.Read(room, 17, stats, 100);
	}

	explicit Match(unsigned lagged, unsigned count = kPlayers, uint64_t broadcast = 0)
		: slow(lagged), peers(count), current{(1u << count) - 1, 0}, previous(current), specLobby(broadcast)
	{
		for (unsigned i = 0; i < count; ++i) {
			auto &room = peers[i].room;
			peers[i].view = current;
			room.lobby = 71;
			room.match = 902;
			room.local = i;
			for (unsigned j = 0; j < count; ++j) room.roster[j] = Id(j);
			Sample(room);
			CHECK(peers[i].session.Start(room, kFirst, now));
		}
	}

	void Teams(unsigned used = 0, unsigned missing = 0, bool pause = true)
	{
		const unsigned original = current.mask;
		current.mask &= ~missing;
		previous = current;
		for (unsigned i = 0; i < peers.size(); ++i) {
			if (!Alive(i)) continue;
			peers[i].view = current;
			auto stream = peers[i].room;
			stream.teams = original;
			stream.reconnectPause = pause;
			stream.teamSide = (1u << (peers.size() / 2)) - 1;
			stream.waitUsed = used;
			for (unsigned j = 0; j < peers.size(); ++j) {
				if (!(missing & (1u << j))) continue;
				stream.roster[j] = stream.costs[j] = 0;
				stream.waitLeftMs[j] = 96000;
			}
			// Different local load times must not affect the first turn or
			// let an early client resume ahead of the Steam owner.
			stream.reloadElapsed = 90000 + i * 3000;
			CHECK(peers[i].session.Start(stream, kFirst, now));
		}
	}

	bool Failed(unsigned seat)
	{
		error = "seat " + std::to_string(seat) + " at " + std::to_string(now) + " ms: " + peers[seat].session.Error();
		return false;
	}

	void Alter(Delivery &d, const Packet &packet)
	{
		Packet changedPacket = packet;
		if (fault == Fault::State && packet.kind == Kind::State) {
			changedPacket.state.counters[0] ^= 1;
		} else if (fault == Fault::GuestState && packet.kind == Kind::State && d.from == 5 && d.to == 0) {
			changedPacket.state.counters[5] ^= 1;
		} else if (fault == Fault::NetCommands && packet.kind == Kind::State && packet.state.tick == 21) {
			changedPacket.state.counters[5] ^= 1;
		} else if (fault == Fault::History && packet.kind == Kind::Resume) {
			changedPacket.history ^= 1;
		} else if (fault == Fault::Proof && packet.kind == Kind::Replay && d.to == slow) {
			bool changedProof = false;
			for (auto &input : changedPacket.frame.inputs) {
				if (Alive(input.seat) || input.sequence != missing) continue;
				input.proof[0] ^= 1;
				changedProof = true;
				break;
			}
			if (!changedProof) return;
		} else {
			return;
		}
		d.wire = Encode(changedPacket);
		CHECK(!d.wire.empty());
		CHECK(d.wire != Encode(packet));
		fault = Fault::None;
	}

	bool Run(unsigned duration, unsigned stop = 0)
	{
		const uint64_t end = now + duration;
		for (; now < end; now += 5) {
			while (!transit.empty() && transit.begin()->first <= now) {
				const auto &d = transit.begin()->second;
				if (Alive(d.to) && !peers[d.to].session.Receive(Id(d.from), d.wire, now)) return Failed(d.to);
				transit.erase(transit.begin());
			}
			for (unsigned i = 0; i < peers.size(); ++i) {
				if (!Alive(i)) continue;
				auto &peer = peers[i];
				auto &s = peer.session;
				if (now % 250 == 0) {
					const View v = now < changed + i * 250 ? previous : peer.view;
					auto lobby = Lobby(peer.room, v);
					lobby.info.playing = true;
					lobby.info.startedMs = peer.room.match;
					unsigned mask, owner;
					if (!Membership(lobby, peer.room, Id(i), mask, owner)) {
						error = "invalid player lobby";
						return false;
					}
					if (!s.Observe(mask, owner, now)) return Failed(i);
				}
				if (!s.PollTeamWait(now)) return Failed(i);
				const unsigned before = peer.next;
				if (!peer.Step(now, stop, loss)) return Failed(i);
				if (!stop && before != peer.next && peer.next % inputEvery == 0 && !s.Migrating() && !s.Removed() && !s.WaitMask() &&
					!s.Submit(Batch(i, ++peer.sent), now)) return Failed(i);
				for (const auto &wire : s.TakeOutput()) {
					Packet packet;
					CHECK(Decode(wire, packet));
					CHECK_EQ(packet.lobby, peer.room.lobby);
					if (packet.kind == Kind::Confirm) ++votes;
					if (packet.kind == Kind::Freeze) ++freezes;
					if (packet.kind == Kind::Replay) ++replays;
					if (packet.kind == Kind::Frame) CHECK_EQ(i, s.Coordinator());
					const unsigned recipients = s.Recipients(wire);
					for (unsigned j = 0; j < peers.size(); ++j) {
						if (j == i || !Alive(j) || !(recipients & (1u << j))) continue;
						Delivery d{i, j, wire};
						if (fault != Fault::None) Alter(d, packet);
						if (heldLink == ((1u << i) | (1u << j))) held.push_back(d);
						else transit.emplace(now + Delay(i, j), d);
					}
				}
				if (i == loss.seat && s.Removed()) {
					// Drain must recover these outstanding orders after the handoff.
					if (slow != i && slow < peers.size()) CHECK(peers[slow].sent > peers[loss.owner].applied[slow]);
					Drop(i, loss.owner);
				}
			}
		}
		return true;
	}

	bool Play(unsigned duration, unsigned stop = 0)
	{
		const bool ok = Run(duration, stop);
		Check(ok, error);
		return ok;
	}

	// Simulate the process dying halfway through a broadcast. One survivor
	// has already executed this frame. Another must recover it from a peer.
	void CutLastFrame(unsigned from)
	{
		auto cut = transit.end();
		unsigned tick = 0;
		for (auto it = transit.begin(); it != transit.end(); ++it) {
			const auto &d = it->second;
			Packet p;
			if (d.from != from || d.to != slow || !Decode(d.wire, p) || p.kind != Kind::Frame) continue;
			cut = it;
			tick = p.frame.tick;
		}
		CHECK(cut != transit.end());
		bool executed = false;
		for (unsigned i = 0; i < peers.size(); ++i) {
			if (i != from && peers[i].next > tick) executed = true;
		}
		CHECK(executed);
		while (cut != transit.end()) {
			if (cut->second.from == from && cut->second.to == slow) cut = transit.erase(cut);
			else ++cut;
		}
	}

	void CutAll(unsigned from)
	{
		for (auto it = transit.begin(); it != transit.end();) {
			const auto &d = it->second;
			if (d.from != from || d.to != slow) {
				++it;
				continue;
			}
			Packet p;
			CHECK(Decode(d.wire, p));
			if (p.kind == Kind::Input) {
				for (unsigned i = 0; i < peers.size(); ++i) {
					if (i != from && i != slow && peers[i].applied[from] >= p.input.sequence) missing = p.input.sequence;
				}
			}
			it = transit.erase(it);
		}
		CHECK(missing != 0);
	}

	void Remaining(unsigned mask, unsigned owner)
	{
		previous = current;
		current = {mask, owner};
		changed = now;
		for (auto &peer : peers) peer.view = current;
	}

	void Drop(unsigned seat, unsigned owner)
	{
		Remaining(current.mask & ~(1u << seat), owner);
	}

	void Verify(unsigned coordinator)
	{
		for (unsigned i = 0; i < peers.size(); ++i) {
			if (!Alive(i)) continue;
			const auto &s = peers[i].session;
			CHECK_EQ(s.Mask(), current.mask);
			CHECK_EQ(s.Destinations(), current.mask);
			CHECK_EQ(s.Owner(), current.owner);
			CHECK_EQ(s.Coordinator(), coordinator);
			CHECK(!s.Migrating());
			CHECK(s.Error().empty());
		}
	}

	void Drain(unsigned interrupted = 0)
	{
		unsigned stop = 0;
		for (unsigned i = 0; i < peers.size(); ++i) {
			if (Alive(i) && peers[i].next > stop) stop = peers[i].next;
		}
		stop += 20;
		if (!Play(5000, stop)) return;
		CHECK(transit.empty());
		for (unsigned i = 0; i < peers.size(); ++i) {
			if (!Alive(i)) continue;
			const auto &peer = peers[i];
			CHECK_EQ(peer.next, stop);
			// A guest can expire old samples during a link interruption.
			if (!(interrupted & (1u << i))) CHECK_EQ(peer.session.Checked(), stop - kFirst);
			CHECK(peer.history == peers[current.owner].history);
			for (unsigned j = 0; j < peers.size(); ++j) {
				if (Alive(j)) CHECK_EQ(peer.applied[j], peers[j].sent);
			}
		}
	}
};

void Departure(unsigned slow, unsigned initial, unsigned leaving, unsigned owner, unsigned expected)
{
	Match match(slow);
	if (!match.Play(5000)) return;
	match.Verify(initial);
	const auto before = match.peers[owner].next;
	const bool interrupted = leaving == initial;
	if (interrupted) match.CutLastFrame(leaving);
	match.Drop(leaving, owner);
	if (!match.Play(6500)) return;
	match.Verify(expected);
	CHECK(match.peers[owner].next > before + 10);
	if (interrupted) CHECK(match.replays > 0);

	// A delayed Abort from the retired roster cannot end the new session.
	Packet old;
	old.kind = Kind::Abort;
	old.lobby = 71;
	old.match = 902;
	old.mask = kAll;
	old.seat = leaving;
	old.abort.origin = old.seat;
	old.abort.tick = kFirst;
	old.abort.reason = "turn timeout";
	CHECK(match.peers[owner].session.Receive(Id(leaving), Encode(old), match.now));
	match.Drain();
}

void TwoDepartures()
{
	Match match(3);
	if (!match.Play(5000)) return;
	match.Drop(0, 3);
	if (!match.Play(6000)) return;
	match.Verify(1);
	match.Drop(1, 3);
	if (!match.Play(6000)) return;
	match.Verify(3);
	match.Drain();
}

void LostDirectInput(bool tamper)
{
	Match match(3);
	if (!match.Play(5000)) return;
	match.CutAll(0);
	match.Drop(0, 3);
	if (tamper) {
		match.fault = Fault::Proof;
		CHECK(!match.Run(6000));
		CHECK(match.fault == Fault::None);
		CHECK_EQ(match.peers[3].session.Mask(), kAll);
		CHECK(match.peers[3].session.Error().find("invalid proof for departed player") != std::string::npos);
		return;
	}
	if (!match.Play(6500)) return;
	match.Verify(1);
	CHECK(match.replays > 0);
	match.Drain();
}

void BriefAbsence()
{
	Match match(0);
	if (!match.Play(5000)) return;
	match.peers[2].view.mask &= ~(1u << 1);
	if (!match.Play(500)) return;
	match.peers[2].view = match.current;
	if (!match.Play(3000)) return;
	match.Verify(1);
	match.Drain();
}

void LastPlayer(unsigned survivor)
{
	Match match(1, 2);
	if (!match.Play(3500)) return;
	auto &peer = match.peers[survivor];
	auto &s = peer.session;
	match.Drop(1 - survivor, survivor);
	if (!match.Play(750)) return;
	CHECK(!s.LastPlayer());
	if (!match.Play(1500)) return;
	CHECK(s.LastPlayer());
	CHECK(!s.Removed() && !s.Migrating() && s.Error().empty());
	CHECK_EQ(s.Mask(), 1u << survivor);
	CHECK_EQ(s.Owner(), survivor);
	CHECK_EQ(match.freezes, 0u);
	const auto last = peer.next;
	if (!match.Play(40000)) return;
	CHECK_EQ(peer.next, last);
	CHECK(s.TakeOutput().empty());
	CHECK(s.Start(peer.room, kFirst, match.now));
	CHECK(!s.LastPlayer());
}

void LastPlayerDuringHandoff()
{
	Match match(5, 6);
	if (!match.Play(3500)) return;
	auto &s = match.peers[5].session;
	CHECK(s.Observe(0b111100, 2, match.now));
	CHECK(s.Observe(0b111100, 2, match.now + 1000));
	CHECK(s.Migrating());
	CHECK(s.Observe(0b110000, 4, match.now + 1250));
	CHECK(s.Observe(0b110000, 4, match.now + 2750));
	CHECK(s.Migrating() && !s.LastPlayer());
	CHECK(s.Observe(0b100000, 5, match.now + 3000));
	CHECK(!s.LastPlayer());
	CHECK(s.Observe(0b100000, 5, match.now + 4000));
	CHECK(s.LastPlayer() && !s.Migrating() && s.Error().empty());
	CHECK(s.TakeOutput().empty());
}

void SuccessiveDepartures()
{
	Match match(5, 6);
	if (!match.Play(3500)) return;
	match.Remaining(0b111100, 2);
	if (!match.Play(1750)) return;
	CHECK(match.freezes > 0);
	match.Remaining(0b110000, 4);
	if (!match.Play(2250)) return;
	match.Remaining(0b100000, 5);
	if (!match.Play(3500)) return;
	CHECK(match.peers[5].session.LastPlayer());
}

void SuccessiveDeparturesAtTurn97()
{
	Match match(4, 5);
	if (!match.Play(11000, 97)) return;
	match.Drop(4, 0);
	if (!match.Play(1100, 97)) return;
	auto &host = match.peers[0];
	CHECK_EQ(host.next, 97u);
	CHECK(host.session.Migrating());
	CHECK_EQ(host.session.Destinations(), 0b01111u);
	match.Drop(3, 0);
	if (!match.Play(250, 97)) return;
	match.Drop(2, 0);
	if (!match.Play(900)) return;
	CHECK_EQ(host.session.Destinations(), 0b01111u);
	if (!match.Play(16000)) return;
	match.Verify(0);
	CHECK(host.next > 97 + 50);
	CHECK(!host.session.LastPlayer() && !match.peers[1].session.LastPlayer());
	match.Drain();
	// No former seat can join the old timeline after the handoff.
	CHECK(!host.session.Observe(0b00111, 0, match.now));
	CHECK_EQ(host.session.Mask(), 0b00011u);
}

void SuccessiveDeparturesDuringElection()
{
	Match match(4, 5);
	if (!match.Play(5000)) return;
	match.CutLastFrame(0);
	match.Drop(0, 1);
	if (!match.Play(1350)) return;
	CHECK(match.peers[1].session.Migrating());
	match.Drop(3, 1);
	if (!match.Play(350)) return;
	match.Drop(2, 1);
	if (!match.Play(16000)) return;
	match.Verify(1);
	CHECK(match.replays > 0);
	match.Drain();
}

void FreezeAcrossExclusion(bool anotherLeaves)
{
	Match match(1);
	if (!match.Play(4000)) return;
	// Seat 3 stops replying. Steam still lists it. One guest sees a
	// departure about a second before the coordinator hits its limit.
	const unsigned limit = match.peers[3].next + kWindow;
	match.current.mask &= ~(1u << 3);
	if (!match.Play((kWindow - 10) * kStepMs)) return;
	if (anotherLeaves) match.current.mask &= ~(1u << 2);
	match.peers[1].view.mask &= ~(1u << (anotherLeaves ? 2 : 3));
	if (!match.Play(10 * kStepMs)) return;
	const auto &host = match.peers[0].session;
	const auto &guest = match.peers[1].session;
	CHECK(guest.Migrating());
	CHECK_EQ(host.Excluded(), 0u);
	// The slow guest's Freeze and the coordinator's Exclude cross in flight.
	if (!match.Play(kStepMs)) return;
	CHECK_EQ(match.peers[0].next, limit + 1);
	CHECK_EQ(host.Excluded(), 1u << 3);
	CHECK_EQ(guest.Excluded(), 0u);
	for (auto &peer : match.peers) peer.view = match.current;
	if (!match.Play(16000)) return;
	CHECK_EQ(guest.Excluded(), 1u << 3);
	match.Verify(0);
	match.Drain();
}

enum class FinalResume { Missing, Partial, Delayed };

void ExitDuringResume(FinalResume delivery, bool witness = false)
{
	Match match(1);
	if (witness) match.Teams();
	if (!match.Play(5000)) return;
	if (witness) CHECK(match.peers[1].session.Receive(Id(3), match.peers[3].session.ConfirmQuit(), match.now));
	match.Drop(3, 0);
	const bool missing = delivery == FinalResume::Missing;
	const bool delayed = delivery == FinalResume::Delayed;
	if (!match.Play(missing ? 1600 : 1755)) return;
	CHECK_EQ(match.freezes, 3u);
	// Seat 1 exits before its Resume, during the broadcast, or with
	// the owner's copy still in transit. No later packets can overtake it.
	unsigned targets = 0;
	auto cut = match.transit.end();
	for (auto it = match.transit.begin(); it != match.transit.end(); ++it) {
		if (it->second.from != 1) continue;
		Packet p;
		CHECK(Decode(it->second.wire, p));
		CHECK(p.kind == (witness ? Kind::TeamResume : Kind::Resume));
		targets |= 1u << it->second.to;
		if (it->second.to == (delayed ? 0u : 2u)) cut = it;
	}
	CHECK_EQ(targets, missing ? 0u : 0b0101u);
	if (cut != match.transit.end()) {
		if (delayed) match.transit.emplace(cut->first + 2300, cut->second);
		match.transit.erase(cut);
	}
	match.Drop(1, 0);
	if (delayed) match.changed += 1000;
	if (!match.Play(500)) return;
	const auto &host = match.peers[0].session;
	CHECK_EQ(host.Mask(), delivery == FinalResume::Partial ? 0b0111u : kAll);
	CHECK_EQ(match.peers[2].session.Mask(), delayed ? 0b0111u : kAll);
	if (delayed) {
		// The owner starts a second handoff before the old Resume arrives.
		if (!match.Play(2000)) return;
		CHECK_EQ(host.Mask(), 0b0111u);
		CHECK(host.Migrating());
	}
	if (!match.Play(16000)) return;
	if (witness) {
		for (unsigned i : {0u, 2u}) {
			CHECK_EQ(match.peers[i].session.Abandoned(), 8u);
			CHECK_EQ(match.peers[i].session.WaitMask(), 2u);
			CHECK_EQ(match.peers[i].session.WaitUsed(), 2u);
		}
		return;
	}
	match.Verify(0);
	match.Drain();
}

void CancelReloadAfterLongWait()
{
	Match match(3);
	if (!match.Play(5000)) return;
	auto &host = match.peers[0];
	const unsigned next = host.next;
	CHECK(host.session.Observe(1, 0, match.now));
	match.now += 90000;
	for (auto &peer : match.peers) peer.session.ResumeAfterReloadCancel(match.now);
	CHECK(host.session.Observe(1, 0, match.now));
	CHECK(!host.session.LastPlayer());
	if (!match.Play(3000)) return;
	match.Verify(0);
	CHECK(host.next > next + 10);
	match.Drain();
}

void TeamWait(unsigned count)
{
	Match match(0, count, 77);
	match.Teams();
	if (!match.Play(5000)) return;
	// The slow owner stays. The coordinator leaves with orders in flight.
	match.Drop(1, 0);
	if (!match.Play(6500)) return;
	const auto checkpoint = match.peers[0].next;
	auto &owner = match.peers[0].session;
	CHECK(owner.Coordinator() != owner.Owner());
	const auto left = owner.WaitLeftMs(1, match.now);
	CHECK(left > 110000 && left < kTeamWaitMs);
	if (!left) return;
	CHECK(match.transit.empty());
	for (unsigned i = 0; i < count; ++i) {
		if (!match.Alive(i)) continue;
		auto &p = match.peers[i];
		CHECK_EQ(p.next, checkpoint);
		CHECK_EQ(p.session.WaitMask(), 2u);
		CHECK_EQ(p.session.WaitUsed(), 2u);
		CHECK_EQ(p.session.TeamExpired(), 0u);
		CHECK(!p.session.HasInputCredit());
		CHECK(!p.session.RequestTeamSave(i, match.now));
		if (i) CHECK(!p.session.RequestTeamSave(1, match.now));
	}
	match.now += left - 1;
	CHECK_EQ(owner.WaitLeftMs(1, match.now), 1u);
	CHECK(owner.RequestTeamSave(1, match.now));
	CHECK(!owner.RequestTeamSave(1, match.now));
	if (!match.Play(2000)) return;
	for (unsigned i = 0; i < count; ++i) {
		if (!match.Alive(i)) continue;
		auto &p = match.peers[i];
		CHECK_EQ(p.next, checkpoint);
		CHECK_EQ(p.session.TeamSaveSlot(), 1);
		p.session.ResumeAfterReloadCancel(match.now);
		CHECK_EQ(p.session.TeamSaveSlot(), -1);
	}
	CHECK(!owner.RequestTeamSave(1, match.now));
	CHECK_EQ(owner.TeamExpired(), 2u);
	if (!match.Play(3500)) return;
	for (unsigned i = 0; i < count; ++i) {
		if (!match.Alive(i)) continue;
		const auto &p = match.peers[i];
		CHECK(p.next > checkpoint + 10);
		CHECK_EQ(p.session.WaitMask(), 0u);
		CHECK_EQ(p.session.TeamExpired(), 2u);
	}
	match.Drain();
}

void TeamWaitsOverlap()
{
	Match match(5, 6);
	match.Teams();
	if (!match.Play(5000)) return;
	match.Drop(4, 0);
	if (!match.Play(6000)) return;
	auto &owner = match.peers[1].session;
	const auto tick = match.peers[1].next;
	const uint64_t deadline = match.now + owner.WaitLeftMs(4, match.now);
	match.now += 40000;
	match.Remaining(0b100110, 1);
	if (!match.Play(7000)) return;
	CHECK_EQ(owner.Owner(), 1u);
	CHECK_EQ(owner.WaitMask(), 0b011001u);
	CHECK_EQ(owner.WaitLeftMs(4, match.now) + match.now, deadline);
	CHECK(owner.WaitLeftMs(0, match.now) > 110000);
	CHECK_EQ(owner.WaitLeftMs(0, match.now), owner.WaitLeftMs(3, match.now));
	match.now = deadline;
	if (!match.Play(1500)) return;
	CHECK_EQ(owner.WaitMask(), 0b001001u);
	CHECK_EQ(owner.TeamExpired(), 0b010000u);
	CHECK(owner.RequestTeamSave(4, match.now));
	if (!match.Play(500)) return;
	for (unsigned i : {1u, 2u, 5u}) {
		CHECK_EQ(match.peers[i].next, tick);
		CHECK_EQ(match.peers[i].session.TeamSaveSlot(), 4);
		match.peers[i].session.ResumeAfterReloadCancel(match.now);
	}
	match.now += owner.WaitLeftMs(0, match.now);
	if (!match.Play(3500)) return;
	CHECK_EQ(owner.WaitMask(), 0u);
	CHECK_EQ(owner.TeamExpired(), 0b011001u);
	CHECK(match.peers[1].next > tick + 10);
	match.Drain();
}

void TeamReloadWait()
{
	Match match(0);
	match.Teams(0b1100, 0b1000);
	if (!match.Play(4500)) return;
	for (unsigned i = 0; i < 3; ++i) {
		CHECK_EQ(match.peers[i].next, kFirst + 1);
		CHECK_EQ(match.peers[i].session.WaitMask(), 8u);
	}
	CHECK_EQ(match.peers[0].session.WaitLeftMs(3, match.now), 1500u);
	CHECK_EQ(match.peers[1].session.WaitLeftMs(3, match.now), 0u);
	if (!match.Play(5000)) return;
	match.Drop(2, 0);
	if (!match.Play(6000)) return;
	for (unsigned i = 0; i < 2; ++i) {
		const auto &p = match.peers[i];
		CHECK(p.next > kFirst + 30);
		CHECK_EQ(p.session.WaitMask(), 0u);
		CHECK_EQ(p.session.WaitUsed(), 0b1100u);
		CHECK_EQ(p.session.TeamExpired(), 0b1100u);
	}
	match.Drain();
}

void TeamStalledReload()
{
	Match match(0);
	match.Teams(0b1100, 0b1000);
	// A member stays in Steam but never records the first frame.
	match.loss = {2, kFirst - 1, 0, 100000};
	if (!match.Play(9000)) return;
	auto &owner = match.peers[0].session;
	CHECK_EQ(owner.WaitLeftMs(3, match.now), 0u);
	CHECK_EQ(owner.WaitMask(), 8u);
	// Only the owner keeps polling. No Steam departure arrives.
	CHECK(owner.Observe(7, 0, match.now));
	CHECK(!owner.Observe(7, 0, match.now + 2 * kWindow * kStepMs));
	CHECK_EQ(owner.Error(), "team wait timeout");
}

void TeamExclusionFrame()
{
	Match match(1);
	match.Teams();
	if (!match.Play(4000)) return;
	const unsigned limit = match.peers[3].next + kWindow;
	match.current.mask &= ~(1u << 3);
	if (!match.Play((kWindow + 1) * kStepMs)) return;
	auto &host = match.peers[0];
	auto &guest = match.peers[1];
	CHECK_EQ(host.next, limit + 1);
	CHECK_EQ(host.session.Excluded(), 8u);
	CHECK(host.session.TeamCheckpoint());
	if (!match.Play(600, limit)) return;
	CHECK_EQ(guest.next, limit);
	CHECK_EQ(guest.session.Excluded(), 8u);
	CHECK(!guest.session.TeamCheckpoint());
	if (!match.Play(5)) return;
	CHECK_EQ(guest.next, limit + 1);
	CHECK(guest.session.TeamCheckpoint());
}

void TeamLastPlayer()
{
	Match match(1);
	match.Teams(2);
	for (auto &p : match.peers) p.defeated = 4;
	if (!match.Play(5000)) return;
	match.Remaining(1, 0);
	if (!match.Play(2000)) return;
	auto &s = match.peers[0].session;
	CHECK(s.LastPlayer());
	CHECK_EQ(s.WaitMask(), 8u);
	CHECK_EQ(s.TeamExpired(), 6u);
	CHECK(s.RequestTeamSave(3, match.now));
	CHECK_EQ(s.TeamSaveSlot(), 3);
	s.ResumeAfterReloadCancel(match.now);
	match.now += s.WaitLeftMs(3, match.now);
	CHECK(s.PollTeamWait(match.now));
	CHECK_EQ(s.WaitMask(), 0u);
	CHECK_EQ(s.TeamExpired(), 14u);
	CHECK(s.TakeOutput().empty());
}

void TeamExpiryDuringHandoff(bool toCoordinator)
{
	Match match(0, 6);
	match.Teams();
	if (!match.Play(5000)) return;
	match.Drop(5, 0);
	if (!match.Play(6000)) return;
	auto &owner = match.peers[0].session;
	CHECK_EQ(owner.Coordinator(), 1u);
	match.now += owner.WaitLeftMs(5, match.now);
	CHECK(owner.PollTeamWait(match.now));
	const auto out = owner.TakeOutput();
	CHECK_EQ(out.size(), 1u);
	if (out.size() != 1) return;
	// The owner crashes in the middle of releasing the group. One player
	// saw the expiry, and their frames may already be on their way.
	const unsigned first = toCoordinator ? 1 : 3;
	CHECK(match.peers[first].session.Receive(Id(0), out[0], match.now));
	match.Drop(0, 2);
	if (!match.Play(6000)) return;
	for (unsigned i = 1; i < 5; ++i) {
		const auto &s = match.peers[i].session;
		CHECK_EQ(s.Mask(), 0b011110u);
		CHECK_EQ(s.Owner(), 2u);
		CHECK_EQ(s.WaitMask(), 1u);
		CHECK_EQ(s.TeamExpired(), 0b100000u);
		CHECK_EQ(match.peers[i].next, match.peers[1].next);
	}
	match.now += match.peers[2].session.WaitLeftMs(0, match.now);
	if (!match.Play(3000)) return;
	match.Drain();
}

void TeamSaveInterrupted()
{
	Match match(3, 6);
	match.Teams();
	if (!match.Play(4500)) return;
	match.Drop(5, 0);
	if (!match.Play(6000)) return;
	auto &owner = match.peers[0].session;
	const uint64_t deadline = match.now + owner.WaitLeftMs(5, match.now);
	CHECK(owner.RequestTeamSave(5, match.now));
	const auto out = owner.TakeOutput();
	CHECK_EQ(out.size(), 1u);
	if (out.size() != 1) return;
	// One survivor has seen the next departure by the time the save
	// request arrives. The room check cancels it for every survivor.
	match.Drop(4, 0);
	for (unsigned i = 1; i < 4; ++i) {
		auto &s = match.peers[i].session;
		if (i == 2) CHECK(s.Observe(match.current.mask, 0, match.now));
		CHECK(s.Receive(Id(0), out[0], match.now));
		CHECK_EQ(s.TeamSaveSlot(), i == 2 ? -1 : 5);
	}
	for (auto &p : match.peers) p.session.ResumeAfterReloadCancel(match.now);
	if (!match.Play(6000)) return;
	CHECK_EQ(owner.WaitLeftMs(5, match.now) + match.now, deadline);
	CHECK_EQ(owner.WaitMask(), 0b110000u);
	CHECK(owner.RequestTeamSave(5, match.now));
	if (!match.Play(500)) return;
	for (unsigned i = 0; i < 4; ++i) {
		auto &s = match.peers[i].session;
		CHECK_EQ(s.TeamSaveSlot(), 5);
		s.ResumeAfterReloadCancel(match.now);
	}
	// The match result is final while the second teammate is still
	// eligible. Remaining spectators must never restart the countdown.
	for (auto &p : match.peers) p.session.TeamFinished();
	match.Drop(1, 0);
	if (!match.Play(6000)) return;
	CHECK_EQ(owner.WaitMask(), 0u);
	CHECK_EQ(owner.WaitUsed(), 0b110000u);
	match.Drain();
}

void QuitDuel(unsigned who, bool late = false)
{
	Match match(who, 2);
	for (auto &p : match.peers) {
		p.room.reconnectPause = true;
		CHECK(p.session.Start(p.room, kFirst, match.now));
	}
	if (!match.Play(3500)) return;
	auto &staying = match.peers[1 - who].session;
	const auto quit = match.peers[who].session.ConfirmQuit();
	CHECK(!quit.empty());
	if (!late) {
		CHECK(staying.Receive(Id(who), quit, match.now));
		CHECK(staying.Receive(Id(who), quit, match.now));
	}
	CHECK_EQ(staying.Abandoned(), 0u);
	match.Drop(who, 1 - who);
	if (!match.Play(2500)) return;
	CHECK(staying.LastPlayer());
	if (late) {
		CHECK_EQ(staying.Abandoned(), 0u);
		CHECK(staying.Receive(Id(who), quit, match.now));
	}
	CHECK_EQ(staying.Abandoned(), 1u << who);
	CHECK_EQ(staying.WaitMask(), 0u);
}

void QuitTeam(unsigned count, bool pause, bool hostLeaves)
{
	Match match(0, count);
	match.Teams(0, 0, pause);
	if (!match.Play(4500)) return;
	const unsigned who = hostLeaves ? 0u : count - 1;
	const unsigned owner = hostLeaves ? 1u : 0u;
	const unsigned witness = hostLeaves ? 2u : 1u;
	const auto quit = match.peers[who].session.ConfirmQuit();
	CHECK(!quit.empty());
	// Only one guest got a copy before Steam closed the connection.
	auto &receiver = match.peers[witness].session;
	CHECK(receiver.Receive(Id(who), quit, match.now));
	CHECK_EQ(receiver.Excluded(), 0u);
	match.Drop(who, owner);
	if (!match.Play(5500)) return;
	for (unsigned i = 0; i < count; ++i) {
		if (!match.Alive(i)) continue;
		auto &s = match.peers[i].session;
		CHECK_EQ(s.Abandoned(), 1u << who);
		CHECK_EQ(s.Excluded(), 1u << who);
		CHECK_EQ(s.WaitMask(), 0u);
		CHECK_EQ(s.WaitUsed(), 0u);
		CHECK(!s.RequestTeamSave(who, match.now));
	}
	const unsigned other = hostLeaves ? count - 1 : 2;
	const auto before = match.peers[owner].next;
	match.Drop(other, owner);
	if (!match.Play(5500)) return;
	auto &s = match.peers[owner].session;
	CHECK_EQ(s.Abandoned(), 1u << who);
	CHECK_EQ(s.WaitMask(), pause ? 1u << other : 0u);
	CHECK_EQ(s.WaitUsed(), pause ? 1u << other : 0u);
	CHECK(!s.RequestTeamSave(who, match.now));
	if (!pause) CHECK(match.peers[owner].next > before + 20);
}

void QuitWhileWaiting()
{
	Match match(1);
	match.Teams();
	if (!match.Play(3500)) return;
	match.Drop(2, 0);
	if (!match.Play(4500)) return;
	const auto quit = match.peers[3].session.ConfirmQuit();
	auto &owner = match.peers[0].session;
	const auto left = owner.WaitLeftMs(2, match.now);
	CHECK(left > 0);
	CHECK(owner.Receive(Id(3), quit, match.now));
	match.Drop(3, 0);
	if (!match.Play(5000)) return;
	CHECK_EQ(owner.Abandoned(), 8u);
	CHECK_EQ(owner.WaitMask(), 4u);
	CHECK_EQ(owner.WaitLeftMs(2, match.now), left - 5000);
	CHECK_EQ(WinningTeamSeat(15, 3, 15, owner.Mask(), owner.WaitMask()), kSeats);
	match.now += owner.WaitLeftMs(2, match.now);
	CHECK(owner.PollTeamWait(match.now));
	CHECK_EQ(WinningTeamSeat(15, 3, 15, owner.Mask(), owner.WaitMask()), 0u);
}

void UnconfirmedQuit()
{
	Match match(1);
	match.Teams();
	if (!match.Play(4000)) return;
	const auto wire = match.peers[2].session.ConfirmQuit();
	Packet notice;
	CHECK(Decode(wire, notice));
	if (notice.quits.empty()) return;
	CHECK(notice.kind == Kind::Quit);
	auto &owner = match.peers[0].session;
	auto stale = notice;
	++stale.match;
	CHECK(owner.Receive(Id(2), Encode(stale), match.now));
	auto damaged = notice;
	damaged.quits[0].proof[4] ^= 1;
	CHECK(owner.Receive(Id(2), Encode(damaged), match.now));
	notice.quits[0].seat = 3;
	CHECK(Encode(notice).empty());
	match.Drop(2, 0);
	if (!match.Play(4000)) return;
	CHECK_EQ(owner.Abandoned(), 0u);
	CHECK_EQ(owner.WaitMask(), 4u);
}

void TeamAgreement()
{
	Match different(1);
	different.Teams();
	auto handshake = different.peers[2].session.TakeOutput();
	Packet options;
	if (handshake.empty() || !Decode(handshake.front(), options)) {
		CHECK(false);
		return;
	}
	CHECK(options.reconnectPause);
	options.reconnectPause = false;
	CHECK(!different.peers[0].session.Receive(Id(2), Encode(options), different.now));
	CHECK_EQ(different.peers[0].session.Error(), std::string("inconsistent seat map or owner"));
	Match match(3);
	match.Teams();
	const auto ready = match.peers[2].session.TakeOutput();
	CHECK_EQ(ready.size(), 1u);
	if (ready.size() != 1) return;
	Packet p;
	CHECK(Decode(ready[0], p));
	CHECK(p.kind == Kind::TeamReady);
	p.waitLeftMs[1] = 100;
	CHECK(Encode(p).empty());
	p.waitLeftMs[1] = 0;
	p.teamSide = 5;
	CHECK(!match.peers[0].session.Receive(Id(2), Encode(p), match.now));
	CHECK_EQ(match.peers[0].session.Error(), std::string("inconsistent seat map or owner"));

	Match live(0);
	live.Teams();
	if (!live.Play(4000)) return;
	live.Drop(3, 0);
	if (!live.Play(4500)) return;
	Packet forged;
	forged.kind = Kind::TeamExpiry;
	forged.seat = 1;
	forged.lobby = live.peers[1].room.lobby;
	forged.match = live.peers[1].room.match;
	forged.mask = live.current.mask;
	forged.next = live.peers[1].next;
	const auto wire = Encode(forged);
	CHECK(!wire.empty());
	CHECK(!live.peers[2].session.Receive(Id(1), wire, live.now));
	CHECK_EQ(live.peers[2].session.WaitMask(), 8u);
}

void DepartureAfterTimeout(bool voluntary = false)
{
	Match match(1, 2);
	if (!match.Play(3500)) return;
	const auto quit = match.peers[1].session.ConfirmQuit();
	// No replies from seat 1, but Steam still lists both players.
	match.current.mask = match.previous.mask = 1;
	match.transit.clear();
	if (!match.Play((kWindow + 20) * kStepMs)) return;
	auto &s = match.peers[0].session;
	CHECK_EQ(s.Mask(), 1u);
	CHECK_EQ(s.Excluded(), 2u);
	CHECK(!s.LastPlayer());
	if (voluntary) CHECK(s.Receive(Id(1), quit, match.now));
	match.peers[0].view.mask = 1;
	if (!match.Play(1750)) return;
	CHECK(s.LastPlayer() && s.Error().empty());
	CHECK_EQ(s.Abandoned(), voluntary ? 2u : 0u);
}

void IncompleteDeparture()
{
	Match match(1, 2);
	auto &s = match.peers[0].session;
	CHECK(s.Observe(1, 0, 0));
	CHECK(s.Observe(1, 0, 1000));
	CHECK(!s.LastPlayer());
	match.now = 1000;
	if (!match.Play(3500)) return;
	CHECK(s.Observe(1, 0, match.now));
	s.ForgetObservation();
	CHECK(s.Observe(1, 0, match.now + 1500));
	CHECK(!s.LastPlayer());
	CHECK(s.Observe(3, 0, match.now + 2000));
	CHECK(s.Observe(1, 0, match.now + 2500));
	CHECK(!s.LastPlayer());
	s.Abort("turn timeout");
	CHECK(!s.Observe(1, 0, match.now + 4000));
	CHECK(!s.LastPlayer());
	auto &other = match.peers[1].session;
	CHECK(!other.Observe(1, 0, match.now));
	CHECK(!other.LastPlayer());
}

void PreserveResult()
{
	std::array<char, layout::kGamePlayers + layout::kPlayerSize * layout::kPlayerCount> storage{};
	std::array<char, layout::kSettingsEntries + layout::kSettingsEntrySize * layout::kSettingsEntryCount> entries{};
	auto game = storage.data(), settings = entries.data();
	auto local = layout::PlayerAt(game, 3);
	At<char *>(game, layout::kGameLocalPlayer) = local;
	At<int>(local, layout::kPlayerId) = 3;
	auto &state = At<int>(local, layout::kPlayerState);
	state = layout::kStatePlaying;
	CHECK(CanWinByDeparture(game, settings, 3));
	CHECK(!CanWinByDeparture(game, settings, kSeats));
	CHECK(!CanWinByDeparture(game, settings, 0));
	state = 2;
	CHECK(!CanWinByDeparture(game, settings, 3));
	state = 3;
	CHECK(!CanWinByDeparture(game, settings, 3));
	state = layout::kStatePlaying;
	auto &other = At<int>(layout::PlayerAt(game, 7), layout::kPlayerState);
	other = 3;
	CHECK(!CanWinByDeparture(game, settings, 3));
	other = 2;
	CHECK(CanWinByDeparture(game, settings, 3));
	At<int>(local, layout::kPlayerControl) = layout::kControlNeutral;
	CHECK(!CanWinByDeparture(game, settings, 3));
	At<int>(local, layout::kPlayerControl) = 0;
	At<void *>(local, layout::kPlayerAi) = game;
	CHECK(!CanWinByDeparture(game, settings, 3));
	At<void *>(local, layout::kPlayerAi) = nullptr;
	At<int>(layout::SettingsEntry(settings, 3), layout::kEntryType) = layout::kEntryTypeAi;
	CHECK(!CanWinByDeparture(game, settings, 3));
}

void Disagreement(bool owner)
{
	Match match(3);
	if (!match.Play(5000)) return;
	match.Drop(0, 1);
	if (owner) match.peers[3].view.owner = 2;
	else match.peers[3].view.mask &= ~(1u << 2);
	CHECK(!match.Run(20000));
	for (unsigned i = 1; i < kPlayers; ++i) CHECK_EQ(match.peers[i].session.Mask(), kAll);
}

void DifferentHistory()
{
	Match match(3);
	if (!match.Play(5000)) return;
	match.Drop(0, 3);
	match.fault = Fault::History;
	CHECK(!match.Run(6000));
	CHECK(match.error.find("migration history mismatch") != std::string::npos);
}

void DivergenceAfterHandoff()
{
	Match match(0);
	if (!match.Play(5000)) return;
	match.Drop(1, 0);
	if (!match.Play(6500)) return;
	match.Verify(2);
	match.fault = Fault::State;
	CHECK(!match.Run(1000));
	CHECK(match.error.find("state mismatch") != std::string::npos);
}

void DefeatedDesync(unsigned slow, unsigned seat, unsigned owner)
{
	Match match(slow);
	if (!match.Play(5000)) return;
	if (seat != 0) {
		match.Drop(3, 0);
		if (!match.Play(6000)) return;
	}
	match.Verify(0);
	const unsigned roster = match.current.mask;
	const unsigned bit = 1u << seat;
	const unsigned tick = match.peers[0].next + 3;
	match.loss = {seat, tick, owner, seat == slow ? match.now + 2000 : 0};
	if (!match.Play(10000)) return;
	CHECK_EQ(match.current.mask, roster & ~bit);
	CHECK_EQ(match.current.owner, owner);
	match.Verify(owner);
	for (unsigned i = 0; i < match.peers.size(); ++i) {
		const auto &peer = match.peers[i];
		CHECK_EQ(peer.session.Desynced(), (roster & (1u << i)) ? bit : 0u);
		if (roster & (1u << i)) CHECK_EQ(peer.session.DesyncTick(), tick + 1);
		CHECK_EQ(peer.session.Removed(), i == seat);
		CHECK(peer.session.Error().empty());
		if (match.Alive(i)) {
			CHECK(!peer.session.LastPlayer() && !peer.session.WaitingForDeparture());
			CHECK(peer.next > tick + 20);
		}
	}
	if (seat == slow) CHECK_EQ(match.peers[seat].next, tick + 2);
	match.Drain();
}

// Team assignments are game data. Both teams share the same eight-seat
// turn stream, while viewers belong to an independent Steam lobby.
void EightWithSpectators(unsigned slow, unsigned initial, unsigned leaving, unsigned owner, unsigned expected)
{
	Match match(slow, kSeats, 77);
	Packet viewer;
	viewer.lobby = match.peers[0].room.lobby;
	viewer.match = match.peers[0].room.match;
	viewer.mask = match.current.mask;
	viewer.coordinator = slow;
	const auto fromViewer = [&](Kind kind) {
		viewer.kind = kind;
		const auto wire = Encode(viewer);
		CHECK(!wire.empty());
		for (auto &p : match.peers) CHECK(p.session.Receive(Id(kSeats), wire, match.now));
	};
	fromViewer(Kind::Confirm);
	if (!match.Play(2600)) return;
	match.Verify(initial);
	CHECK_EQ(match.votes, kSeats);
	std::array<unsigned, kSeats> next{};
	for (unsigned i = 0; i < kSeats; ++i) next[i] = match.peers[i].next;
	match.viewers = 5;
	viewer.abort.origin = viewer.seat;
	viewer.abort.tick = kFirst;
	viewer.abort.reason = "turn timeout";
	fromViewer(Kind::Abort);
	if (!match.Play(1200)) return;
	match.specLobby = 78;
	match.viewers = 2;
	if (!match.Play(1200)) return;
	for (unsigned i = 0; i < kSeats; ++i) CHECK_EQ(match.peers[i].next, next[i] + 2400 / kStepMs);
	CHECK_EQ(match.freezes, 0u);
	match.Verify(initial);

	if (initial == leaving) match.CutAll(leaving);
	match.Drop(leaving, owner);
	if (leaving == 0) {
		match.specLobby = 0;
		match.viewers = 0;
	}
	if (!match.Play(7500)) return;
	match.Verify(expected);
	CHECK_EQ(match.freezes, kSeats - 1);
	if (initial == leaving) CHECK(match.replays > 0);
	if (leaving == 1) {
		match.Drop(0, 7);
		match.specLobby = 0;
		match.viewers = 0;
		if (!match.Play(7500)) return;
		match.Verify(expected);
		CHECK_EQ(match.freezes, (kSeats - 1) + (kSeats - 2));
	}
	match.Drain();
}

void NetCommandsMismatch()
{
	Match match(5, 6, 77);
	match.viewers = 1;
	match.fault = Fault::NetCommands;
	CHECK(!match.Run(3000));
	CHECK(match.fault == Fault::None);
	CHECK(match.error.find("state mismatch on tick 21 in netcmds") != std::string::npos);
	CHECK(match.error.find("(seats ") != std::string::npos);
	CHECK(match.error.find(", netcmds ") != std::string::npos);
}

void InterruptedGuestLink(unsigned inputEvery)
{
	Match match(3, 8);
	match.inputEvery = inputEvery;
	if (!match.Play(5000)) return;
	match.Verify(0);
	const unsigned link = (1u << 5) | (1u << 6);
	match.heldLink = link;
	const auto checked = match.peers[0].session.Checked();
	if (!match.Play(40000)) return;
	match.Verify(0);
	CHECK(match.peers[0].session.Checked() > checked + 300);
	CHECK(!match.held.empty());
	const auto &history = match.peers[0].history;
	for (const auto &peer : match.peers) {
		const size_t common = (std::min)(history.size(), peer.history.size());
		CHECK(common > 300);
		CHECK(std::equal(history.begin(), history.begin() + common, peer.history.begin()));
	}

	// Both guests still reach the coordinator. A changed counter there must stop the match.
	Match split = match;
	split.fault = Fault::GuestState;
	CHECK(!split.Run(1000));
	CHECK(split.fault == Fault::None);
	CHECK(split.peers[0].session.StateMismatch());
	CHECK(split.error.find("in netcmds") != std::string::npos);

	// Replay the delayed traffic in order, and separately try a conflicting direct copy.
	auto conflict = match.peers[6].session;
	bool altered = false;
	for (const auto &d : match.held) {
		match.transit.emplace(match.now, d);
		if (altered || d.from != 5) continue;
		Packet p;
		CHECK(Decode(d.wire, p));
		if (p.kind == Kind::Input) {
			p.input.packet[0] ^= 1;
			CHECK(!conflict.Receive(Id(5), Encode(p), match.now));
			CHECK_EQ(conflict.Error(), std::string("conflicting late input"));
			altered = true;
		} else CHECK(conflict.Receive(Id(5), d.wire, match.now));
	}
	CHECK(altered);
	match.heldLink = 0;
	if (!match.Play(1000)) return;
	const auto five = match.peers[5].session.Checked(), six = match.peers[6].session.Checked();
	if (!match.Play(3000)) return;
	CHECK(match.peers[5].session.Checked() > five + 15);
	CHECK(match.peers[6].session.Checked() > six + 15);
	match.Verify(0);
	match.Drain(link);
}

// Optional timing sweep. Cut the departing player's last link to the
// slow survivor or, if the slow player leaves, to the next active seat.
void TimingMatrix()
{
	unsigned rounds = 0;
	for (bool cut : {false, true}) {
		for (unsigned lag = 0; lag < kPlayers; ++lag) {
			for (unsigned left = 0; left < kPlayers; ++left) {
				const unsigned start = lag == 0 ? 1 : 0;
				const unsigned owner = left == 0 ? 3 : 0;
				const unsigned receiver = lag == left ? (lag + 1) % kPlayers : lag;
				unsigned expected = start;
				if (left == start) expected = owner == lag ? (lag == 3 ? 1 : 2) : owner;
				for (unsigned ms = 2000; ms < 3000; ms += 55) {
					Match match(lag);
					if (!match.Play(ms)) return;
					if (cut) {
						auto msg = match.transit.begin();
						while (msg != match.transit.end()) {
							if (msg->second.from == left && msg->second.to == receiver) msg = match.transit.erase(msg);
							else ++msg;
						}
					}
					match.Drop(left, owner);
					if (match.Play(6000)) {
						match.Verify(expected);
						match.Drain();
					}
					if (test::g_failed) {
						std::printf("slow %u, left %u at %u ms, cut %d\n", lag, left, ms, int(cut));
						return;
					}
					++rounds;
				}
			}
		}
	}
	std::printf("Timing matrix completed %u rounds\n", rounds);
}
}

int main(int argc, char **argv)
{
	if (argc == 2 && std::string(argv[1]) == "--matrix") {
		TimingMatrix();
		return test::Summary("turnmigration --matrix");
	}
	Departure(3, 0, 0, 3, 1); // Owner and coordinator leave together.
	Departure(0, 1, 1, 0, 2); // Slow owner keeps the room.
	Departure(0, 1, 0, 3, 1); // Coordinator stays despite a new owner.
	Departure(3, 0, 3, 0, 0); // Only the slow guest leaves.
	LostDirectInput(false);
	LostDirectInput(true);
	TwoDepartures();
	BriefAbsence();
	LastPlayer(0);
	LastPlayer(1);
	LastPlayerDuringHandoff();
	SuccessiveDepartures();
	SuccessiveDeparturesAtTurn97();
	SuccessiveDeparturesDuringElection();
	FreezeAcrossExclusion(false);
	FreezeAcrossExclusion(true);
	ExitDuringResume(FinalResume::Missing);
	ExitDuringResume(FinalResume::Partial);
	ExitDuringResume(FinalResume::Partial, true);
	ExitDuringResume(FinalResume::Delayed);
	CancelReloadAfterLongWait();
	for (unsigned n : {4u, 6u, 8u}) TeamWait(n);
	TeamWaitsOverlap();
	TeamReloadWait();
	TeamStalledReload();
	TeamExclusionFrame();
	TeamLastPlayer();
	TeamExpiryDuringHandoff(false);
	TeamExpiryDuringHandoff(true);
	TeamSaveInterrupted();
	QuitDuel(0);
	QuitDuel(1);
	QuitDuel(1, true);
	for (unsigned n : {4u, 6u, 8u}) {
		for (bool pause : {false, true}) {
			QuitTeam(n, pause, false);
			QuitTeam(n, pause, true);
		}
	}
	QuitWhileWaiting();
	UnconfirmedQuit();
	TeamAgreement();
	DepartureAfterTimeout();
	DepartureAfterTimeout(true);
	IncompleteDeparture();
	PreserveResult();
	Disagreement(true);
	Disagreement(false);
	DifferentHistory();
	DivergenceAfterHandoff();
	DefeatedDesync(2, 2, 0); // Last sample recorded locally after a previous departure.
	DefeatedDesync(1, 2, 0); // Fast guest waits for the slow survivor's sample.
	DefeatedDesync(3, 0, 1); // Owner and coordinator must hand off with inputs in flight.
	EightWithSpectators(0, 1, 1, 0, 2); // Coordinator, then owner.
	EightWithSpectators(0, 1, 0, 7, 1); // Owner alone.
	EightWithSpectators(7, 0, 0, 4, 4); // Owner and coordinator together.
	EightWithSpectators(7, 0, 6, 0, 0); // Ordinary guest.
	NetCommandsMismatch();
	InterruptedGuestLink(1);
	InterruptedGuestLink(10);
	return test::Summary("turnmigration");
}
