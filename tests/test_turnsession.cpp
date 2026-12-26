// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Imperivm Resurrected contributors
// Part of Imperivm Liga Steam. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#include "check.h"
#include "net/turnsession.h"
#include "net/turnrender.h"
#include "core/telemetry.h"
#include <chrono>

#include <array>
#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace {
using namespace turns;

constexpr unsigned kFirst = 20;
std::vector<std::string> frames;

Room Seats(unsigned local, unsigned count = 2)
{
	Room r;
	r.lobby = 100;
	r.match = 222333444555ull;
	r.local = local;
	r.host = 0;
	for (unsigned i = 0; i < count; ++i) r.roster[i] = 10000000000ull + i;
	return r;
}

Packet Message(Kind kind, unsigned seat, unsigned count = 2)
{
	const Room r = Seats(seat, count);
	Packet p;
	p.kind = kind;
	p.lobby = r.lobby;
	p.match = r.match;
	p.seat = seat;
	p.mask = (1u << count) - 1;
	p.roster = r.roster;
	p.owner = r.host;
	p.coordinator = r.host;
	return p;
}

SyncSnapshot State(unsigned tick, unsigned seat)
{
	SyncSnapshot s;
	s.tick = static_cast<int32_t>(tick);
	s.clock = tick * 168;
	s.turn = kStepMs;
	s.speed = 1400;
	s.mask = 1u << seat;
	s.delay = 17 + seat;
	for (unsigned i = 0; i < 8; ++i) s.counters[i] = tick * 31 + i;
	return s;
}

Input Batch(unsigned seat, unsigned seq)
{
	return {seat, seq, 2, std::to_string(seat) + '\0' + std::to_string(seq)};
}

struct Delivery {
	uint64_t from;
	unsigned to;
	std::string wire;
};

void AllToAll(unsigned count, unsigned slow, unsigned slowLink, unsigned owner, unsigned expectedCoordinator)
{
	telemetry::Begin(telemetry::Mode::Ranked, telemetry::Role::Host);
	// A virtual clock drives the same Session and encoded messages on each peer.
	// Each direction costs 15 ms, except links to the slow player.
	const auto delay = [&](unsigned i, unsigned j) { return i == slow || j == slow ? slowLink : 15u; };
	const unsigned late = (2 * slowLink - 1) / kStepMs;
	constexpr unsigned batches = 250;
	const unsigned total = 1 + batches + late;
	std::array<Session, kSeats> peers;
	std::array<Room, kSeats> rooms;
	std::array<unsigned, kSeats> consumed{}, own{}, hellos{}, votes{}, published{};
	std::array<uint64_t, kSeats> previous{};
	std::multimap<uint64_t, Delivery> transit;
	for (unsigned i = 0; i < count; ++i) {
		auto &r = rooms[i];
		r = Seats(i, count);
		r.host = owner;
		for (unsigned j = 0; j < count; ++j) {
			if (i != j) r.costs[j] = static_cast<uint16_t>(2 * delay(i, j));
		}
		CHECK(peers[i].Start(r, kFirst, 0));
	}
	for (uint64_t now = 0; now <= total * kStepMs + 4 * slowLink; now += 5) {
		while (!transit.empty() && transit.begin()->first <= now) {
			const auto &d = transit.begin()->second;
			CHECK(peers[d.to].Receive(d.from, d.wire, now));
			if (!peers[d.to].Error().empty()) return;
			transit.erase(transit.begin());
		}
		for (unsigned i = 0; i < count; ++i) {
			Session &peer = peers[i];
			Frame frame;
			if (consumed[i] < total && peer.Next(now, frame)) {
				const unsigned n = consumed[i]++;
				CHECK_EQ(frame.tick, kFirst + n);
				frames.push_back(std::to_string(i) + "/" + std::to_string(frame.tick));
				if (!n) CHECK(frame.inputs.empty());
				else CHECK_EQ(now - previous[i], kStepMs);
				previous[i] = now;
				const unsigned expected = (n > 0 && n <= batches ? count - 1 : 0) + (n > late ? 1u : 0u);
				CHECK_EQ(frame.inputs.size(), expected);
				for (const Input &b : frame.inputs) {
					CHECK_EQ(b.sequence, b.seat == slow ? n - late : n);
					CHECK_EQ(b.packet, Batch(b.seat, b.sequence).packet);
					frames.push_back(b.packet);
					CHECK_EQ(b.commands, 2u);
					if (b.seat == i) ++own[i];
				}
				CHECK(peer.Record(State(frame.tick, i)));
				if (!i && !(n % 8)) telemetry::Timing(0, 0, slowLink / 2, 60);
				if (n < batches) CHECK(peer.Submit(Batch(i, n + 1), now));
			}
			if (!peer.Error().empty()) {
				Check(false, peer.Error());
				return;
			}
			for (const auto &wire : peer.TakeOutput()) {
				Packet packet;
				CHECK(Decode(wire, packet));
				CHECK_EQ(packet.seat, i);
				CHECK_EQ(packet.lobby, rooms[i].lobby);
				CHECK_EQ(packet.match, rooms[i].match);
				CHECK_EQ(packet.mask, (1u << count) - 1);
				if (packet.kind == Kind::Ready) {
					CHECK_EQ(packet.owner, owner);
					CHECK(packet.roster == rooms[i].roster);
					CHECK(packet.costs == rooms[i].costs);
					++hellos[i];
				} else if (packet.kind == Kind::Confirm) {
					CHECK_EQ(packet.coordinator, expectedCoordinator);
					++votes[i];
				} else if (packet.kind == Kind::Frame) {
					CHECK_EQ(i, expectedCoordinator);
					CHECK_EQ(packet.frame.tick, kFirst + published[i]);
					++published[i];
				}
				for (unsigned j = 0; j < count; ++j) {
					if (i == j) continue;
					transit.emplace(now + delay(i, j), Delivery{rooms[i].roster[i], j, wire});
				}
			}
		}
	}
	CHECK(transit.empty());
	telemetry::End();
	for (unsigned i = 0; i < count; ++i) {
		CHECK_EQ(peers[i].Coordinator(), expectedCoordinator);
		const char *reason = count == 2 ? "fewer than three players" :
			owner == expectedCoordinator ? "owner has best or equal score" : "better connections";
		CHECK_EQ(std::string(peers[i].ElectionReason()), std::string(reason));
		CHECK_EQ(hellos[i], 1u);
		CHECK_EQ(votes[i], 1u);
		CHECK_EQ(published[i], i == expectedCoordinator ? total : 0u);
		CHECK_EQ(consumed[i], total);
		CHECK_EQ(own[i], batches);
		CHECK_EQ(peers[i].Checked(), total);
		CHECK_EQ(previous[i] - previous[expectedCoordinator], i == expectedCoordinator ? 0u : delay(i, expectedCoordinator));
	}
}

void Ready(Session &s, unsigned local = 0, unsigned count = 2, unsigned first = kFirst)
{
	const auto r = Seats(local, count);
	CHECK(s.Start(r, first, 0));
	CHECK_EQ(s.TakeOutput().size(), 1u);
	for (unsigned i = 0; i < count; ++i) {
		if (i != local) CHECK(s.Receive(r.roster[i], Encode(Message(Kind::Ready, i, count)), 0));
	}
	CHECK_EQ(s.Coordinator(), r.host);
	CHECK_EQ(s.TakeOutput().size(), 1u);
	for (unsigned i = 0; i < count; ++i) {
		if (i != local) CHECK(s.Receive(r.roster[i], Encode(Message(Kind::Confirm, i, count)), 0));
	}
}

// Deliver canonical frames and state packets while the guest's render loop
// is stalled. The native update still consumes exactly one frame at a time.
unsigned CatchUp(unsigned backlog, bool accelerated, int corrupt)
{
	constexpr unsigned first = 12082 - kWindow;
	Session host, guest;
	Ready(host, 0, 2, first);
	Ready(guest, 1, 2, first);
	const auto room = Seats(0);
	unsigned consumed = 0, due = backlog * kStepMs + (backlog == kWindow ? kStepMs : 10);
	for (unsigned ms = kStepMs; ms < 4 * kWindow * kStepMs; ms += 10) {
		Frame f;
		if (ms % kStepMs == 0) {
			if (!host.Next(ms, f)) { CHECK(false); return 0; }
			CHECK_EQ(f.tick, first + ms / kStepMs - 1);
			CHECK(host.Record(State(f.tick, 0)));
			for (const auto &wire : host.TakeOutput()) CHECK(guest.Receive(room.roster[0], wire, ms));
			if (host.Excluded()) {
				CHECK_EQ(backlog, kWindow);
				CHECK_EQ(f.tick, 12082u);
				CHECK_EQ(host.Excluded(), 2u);
				CHECK(guest.Removed() && !host.StateMismatch() && !guest.StateMismatch());
				return ms;
			}
		}
		if (ms < due || !guest.QueuedFrames()) continue;
		if (!guest.Next(ms, f)) { CHECK(false); return 0; }
		CHECK_EQ(f.tick, first + consumed++);
		auto state = State(f.tick, 1);
		const bool split = corrupt >= 0 && consumed == 3;
		if (split) state.counters[corrupt] ^= 1;
		CHECK_EQ(guest.Record(state), !split);
		if (split) {
			CHECK(guest.StateMismatch());
			CHECK_EQ(guest.AbortTick(), f.tick);
			return ms;
		}
		for (const auto &wire : guest.TakeOutput()) CHECK(host.Receive(room.roster[1], wire, ms));
		if (!guest.QueuedFrames()) {
			CHECK_EQ(host.Checked(), consumed);
			CHECK_EQ(guest.Checked(), consumed);
			CHECK(!host.Excluded() && !guest.Excluded() && corrupt < 0);
			return ms - backlog * kStepMs;
		}
		const LocalWindow window{ms, ms, ms + kStepMs, 0};
		due = ms + kStepMs - (accelerated ? window.RecoveryAdvance(guest.QueuedFrames(), false) : kStepMs / 2);
	}
	CHECK(false);
	return 0;
}

// Match 12082: the lobby owner and the turn coordinator were different
// seats. Steam continued listing the silent seat through the exclusion.
void EightSeatExclusion()
{
	constexpr unsigned first = 11954, coordinator = 7, silent = 1;
	std::array<Session, kSeats> players;
	const auto roster = Seats(0, kSeats).roster;
	for (unsigned i = 0; i < kSeats; ++i) {
		Room r = Seats(i, kSeats);
		for (unsigned j = 0; j < kSeats; ++j)
			if (i != j) r.costs[j] = (i == coordinator || j == coordinator) ? 15 : 60;
		CHECK(players[i].Start(r, first, 0));
	}
	auto deliver = [&](unsigned i, const std::string &wire, unsigned now) {
		for (unsigned j = 0; j < kSeats; ++j) {
			if (j != i && (players[i].Recipients(wire) & (1u << j)))
				CHECK(players[j].Receive(roster[i], wire, now));
		}
	};
	for (int round = 0; round < 2; ++round) {
		std::array<std::vector<std::string>, kSeats> wave;
		for (unsigned i = 0; i < kSeats; ++i) wave[i] = players[i].TakeOutput();
		for (unsigned i = 0; i < kSeats; ++i)
			for (const auto &wire : wave[i]) deliver(i, wire, 0);
	}
	for (const auto &p : players) CHECK_EQ(p.Coordinator(), coordinator);
	for (unsigned n = 0; n <= kWindow + 2; ++n) {
		const unsigned now = (n + 1) * kStepMs;
		for (unsigned j = 0; j < kSeats; ++j) {
			const unsigned i = (j + coordinator) % kSeats;
			if (i == silent) continue;
			Frame f;
			if (!players[i].Next(now, f)) { CHECK(false); return; }
			CHECK_EQ(f.tick, first + n);
			CHECK(players[i].Record(State(f.tick, i)));
			for (const auto &wire : players[i].TakeOutput()) deliver(i, wire, now);
		}
		const auto &local = players[3];
		CHECK_EQ(local.Mask(), n < kWindow ? 255u : 253u);
		CHECK_EQ(local.Excluded(), n < kWindow ? 0u : 2u);
		CHECK_EQ(players[silent].Removed(), n >= kWindow);
		if (first + n == 12020) CHECK_EQ(players[silent].QueuedFrames(), 67u);
		if (first + n == 12082) CHECK_EQ(local.Checked(), kWindow + 1);
	}
	for (const auto &p : players) CHECK(p.Error().empty() && !p.StateMismatch());

	// A subsequent disagreement between survivors still stops the game.
	const unsigned now = (kWindow + 4) * kStepMs;
	Frame frame;
	auto &leader = players[coordinator];
	CHECK(leader.Next(now, frame));
	CHECK(leader.Record(State(frame.tick, coordinator)));
	for (const auto &wire : leader.TakeOutput()) deliver(coordinator, wire, now);
	auto &local = players[3];
	CHECK(local.Next(now, frame));
	auto state = State(frame.tick, 3);
	state.counters[0] ^= 1;
	CHECK(!local.Record(state));
	CHECK(local.StateMismatch());
	CHECK_EQ(local.AbortTick(), 12085u);
}

void RecoveryBoundary()
{
	LocalWindow w{100, 100, 220, 0};
	CHECK_EQ(w.RecoveryAdvance(0, false), 0u);
	CHECK_EQ(w.RecoveryAdvance(1, false), 60u);
	CHECK_EQ(w.RecoveryAdvance(16, false), 80u);
	CHECK_EQ(w.RecoveryAdvance(64, false), 90u);
	CHECK_EQ(w.RecoveryAdvance(127, true), 0u);
	w.sampled++;
	CHECK_EQ(w.RecoveryAdvance(127, false), 0u);
	w = {0xfffffff0, 0xfffffff0, 104, 0};
	CHECK_EQ(w.RecoveryAdvance(127, false), 0u);
	for (unsigned backlog : {16u, 64u, 86u, 127u}) {
		const unsigned oldMs = CatchUp(backlog, false, -1), newMs = CatchUp(backlog, true, -1);
		std::printf("backlog %u recovery ms %u -> %u\n", backlog, oldMs, newMs);
		CHECK(newMs && newMs <= oldMs);
		if (backlog >= 64) CHECK(newMs < oldMs);
	}
	CHECK_EQ(CatchUp(kWindow, true, -1), (kWindow + 1) * kStepMs);
	for (int i = 0; i < 8; ++i) CHECK(CatchUp(86, true, i));
}

void HostFirst(Session &s)
{
	Ready(s);
	Frame f;
	CHECK(!s.Next(kStepMs - 1, f));
	CHECK(s.Next(kStepMs, f));
	CHECK(f.inputs.empty());
	CHECK(s.Record(State(kFirst, 0)));
	CHECK_EQ(s.TakeOutput().size(), 2u);
}

void HandshakeAndScope()
{
	Session s;
	Frame f;
	const auto r = Seats(0);
	CHECK(s.Start(r, kFirst, 0));
	CHECK(s.Receive(0, "noise", 1));
	CHECK(s.Receive(999, "noise", 1));
	CHECK(s.Receive(r.roster[0], "noise", 1));
	Packet old = Message(Kind::Ready, 1);
	--old.match;
	CHECK(s.Receive(r.roster[1], Encode(old), 1));
	CHECK(!s.Next(5000, f));
	CHECK(s.Error().empty());
	CHECK(!s.Next(12001, f));
	CHECK(!s.Error().empty());

	CHECK(s.Start(r, kFirst, 0));
	Packet wrong = Message(Kind::Ready, 1);
	wrong.roster[0] += 2;
	CHECK(!s.Receive(r.roster[1], Encode(wrong), 1));
	CHECK(s.Start(r, kFirst, 0));
	CHECK(!s.Receive(r.roster[1], Encode(Message(Kind::Ready, 1, 3)), 1));
	CHECK(s.Start(r, kFirst, 0));
	CHECK(!s.Receive(r.roster[1], Encode(Message(Kind::Ready, 0)), 1));
	Ready(s);
	CHECK(!s.Receive(r.roster[1], Encode(Message(Kind::Ready, 1)), 1));
	Ready(s);
	CHECK(!s.Receive(r.roster[1], "truncated", 1));
	Ready(s);
	CHECK(s.Error().empty());
	CHECK_EQ(s.Checked(), 0u);
	CHECK(!s.Next(50, f));
	CHECK(!s.Next(49, f));
	CHECK(!s.Error().empty());
}

void FirstFrameAndAuthority()
{
	Session s;
	Ready(s);
	Frame f;
	CHECK(!s.Submit(Batch(0, 1), 0));
	CHECK(s.Next(kStepMs, f));
	CHECK(f.inputs.empty());
	CHECK(s.Record(State(kFirst, 0)));
	CHECK(s.Submit(Batch(0, 1), kStepMs));
	s.Abort("");
	CHECK_EQ(s.Error(), std::string("session aborted"));
	CHECK(!s.Next(2 * kStepMs, f));

	Ready(s);
	auto early = Message(Kind::Input, 1);
	early.input = Batch(1, 1);
	CHECK(!s.Receive(early.roster[1], Encode(early), 10));
	Ready(s);
	auto premature = Message(Kind::State, 1);
	premature.state = State(kFirst, 1);
	CHECK(!s.Receive(premature.roster[1], Encode(premature), 10));
	CHECK(!s.Error().empty());
	Ready(s, 1);
	auto host = Message(Kind::Frame, 0);
	host.frame = {kFirst, {Batch(0, 1)}};
	CHECK(!s.Receive(host.roster[0], Encode(host), 120));
	Ready(s, 1, 3);
	auto fake = Message(Kind::Frame, 2, 3);
	fake.frame.tick = kFirst;
	CHECK(!s.Receive(fake.roster[2], Encode(fake), 120));
	Ready(s, 1);
	host.frame = {kFirst + 1, {}};
	CHECK(!s.Receive(host.roster[0], Encode(host), 120));
}

void ElectionAgreement()
{
	const Room r = Seats(0, 3);
	Session s;
	Frame f;
	auto send = [&](const Packet &p, uint64_t now = 0) { return s.Receive(r.roster[p.seat], Encode(p), now); };
	auto first = Message(Kind::Ready, 1, 3);
	const auto last = Message(Kind::Ready, 2, 3);
	auto vote = Message(Kind::Confirm, 1, 3);
	const auto other = Message(Kind::Confirm, 2, 3);
	CHECK(s.Start(r, kFirst, 0));
	CHECK(!send(vote));
	CHECK(s.Start(r, kFirst, 0));
	first.owner = 1;
	CHECK(!send(first));
	first.owner = r.host;

	// Reliable delivery orders packets from each sender, not across senders.
	CHECK(s.Start(r, kFirst, 0));
	CHECK(send(first));
	CHECK(send(vote));
	CHECK(!s.Next(150, f));
	CHECK(send(last, 200));
	CHECK(!s.Next(500, f));
	CHECK(s.Error().empty());
	CHECK(send(other, 500));
	CHECK(!s.Next(500 + kStepMs - 1, f));
	CHECK(s.Next(500 + kStepMs, f));
	CHECK(!send(other, 700));

	CHECK(s.Start(r, kFirst, 0));
	CHECK(send(first));
	CHECK(send(last));
	vote.coordinator = 1;
	CHECK(!send(vote));
	CHECK(!s.Next(500, f));
	CHECK(!s.Error().empty());

	CHECK(s.Start(r, kFirst, 0));
	CHECK(send(first));
	CHECK(send(vote));
	CHECK(!send(last));
	CHECK(!s.Error().empty());

	CHECK(s.Start(r, kFirst, 0));
	CHECK(send(first));
	CHECK(send(last));
	CHECK(send(other));
	CHECK(!s.Next(12001, f));
	CHECK(!s.Error().empty());
}

void OwnerCannotPublishAfterElection()
{
	Session s;
	Room r = Seats(2, 4);
	r.costs = {500, 30, 0, 30};
	CHECK(s.Start(r, kFirst, 0));
	for (unsigned i : {0u, 1u, 3u}) {
		auto p = Message(Kind::Ready, i, 4);
		for (unsigned j = 0; j < 4; ++j) {
			if (i != j) p.costs[j] = i == 0 || j == 0 ? 500 : 30;
		}
		CHECK(s.Receive(r.roster[i], Encode(p), 0));
	}
	for (unsigned i : {0u, 1u, 3u}) {
		auto p = Message(Kind::Confirm, i, 4);
		p.coordinator = 1;
		CHECK(s.Receive(r.roster[i], Encode(p), 0));
	}
	CHECK_EQ(s.Coordinator(), 1u);
	auto forged = Message(Kind::Frame, r.host, 4);
	forged.frame.tick = kFirst;
	CHECK(!s.Receive(r.roster[r.host], Encode(forged), kStepMs));
	CHECK(!s.Error().empty());
}

void DelayedConfirmation()
{
	const Room r = Seats(1, 3);
	Packet turn = Message(Kind::Frame, 0, 3);
	turn.frame.tick = kFirst;
	Session s;
	Frame f;
	auto prepare = [&] {
		CHECK(s.Start(r, kFirst, 0));
		for (unsigned i : {0u, 2u}) CHECK(s.Receive(r.roster[i], Encode(Message(Kind::Ready, i, 3)), 10));
	};
	prepare();
	CHECK(!s.Receive(r.roster[0], Encode(turn), 120));

	// A frame can overtake a third player's confirmation. Do not execute it until all agree.
	prepare();
	CHECK(s.Receive(r.roster[0], Encode(Message(Kind::Confirm, 0, 3)), 20));
	CHECK(s.Receive(r.roster[0], Encode(turn), 150));
	CHECK(!s.Next(150, f));
	CHECK(s.Error().empty());
	CHECK(s.Receive(r.roster[2], Encode(Message(Kind::Confirm, 2, 3)), 250));
	CHECK(s.Next(250, f));
	CHECK_EQ(f.tick, kFirst);
}

enum class CopyCase { Direct, Substituted, EarlyFrame, BadProof, LateConflict };

void ConfirmDirectInput(CopyCase mode)
{
	std::array<Session, 3> peers;
	const auto r = Seats(0, 3);
	for (unsigned i = 0; i < 3; ++i) CHECK(peers[i].Start(Seats(i, 3), kFirst, 0));
	auto flush = [&](uint64_t now) {
		std::array<std::vector<std::string>, 3> out;
		for (unsigned i = 0; i < 3; ++i) out[i] = peers[i].TakeOutput();
		for (unsigned i = 0; i < 3; ++i) {
			for (const auto &wire : out[i]) {
				for (unsigned j = 0; j < 3; ++j) {
					if (i != j) CHECK(peers[j].Receive(r.roster[i], wire, now));
				}
			}
		}
	};
	flush(5);
	flush(10);
	Frame f;
	CHECK(peers[0].Next(130, f));
	CHECK(peers[0].Record(State(kFirst, 0)));
	flush(135);
	for (unsigned i : {1u, 2u}) {
		CHECK(peers[i].Next(135, f));
		CHECK(peers[i].Record(State(kFirst, i)));
	}
	flush(140);
	CHECK(peers[2].Submit(Batch(2, 1), 145));
	const auto out = peers[2].TakeOutput();
	CHECK_EQ(out.size(), 1u);
	if (out.size() != 1) return;
	Packet direct;
	CHECK(Decode(out.front(), direct));
	CHECK(direct.kind == Kind::Input);
	Session &s = peers[1];
	CHECK(peers[0].Receive(r.roster[2], out.front(), 150));
	CHECK(peers[0].Next(250, f));
	Packet full = Message(Kind::Frame, 0, 3);
	full.frame = f;
	CHECK_EQ(f.inputs.size(), 1u);
	if (f.inputs.empty()) return;
	const bool originalFirst = mode == CopyCase::Direct || mode == CopyCase::Substituted;
	if (originalFirst) CHECK(s.Receive(r.roster[2], out.front(), 150));
	if (mode == CopyCase::Substituted) full.frame.inputs[0].packet += 'x';
	if (mode == CopyCase::BadProof) full.frame.inputs[0].proof[0] ^= 1;
	CHECK(s.Receive(r.roster[0], Encode(full), 255));
	const bool valid = mode != CopyCase::Substituted && mode != CopyCase::BadProof;
	CHECK_EQ(s.Next(255, f), valid);
	CHECK_EQ(s.Error().empty(), valid);
	if (!valid) return;
	CHECK_EQ(f.tick, kFirst + 1);
	CHECK(s.Record(State(f.tick, 1)));
	if (mode == CopyCase::LateConflict) {
		direct.input.packet += 'x';
		CHECK(!s.Receive(r.roster[2], Encode(direct), 390));
		return;
	}
	if (!originalFirst) CHECK(s.Receive(r.roster[2], out.front(), 390));
	CHECK(!s.Receive(r.roster[2], out.front(), 395));
}

void DivergenceAndAbort()
{
	const auto r = Seats(0);
	Session s;
	HostFirst(s);
	auto state = Message(Kind::State, 1);
	state.state = State(kFirst, 1);
	state.state.counters[0] ^= 1;
	state.state.counters[7] ^= 1;
	CHECK_EQ(state.state.Hash(), State(kFirst, 0).Hash());
	CHECK(!s.Receive(r.roster[1], Encode(state), 140));
	CHECK(s.Error().find("slots") != std::string::npos);
	CHECK(s.Error().find("ai") != std::string::npos);
	CHECK(s.StateMismatch());
	CHECK_EQ(s.Checked(), 0u);
	const auto wires = s.TakeOutput();
	CHECK_EQ(wires.size(), 1u);
	if (wires.empty()) return;
	Packet abort;
	CHECK(Decode(wires.front(), abort));
	CHECK(abort.kind == Kind::Abort);
	CHECK_EQ(s.AbortOrigin(), 0u);
	CHECK_EQ(s.AbortSender(), 0u);
	CHECK_EQ(s.AbortTick(), kFirst);
	CHECK_EQ(abort.abort.reason, s.Error());
	CHECK_EQ(abort.abort.tick, kFirst);
	Session guest;
	Ready(guest, 1);
	CHECK(!guest.Receive(r.roster[0], wires.front(), 170));
	guest.Abort("invalid peer message");
	CHECK_EQ(guest.Error(), s.Error());
	CHECK_EQ(guest.AbortOrigin(), 0u);
	CHECK_EQ(guest.AbortSender(), 0u);
	CHECK_EQ(guest.AbortTick(), kFirst);
	CHECK(guest.StateMismatch());
	CHECK(guest.ComparedStates().empty());
	const auto forwarded = guest.TakeOutput();
	CHECK_EQ(forwarded.size(), 1u);
	if (!forwarded.empty()) {
		abort.seat = 1;
		CHECK_EQ(forwarded.front(), Encode(abort));
		CHECK(!s.Receive(r.roster[1], forwarded.front(), 180));
		CHECK(s.TakeOutput().empty());
		CHECK_EQ(s.AbortSender(), 0u);
	}
	HostFirst(s);
	CHECK_EQ(s.AbortOrigin(), kSeats);
	CHECK_EQ(s.AbortSender(), kSeats);
	CHECK_EQ(s.AbortTick(), 0u);
	CHECK(!s.StateMismatch());
	CHECK(s.ComparedStates().empty());
	state.state = State(kFirst, 1);
	++state.state.clock;
	CHECK(!s.Receive(r.roster[1], Encode(state), 140));
	CHECK(s.Error().find("clock") != std::string::npos);
}

void MismatchAfterDeparture()
{
	// Reproduce the reported roster, tick and order of detection. The
	// native counter values were not available in the original reports.
	constexpr unsigned tick = 19121;
	const auto room = Seats(0, 3);
	Session host, guest;
	Ready(host, 0, 3, tick);
	Ready(guest, 2, 3, tick);
	Frame f;
	CHECK(host.Next(kStepMs, f));
	CHECK(host.Record(State(tick, 0)));
	for (const auto &wire : host.TakeOutput()) CHECK(guest.Receive(room.roster[0], wire, kStepMs + 1));
	CHECK(guest.Next(kStepMs + 1, f));
	auto local = State(tick, 2);
	local.counters[0] ^= 1;
	local.counters[1] ^= 1;
	CHECK(!guest.Record(local));
	CHECK(guest.StateMismatch());
	CHECK_EQ(guest.Error(), std::string("state mismatch on tick 19121 in slots, threads (seats 0 and 2)"));
	CHECK_EQ(guest.AbortOrigin(), 2u);
	CHECK_EQ(guest.AbortTick(), tick);
	auto remote = State(tick, 0);
	remote.delay = 0;
	remote.mask = local.mask = 7;
	CHECK_EQ(guest.ComparedStates(), "Seat 0: " + SyncSnapshotLine(remote) + "\r\nSeat 2: " + SyncSnapshotLine(local) + "\r\n");
	const auto abort = guest.TakeOutput();
	CHECK_EQ(abort.size(), 1u);
	if (abort.empty()) return;
	CHECK(!host.Receive(room.roster[2], abort.front(), kStepMs + 2));
	CHECK(host.StateMismatch());
	CHECK_EQ(host.AbortTick(), tick);
	CHECK_EQ(host.Error(), guest.Error());
	CHECK(host.ComparedStates().empty());
	Ready(host);
	host.Abort("state mismatch on tick 19121 in slots, threads (seats 0 and 2)");
	CHECK(!host.StateMismatch());
}

void LastOpponentDesync()
{
	constexpr unsigned defeated = 1u << 1;
	const auto room = Seats(0);
	Session host, guest;
	Ready(host);
	Ready(guest, 1);
	Frame f;
	for (unsigned n = 0; n < 2; ++n) {
		const unsigned now = (n + 1) * kStepMs;
		CHECK(host.Next(now, f));
		CHECK(host.Record(State(kFirst + n, 0), defeated));
		for (const auto &wire : host.TakeOutput()) CHECK(guest.Receive(room.roster[0], wire, now));
		CHECK(guest.Next(now, f));
		auto local = State(kFirst + n, 1);
		if (n) local.counters[0] ^= 1;
		CHECK(guest.Record(local, defeated));
		CHECK_EQ(guest.Removed(), n == 1);
		const auto out = guest.TakeOutput();
		CHECK_EQ(out.size(), 1u);
		for (const auto &wire : out) {
			Packet p;
			CHECK(Decode(wire, p));
			CHECK(p.kind == Kind::State);
			CHECK_EQ(p.defeated, defeated);
			CHECK(guest.Recipients(wire) & 1u);
			CHECK(host.Receive(room.roster[1], wire, now));
		}
	}
	CHECK(guest.Isolated() && guest.Error().empty());
	CHECK(!guest.ComparedStates().empty());
	CHECK(host.ComparedStates().empty());
	CHECK_EQ(host.Desynced(), defeated);
	CHECK(host.WaitingForDeparture() && !host.Removed() && !host.LastPlayer());
	CHECK(!host.Next(3 * kStepMs, f));
	CHECK(host.Observe(1, 0, 3 * kStepMs));
	CHECK(!host.LastPlayer());
	CHECK(host.Observe(1, 0, 3 * kStepMs + 1000));
	CHECK(host.LastPlayer() && host.Error().empty() && host.TakeOutput().empty());
}

bool RemoteState(Session &s, unsigned count, unsigned seat, const SyncSnapshot &state, unsigned defeated, unsigned now)
{
	auto p = Message(Kind::State, seat, count);
	p.state = state;
	p.defeated = defeated;
	return s.Receive(p.roster[seat], Encode(p), now);
}

void ReportedDuel(const SyncSnapshot &before, const SyncSnapshot (&after)[2])
{
	const auto tick = static_cast<unsigned>(after[0].tick);
	for (unsigned local : {0u, 1u}) {
		for (bool split : {false, true}) {
			Session s;
			Ready(s, local, 2, before.tick);
			telemetry::Clear();
			telemetry::Begin(telemetry::Mode::Ranked, local ? telemetry::Role::Guest : telemetry::Role::Host);
			for (unsigned n : {0u, 1u}) {
				const unsigned now = (n + 1) * kStepMs;
				if (local) {
					auto turn = Message(Kind::Frame, 0, 2);
					turn.frame.tick = before.tick + n;
					CHECK(s.Receive(turn.roster[0], Encode(turn), now));
				}
				Frame frame;
				CHECK(s.Next(now, frame));
				CHECK_EQ(frame.tick, before.tick + n);
				const auto &mine = n ? after[local] : before;
				const auto &other = n && split ? after[1 - local] : mine;
				CHECK(s.Record(mine));
				s.TakeOutput();
				CHECK_EQ(RemoteState(s, 2, 1 - local, other, 0, now + 1), !(split && n));
				CHECK_EQ(s.StateMismatch(), split && n);
			}
			if (split) {
				CHECK_EQ(s.AbortTick(), tick);
				CHECK(s.Error().find("state mismatch on tick " + std::to_string(tick) + " in slots, threads (seats ") == 0);
				telemetry::Failure(s.AbortTick(), 0, {before, after[local]}, false);
			} else CHECK_EQ(s.Checked(), 2u);
			telemetry::End();
			telemetry::Report r;
			CHECK_EQ(telemetry::TakeForTest(r), telemetry::enabled.load());
			if (telemetry::enabled) {
				CHECK_EQ((r.flags & telemetry::Desync) != 0, split);
				CHECK_EQ(r.tick, split ? tick : 0u);
			}
		}
	}
}

// A changed coordinate or timer continues through all later events of its own
// counter. The counts below come from the two peers' movement logs.
struct FormationStep {
	unsigned unit, x, y, due, otherX, otherY, otherDue, laterMoves, laterTimers;
};

void CheckFormationSteps(const SyncSnapshot (&after)[2], const std::vector<FormationStep> &steps)
{
	const auto rotate = [](unsigned value, unsigned n) {
		return (value << (n % 32)) | (value >> ((32 - n % 32) % 32));
	};
	auto result = after[0];
	for (const auto &s : steps) {
		CHECK(s.unit != 0);
		const unsigned xy = rotate(s.x ^ s.otherX, 2) ^ rotate(s.y ^ s.otherY, 1);
		result.counters[0] ^= rotate(xy, 3 * s.laterMoves);
		result.counters[1] ^= rotate(s.due ^ s.otherDue, s.laterTimers);
	}
	CHECK(SyncSnapshotDiff(result, after[1]).empty());
	CHECK_EQ(SyncSnapshotDiff(after[0], after[1]), std::string("slots, threads"));
}

void ReportedFormations()
{
	constexpr SyncSnapshot before13982{13981, {0xda7aac2e, 0xe554d360, 0, 0, 0, 0xdd4f4f82, 0x0529836d, 0}, 120, 0, 3, 1400, 2352571};
	constexpr SyncSnapshot after13982[] = {
		{13982, {0x18fd2d6a, 0x7365f006, 0, 0, 0, 0x753d370b, 0x5216698c, 0}, 120, 0, 3, 1400, 2352739},
		{13982, {0xf5dd2ddc, 0x7365754c, 0, 0, 0, 0x753d370b, 0x5216698c, 0}, 120, 0, 3, 1400, 2352739},
	};
	CheckFormationSteps(after13982, {
		{15552, 2340, 3497, 2353197, 2350, 3513, 2353261, 38, 329},
		{17561, 2389, 3472, 2353278, 2400, 3489, 2353356, 32, 323},
		{15163, 2365, 3492, 2353224, 2370, 3511, 2353298, 29, 320},
	});
	ReportedDuel(before13982, after13982);
	constexpr SyncSnapshot before11488{11487, {0x4cae34b6, 0x1b877cd4, 0, 0, 0, 0x261a6fe8, 0x3b11c9ee, 0}, 120, 0, 3, 1400, 1932554};
	constexpr SyncSnapshot after11488[] = {
		{11488, {0x377522ab, 0x94a5ce26, 0, 0, 0, 0x9869b6a3, 0xf08c1b59, 0}, 120, 0, 3, 1400, 1932722},
		{11488, {0x3775c2ab, 0xb4a5ce23, 0, 0, 0, 0x9869b6a3, 0xf08c1b59, 0}, 120, 0, 3, 1400, 1932722},
	};
	CheckFormationSteps(after11488, {{22039, 4680, 13448, 1932975, 4688, 13440, 1932934, 3, 29}});
	ReportedDuel(before11488, after11488);
}

void ReportedSplit8069(bool replaySplit, bool brokenLink)
{
	// Eight unique reports in arrival order. Discarding duplicate replies leaves three branches (1, 4, 3).
	constexpr unsigned branch[kSeats] = {0, 1, 2, 1, 2, 1, 2, 1};
	constexpr unsigned delay[2][kSeats] = {{4, 4, 6, 5, 5, 4, 3, 8}, {5, 5, 6, 5, 5, 4, 5, 4}};
	constexpr SyncSnapshot before{8068, {0x1a8d054f, 0x06d660df, 0, 0, 0, 0xe7411520, 0x81119cc4, 0}, 120, 0, 0xff, 1400, 1344682};
	constexpr SyncSnapshot after[] = {
		{8069, {0x5c968415, 0x3dc400d9, 0, 0, 0, 0x9d045d80, 0x05db9cd0, 0}, 120, 0, 0xff, 1400, 1344850},
		{8069, {0x5c830415, 0x098400d9, 0, 0, 0, 0x9d045d80, 0x05db9cd0, 0}, 120, 0, 0xff, 1400, 1344850},
		{8069, {0x451d05f6, 0x9e249b49, 0, 0, 0, 0x9d045d80, 0x05db9cd0, 0}, 120, 0, 0xff, 1400, 1344850},
	};
	for (unsigned local = 0; local < kSeats; ++local) {
		Session s;
		Ready(s, local, kSeats, 8068);
		telemetry::Begin(telemetry::Mode::Casual, telemetry::Role::Guest);
		const bool missing = brokenLink && (local == 1 || local == 7);
		for (unsigned n = 0; n < 2; ++n) {
			const unsigned now = (n + 1) * kStepMs;
			const bool split = n && replaySplit;
			const auto snapshot = [&](unsigned seat) {
				auto state = n ? after[split ? branch[seat] : 0] : before;
				state.delay = delay[n][seat];
				return state;
			};
			if (local) {
				auto turn = Message(Kind::Frame, 0, kSeats);
				turn.frame.tick = 8068 + n;
				CHECK(s.Receive(turn.roster[0], Encode(turn), now));
			}
			Frame frame;
			CHECK(s.Next(now, frame));
			CHECK_EQ(frame.tick, 8068 + n);
			CHECK(s.Record(snapshot(local)));
			s.TakeOutput();
			// Some matching votes arrive first. On the second route drop only direct copies between guests 1 and 7.
			constexpr unsigned offsets[] = {2, 4, 6, 1, 3, 5, 7};
			unsigned received = 1;
			for (unsigned hop = 1; hop < kSeats; ++hop) {
				const unsigned seat = (local + (brokenLink ? kSeats - hop : offsets[hop - 1])) % kSeats;
				if (missing && (seat == 1 || seat == 7)) continue;
				const bool mismatch = split && branch[local] != branch[seat];
				++received;
				CHECK_EQ(RemoteState(s, kSeats, seat, snapshot(seat), 0, now + hop), !mismatch);
				if (mismatch) break;
			}
			CHECK_EQ(s.Checked(), missing ? 0u : (split ? 1u : n + 1));
			CHECK_EQ(s.StateMismatch(), split);
			CHECK_EQ(s.Desynced(), 0u);
			const auto wires = s.TakeOutput();
			if (!split) {
				CHECK(s.Error().empty() && wires.empty());
				continue;
			}
			CHECK_EQ(s.AbortTick(), 8069u);
			telemetry::Failure(s.AbortTick(), 0, {before, snapshot(local)}, false);
			telemetry::Stopped({1, s.AbortTick()}, s.ComparedPair());
			telemetry::End();
			telemetry::Report observation;
			CHECK_EQ(telemetry::TakeForTest(observation), telemetry::enabled.load());
			if (telemetry::enabled) {
				CHECK_EQ(observation.tick, 8069u);
				CHECK(observation.diag.hasPair);
				CHECK(!SyncSnapshotDiff(observation.diag.compared[0], observation.diag.compared[1]).empty());
				CHECK_EQ(observation.samples, 2u);
				CHECK_EQ(observation.trail[0].counters[0], snapshot(local).counters[0]);
			}
			const auto &evidence = s.ComparedStates();
			unsigned lines = 0;
			for (char ch : evidence) if (ch == '\n') ++lines;
			CHECK_EQ(lines, received);
			CHECK_EQ(s.AbortOrigin(), local);
			CHECK(s.Error().find("state mismatch on tick 8069 in slots, threads (seats ") == 0);
			CHECK_EQ(wires.size(), 1u);
			if (wires.empty()) return;
			Packet abort;
			CHECK(Decode(wires.front(), abort));
			CHECK(abort.kind == Kind::Abort);
			CHECK_EQ(abort.abort.tick, 8069u);
			CHECK_EQ(abort.abort.reason, s.Error());
			CHECK(!s.Next(3 * kStepMs, frame));
		}
	}
}

void GuestStateRetirement()
{
	constexpr unsigned capacity = kWindow + kInputCredit, lost = 1u << 2;
	constexpr unsigned boundary = kFirst + 2, next = boundary + capacity;
	const auto fill = [=](Session &guest, unsigned hostSamples) {
		Ready(guest, 1, 4);
		auto turn = Message(Kind::Frame, 0, 4);
		for (unsigned tick = kFirst; tick < next; ++tick) {
			turn.frame.tick = tick;
			CHECK(guest.Receive(turn.roster[0], Encode(turn), tick));
			if (tick < kFirst + hostSamples) CHECK(RemoteState(guest, 4, 0, State(tick, 0), lost, tick));
			Frame f;
			CHECK(guest.Next(tick, f));
			if (!guest.Record(State(tick, 1), lost)) return tick;
		}
		return next;
	};
	Session guest;
	// Frames alone, or a coordinator still inside the exclusion window, cannot retire a sample.
	for (unsigned samples : {0u, kWindow}) {
		CHECK_EQ(fill(guest, samples), kFirst + capacity);
		CHECK_EQ(guest.Error(), std::string("unconfirmed states"));
	}
	CHECK_EQ(fill(guest, capacity + 2), next);
	CHECK_EQ(guest.Checked(), 0u);
	auto gap = guest;
	CHECK(!RemoteState(gap, 4, 2, State(kFirst + 1, 2), lost, next));
	CHECK_EQ(gap.Error(), std::string("state sequence"));
	CHECK(RemoteState(guest, 4, 2, State(kFirst, 2), lost, next));
	auto replay = guest;
	CHECK(!RemoteState(replay, 4, 2, State(kFirst, 2), lost, next));
	CHECK_EQ(replay.Error(), std::string("state sequence"));

	// Seat 2 disagrees on the oldest retained tick. Seat 3 still owes its previous defeat vote.
	CHECK(RemoteState(guest, 4, 2, State(boundary - 1, 2), lost, next));
	auto split = State(boundary, 2);
	++split.clock;
	CHECK(RemoteState(guest, 4, 2, split, lost, next));
	CHECK_EQ(guest.Desynced(), 0u);
	auto full = guest;
	CHECK(!RemoteState(full, 4, 0, State(next, 0), lost, next));
	CHECK_EQ(full.Error(), std::string("unconfirmed states"));
	CHECK(RemoteState(guest, 4, 3, State(kFirst, 3), lost, next));
	for (unsigned previous : {0u, lost}) {
		auto vote = guest;
		CHECK(RemoteState(vote, 4, 3, State(boundary - 1, 3), previous, next));
		CHECK_EQ(RemoteState(vote, 4, 3, State(boundary, 3), lost, next), previous == lost);
		CHECK_EQ(vote.Desynced(), previous);
		CHECK_EQ(vote.StateMismatch(), previous == 0);
		CHECK_EQ(previous ? vote.DesyncTick() : vote.AbortTick(), boundary);
	}
}

void RemoteSplitBeforeRecord()
{
	// Reported mask and counters. The missing third report is modelled
	// here as agreeing with the host, with a prior unanimous defeat.
	constexpr unsigned first = 19120;
	constexpr unsigned defeated = 1u << 2;
	Session guest;
	Ready(guest, 1, 3, first);
	// Both remote turns overtake our simulation, including our vote on the
	// preceding defeat. Each sender's messages are still in FIFO order.
	for (unsigned n = 0; n < 2; ++n) {
		const unsigned now = (n + 1) * kStepMs;
		auto turn = Message(Kind::Frame, 0, 3);
		turn.frame.tick = first + n;
		CHECK(guest.Receive(turn.roster[0], Encode(turn), now));
		CHECK(RemoteState(guest, 3, 0, State(first + n, 0), defeated, now));
		auto remote = State(first + n, 2);
		if (n) {
			remote.counters[0] ^= 1;
			remote.counters[1] ^= 1;
		}
		CHECK(RemoteState(guest, 3, 2, remote, defeated, now));
	}
	Frame f;
	for (unsigned n = 0; n < 2; ++n) {
		CHECK_EQ(guest.Checked(), n);
		CHECK(guest.Next(2 * kStepMs, f));
		CHECK_EQ(guest.Desynced(), 0u);
		CHECK(guest.Record(State(first + n, 1), defeated));
	}
	CHECK_EQ(guest.Desynced(), defeated);
	CHECK_EQ(guest.DesyncTick(), 19121u);
	CHECK(guest.WaitingForDeparture() && !guest.Removed() && guest.Error().empty());
}

void LateDefeatVote(bool lost)
{
	const unsigned defeated = lost ? 1u << 1 : 0;
	Session host;
	Ready(host, 0, 3);
	Frame f;
	CHECK(host.Next(kStepMs, f));
	CHECK(host.Record(State(kFirst, 0), defeated));
	CHECK(RemoteState(host, 3, 1, State(kFirst, 1), defeated, kStepMs));
	CHECK(host.Next(2 * kStepMs, f));
	CHECK(host.Record(State(kFirst + 1, 0), defeated));
	auto split = State(kFirst + 1, 1);
	split.counters[0] ^= 1;
	CHECK_EQ(RemoteState(host, 3, 1, split, defeated, 2 * kStepMs), lost);
	CHECK_EQ(host.Checked(), 0u);
	CHECK_EQ(host.Desynced(), 0u);
	if (!lost) {
		CHECK(host.StateMismatch());
		CHECK_EQ(host.AbortTick(), kFirst + 1);
		return;
	}
	CHECK(!host.Next(3 * kStepMs, f));
	CHECK(RemoteState(host, 3, 2, State(kFirst, 2), defeated, 3 * kStepMs));
	CHECK_EQ(host.Checked(), 1u);
	CHECK(!host.Next(3 * kStepMs, f));
	CHECK_EQ(host.Desynced(), 0u);
	CHECK(RemoteState(host, 3, 2, State(kFirst + 1, 2), defeated, 3 * kStepMs));
	CHECK_EQ(host.Desynced(), defeated);
	CHECK_EQ(host.DesyncTick(), kFirst + 1);
	CHECK(host.WaitingForDeparture() && !host.Removed() && host.Error().empty());
}

void RejectSplit(const std::vector<unsigned> &previous, const std::vector<unsigned> &current, unsigned divergent)
{
	const auto count = static_cast<unsigned>(current.size());
	Session host;
	Ready(host, 0, count);
	unsigned tick = kFirst;
	const auto play = [&](const std::vector<unsigned> &votes, unsigned different) {
		Frame f;
		const unsigned now = (tick - kFirst + 1) * kStepMs;
		CHECK(host.Next(now, f));
		for (unsigned i = 0; i < count; ++i) {
			auto state = State(tick, i);
			if (different & (1u << i)) state.counters[0] ^= 1;
			const bool ok = i ? RemoteState(host, count, i, state, votes[i], now) : host.Record(state, votes[i]);
			CHECK_EQ(ok, !different || i + 1 < count);
			CHECK_EQ(host.Desynced(), 0u);
		}
	};
	if (!previous.empty()) {
		play(previous, 0);
		++tick;
	}
	play(current, divergent);
	CHECK(host.StateMismatch() && !host.Removed());
	CHECK_EQ(host.AbortTick(), tick);
}

void UnsafeDefeatSplits()
{
	constexpr unsigned lost = 1u << 2;
	RejectSplit({}, {lost, lost, lost}, lost);
	RejectSplit({lost, 0, lost}, {lost, lost, lost}, lost);
	RejectSplit({lost, lost, lost}, {lost, 0, lost}, lost);
	// A defeated peer agrees with the other live player against the host.
	RejectSplit({2, 2, 2}, {2, 2, 2}, 1);
	// Two defeated peers disagree with both survivors, or nobody is live.
	const std::vector<unsigned> tied(4, 0b1010);
	RejectSplit(tied, tied, 0b1010);
	RejectSplit({3, 3}, {3, 3}, 2);
}

void RelayedAbort()
{
	const auto r = Seats(0, 3);
	Session origin, relay, receiver;
	CHECK(origin.Start(Seats(2, 3), kFirst, 0));
	CHECK(relay.Start(Seats(1, 3), kFirst, 0));
	CHECK(receiver.Start(r, kFirst, 0));
	const auto ready = origin.TakeOutput();
	CHECK_EQ(ready.size(), 1u);
	if (ready.empty()) return;
	CHECK(relay.Receive(r.roster[2], ready.front(), 1));
	CHECK(receiver.Receive(r.roster[2], ready.front(), 1));
	origin.Abort("cannot submit input");
	const auto direct = origin.TakeOutput();
	CHECK_EQ(direct.size(), 1u);
	if (direct.empty()) return;
	CHECK(!relay.Receive(r.roster[2], direct.front(), 2));
	const auto messages = relay.TakeOutput();
	CHECK_EQ(messages.size(), 1u);
	if (messages.empty()) return;
	Packet p;
	CHECK(Decode(messages.front(), p));
	CHECK_EQ(p.seat, 1u);
	CHECK_EQ(p.abort.origin, 2u);
	CHECK_EQ(p.abort.tick, kFirst);
	CHECK_EQ(p.abort.reason, origin.Error());
	// No relay may attribute the cancellation to us, change the text or
	// change the turn, even when it is a member of this same match.
	auto forged = p;
	forged.abort.origin = 0;
	CHECK(receiver.Receive(r.roster[1], Encode(forged), 3));
	forged = p;
	forged.abort.reason = "turn timeout";
	CHECK(receiver.Receive(r.roster[1], Encode(forged), 4));
	forged = p;
	++forged.abort.tick;
	CHECK(receiver.Receive(r.roster[1], Encode(forged), 5));
	forged = p;
	forged.abort.proof = {};
	CHECK(receiver.Receive(r.roster[1], Encode(forged), 6));
	CHECK(receiver.Error().empty());
	// The relay beats the original notice and a local timeout.
	CHECK(!receiver.Receive(r.roster[1], messages.front(), 12001));
	CHECK(!receiver.Receive(r.roster[2], direct.front(), 12002));
	receiver.Abort("turn timeout");
	CHECK_EQ(receiver.Error(), origin.Error());
	CHECK(!receiver.StateMismatch());
	CHECK_EQ(receiver.AbortOrigin(), 2u);
	CHECK_EQ(receiver.AbortSender(), 1u);
	CHECK_EQ(receiver.AbortTick(), kFirst);
	CHECK_EQ(receiver.TakeOutput().size(), 1u);
	Ready(receiver);
	receiver.Abort("invalid\nmessage");
	CHECK_EQ(receiver.Error(), std::string("session aborted"));
}

void SparseRoom()
{
	Room r;
	r.host = r.local = 7;
	r.lobby = 8;
	r.match = 9;
	r.roster[7] = 100;
	r.roster[2] = 101;
	Session host, guest;
	CHECK(host.Start(r, kFirst, 0));
	r.local = 2;
	CHECK(guest.Start(r, kFirst, 0));
	for (const auto &wire : host.TakeOutput()) CHECK(guest.Receive(100, wire, 10));
	for (const auto &wire : guest.TakeOutput()) CHECK(host.Receive(101, wire, 10));
	for (const auto &wire : host.TakeOutput()) CHECK(guest.Receive(100, wire, 20));
	CHECK_EQ(host.Coordinator(), 7u);
	CHECK_EQ(guest.Coordinator(), 7u);
	Frame frame;
	CHECK(host.Next(10 + kStepMs, frame));
	CHECK(host.Record(State(kFirst, 7)));
	for (const auto &wire : host.TakeOutput()) CHECK(guest.Receive(100, wire, 20 + kStepMs));
	CHECK(guest.Next(20 + kStepMs, frame));
	CHECK(guest.Record(State(kFirst, 2)));
	for (const auto &wire : guest.TakeOutput()) CHECK(host.Receive(101, wire, 30 + kStepMs));
	CHECK_EQ(host.Checked(), 1u);
	CHECK_EQ(guest.Checked(), 1u);
	r.roster[2] = r.roster[7];
	CHECK(!guest.Start(r, kFirst, 0));
	r.roster[7] = 0;
	CHECK(!guest.Start(r, kFirst, 0));
}

void MissingMessagesAndBounds()
{
	Session s;
	Frame f;
	Ready(s, 1);
	CHECK(!s.Next(12001, f));
	CHECK(s.Error().empty() && !s.Removed());
	CHECK(!s.Next(2 * kWindow * kStepMs + 1, f));
	CHECK(s.Error().empty() && s.Removed());
	CHECK(s.TakeOutput().empty());
	HostFirst(s);
	for (unsigned i = 1; i <= kWindow; ++i) CHECK(s.Submit(Batch(0, i), kStepMs));
	CHECK(!s.Submit(Batch(0, kWindow + 1), kStepMs));
	CHECK(!s.Error().empty());
	HostFirst(s);
	for (unsigned i = 1; i <= kWindow; ++i) {
		CHECK(s.Next((i + 1) * kStepMs, f));
		CHECK(s.Record(State(kFirst + i, 0)));
		const auto out = s.TakeOutput();
		CHECK_EQ(s.Mask(), i == kWindow ? 1u : 3u);
		CHECK_EQ(out.size(), i == kWindow ? 3u : 2u);
		if (i == kWindow && !out.empty()) {
			Packet p;
			CHECK(Decode(out.front(), p));
			CHECK(p.kind == Kind::Exclude);
			CHECK_EQ(s.Recipients(out.front()), 3u);
			CHECK_EQ(s.Recipients(out.back()), 1u);
		}
	}
	CHECK(s.Error().empty());
	CHECK_EQ(s.Checked(), kWindow + 1);
	CHECK(s.Observe(1, 0, (kWindow + 2) * kStepMs));
	CHECK(!s.LastPlayer());
	CHECK(s.Next((kWindow + 2) * kStepMs, f));
	Ready(s);
	CHECK(s.Next(120, f));
	CHECK(!s.Next(240, f));
	CHECK(!s.Error().empty());
}
}

int main(int argc, char **argv)
{
	const bool reverse = argc == 2 && std::string(argv[1]) == "--reverse";
	std::vector<std::string> reference;
	for (bool sharing : {reverse, !reverse}) {
		frames.clear();
		telemetry::Configure(sharing);
		auto start = std::chrono::steady_clock::now();
		AllToAll(2, 1, 15, 0, 0);
		AllToAll(2, 1, 250, 0, 0);
		AllToAll(4, 3, 15, 2, 2);
		AllToAll(4, 3, 250, 0, 0);
		AllToAll(4, 0, 250, 0, 1);
		AllToAll(8, 0, 250, 0, 1);
		AllToAll(8, 7, 250, 7, 0);
		auto us = std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - start);
		std::printf("AllToAll enabled=%d us=%lld items=%u\n", sharing, static_cast<long long>(us.count()), static_cast<unsigned>(frames.size()));
		if (reference.empty()) reference = frames;
		else CHECK(reference == frames);
	}
	telemetry::Configure(false);
	HandshakeAndScope();
	FirstFrameAndAuthority();
	ElectionAgreement();
	OwnerCannotPublishAfterElection();
	DelayedConfirmation();
	for (const auto mode : {CopyCase::Direct, CopyCase::Substituted, CopyCase::EarlyFrame,
		CopyCase::BadProof, CopyCase::LateConflict}) ConfirmDirectInput(mode);
	DivergenceAndAbort();
	MismatchAfterDeparture();
	LastOpponentDesync();
	for (bool sharing : {false, true}) {
		telemetry::Configure(sharing);
		telemetry::Clear();
		RecoveryBoundary();
		EightSeatExclusion();
		ReportedFormations();
		for (bool brokenLink : {false, true}) {
			ReportedSplit8069(false, brokenLink);
			ReportedSplit8069(true, brokenLink);
		}
	}
	telemetry::Configure(false);
	GuestStateRetirement();
	RemoteSplitBeforeRecord();
	LateDefeatVote(false);
	LateDefeatVote(true);
	UnsafeDefeatSplits();
	RelayedAbort();
	SparseRoom();
	MissingMessagesAndBounds();
	return test::Summary("turnsession");
}
