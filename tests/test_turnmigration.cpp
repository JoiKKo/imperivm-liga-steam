// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Imperivm Resurrected contributors
// Part of Imperivm Liga Steam. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#include "check.h"
#include "net/turnsampling.h"
#include "net/turnsession.h"
#include "net/turnvictory.h"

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

enum class Fault { None, History, State, Proof, NetCommands };

Input Batch(unsigned seat, unsigned seq)
{
	return {seat, seq, 2, std::to_string(seat) + '\0' + std::to_string(seq)};
}

struct Peer {
	Session session;
	Room room;
	View view;
	unsigned sent = 0, next = kFirst;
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
		if (loss.seat == kSeats || frame.tick < loss.tick) return session.Record(state);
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
				const unsigned before = peer.next;
				if (!peer.Step(now, stop, loss)) return Failed(i);
				if (!stop && before != peer.next && !s.Migrating() && !s.Removed() &&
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
						transit.emplace(now + Delay(i, j), d);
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

	void Drain()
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
			CHECK_EQ(peer.session.Checked(), stop - kFirst);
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

void ExitDuringResume(FinalResume delivery)
{
	Match match(1);
	if (!match.Play(5000)) return;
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
		CHECK(p.kind == Kind::Resume);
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

void DepartureAfterTimeout()
{
	Match match(1, 2);
	if (!match.Play(3500)) return;
	// No replies from seat 1, but Steam still lists both players.
	match.current.mask = match.previous.mask = 1;
	match.transit.clear();
	if (!match.Play((kWindow + 20) * kStepMs)) return;
	auto &s = match.peers[0].session;
	CHECK_EQ(s.Mask(), 1u);
	CHECK_EQ(s.Excluded(), 2u);
	CHECK(!s.LastPlayer());
	match.peers[0].view.mask = 1;
	if (!match.Play(1750)) return;
	CHECK(s.LastPlayer() && s.Error().empty());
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
	ExitDuringResume(FinalResume::Delayed);
	CancelReloadAfterLongWait();
	DepartureAfterTimeout();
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
	return test::Summary("turnmigration");
}
