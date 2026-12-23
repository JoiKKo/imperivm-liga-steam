// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Imperivm Resurrected contributors
// Part of Imperivm Liga Steam. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#include "check.h"
#include "net/transportstart.h"
#include "net/turnrejoin.h"
#include "net/turnreload.h"
#include "net/turnscope.h"

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace {
using namespace turns;

ReturnRoster Original()
{
	return {42, 456789, {100, 101, 102, 103, 104}};
}

void ReloadInterruption()
{
	CHECK(CanCancelReturn(true, false, false));
	CHECK(!CanCancelReturn(true, true, false));
	CHECK(CanCancelReturn(false, true, false));
	CHECK(!CanCancelReturn(true, true, true));
	CHECK(!CanCancelReturn(false, false, true));
	OnlineRoom room;
	room.id = 42;
	room.info.playing = room.info.coordinatedTurns = true;
	room.info.startedMs = 456789;
	room.members.resize(2);
	room.members[0].id = 101;
	room.members[0].me = true;
	room.members[1].id = room.info.owner = 102;
	room.members[1].owner = true;
	ReloadHostWatch watch;
	CHECK(!watch.Lost(room, 100, 0));
	CHECK(!watch.Lost(room, 100, 2999));
	CHECK(watch.Lost(room, 100, 3000));
	// A temporary absence, transfer with the sender still present, or
	// incomplete membership update must restart the grace period.
	room.members.emplace_back().id = 100;
	CHECK(!watch.Lost(room, 100, 3100));
	room.members.pop_back();
	CHECK(!watch.Lost(room, 100, 3200));
	room.info.owner = 100;
	CHECK(!watch.Lost(room, 100, 6200));
	room.info.owner = 102;
	CHECK(!watch.Lost(room, 100, 6300));
	room.members.front().me = false;
	CHECK(!watch.Lost(room, 100, 9300));
	room.members.front().me = true;
	CHECK(!watch.Lost(room, 100, 9400));
	room.info.coordinatedTurns = false;
	CHECK(!watch.Lost(room, 100, 12400));
	room.info.coordinatedTurns = true;
	CHECK(!watch.Lost(room, 100, 12500));
	++room.info.startedMs;
	CHECK(!watch.Lost(room, 100, 15500));
	CHECK(!watch.Lost(room, 103, 18500));
	CHECK(watch.Lost(room, 103, 21500));
}

void Admission()
{
	auto roster = Original();
	CHECK_EQ(ReturnRoster{}.Absent(0), 0u);
	CHECK_EQ(roster.Absent(31), 0u);
	CHECK_EQ(roster.Absent(27), 4u);
	CHECK_EQ(roster.Absent(19) & ~roster.Absent(27), 8u);
	CHECK_EQ(roster.Absent(17) & ~roster.Absent(19), 2u);
	CHECK_EQ(roster.Absent(17) & ~roster.Absent(27), 10u);
	CHECK_EQ(roster.Absent(1), 30u);
	CHECK(roster.Check(102, 2, 31, false, false) == ReturnStatus::Wait);
	CHECK(roster.Check(102, 2, 27, true, false) == ReturnStatus::Wait);
	CHECK(roster.Check(102, 2, 27, false, false) == ReturnStatus::Allow);
	CHECK(roster.Check(102, -1, 27, false, false) == ReturnStatus::UnknownSeat);
	CHECK(roster.Check(102, 8, 27, false, false) == ReturnStatus::UnknownSeat);
	CHECK(roster.Check(0, 5, 27, false, false) == ReturnStatus::UnknownSeat);
	CHECK(roster.Check(999, 2, 27, false, false) == ReturnStatus::UnknownSeat);
	CHECK(roster.Check(101, 2, 27, false, false) == ReturnStatus::UnknownSeat);
	CHECK(roster.Check(102, 2, 1, false, false) == ReturnStatus::Ended);
	CHECK(roster.Check(102, 2, 27, false, true) == ReturnStatus::Ended);
	roster.excluded = 4;
	CHECK(roster.Check(102, 2, 27, false, false) == ReturnStatus::Excluded);
	unsigned present = 31;
	CHECK(PlayingMembers(present, 0, 1, 27, 4));
	CHECK_EQ(present, 31u);
	CHECK(!PlayingMembers(present, 2, 1, 27, 0));
	present = 5;
	CHECK(!PlayingMembers(present, 0, 0, 1, 0));
}

void Restore(unsigned active, unsigned host, unsigned returning, unsigned excluded)
{
	auto roster = Original();
	roster.excluded = excluded;
	const auto id = roster.players[returning];
	CHECK(roster.Check(id, returning, active, false, false) == ReturnStatus::Allow);
	const unsigned restored = transportstart::ReloadMask(active, host, returning);
	CHECK_EQ(restored, active | (1u << returning));
	CHECK_EQ(roster.Absent(restored), roster.Absent(active) & ~(1u << returning));
	CHECK_EQ(roster.Absent(restored) & excluded, excluded);
	std::vector<SeatMember> members;
	std::array<uint32_t, kSeats> addresses{};
	OnlineRoom lobby;
	lobby.id = roster.lobby;
	lobby.owner = true;
	lobby.info.owner = roster.players[host];
	lobby.info.playing = lobby.info.coordinatedTurns = true;
	lobby.info.startedMs = roster.match;
	Room room;
	room.lobby = roster.lobby;
	room.match = roster.match;
	room.local = room.host = host;
	room.roster = roster.players;
	for (int i = 4; i >= 0; --i) {
		addresses[i] = 0x7f4d0001u + i;
		if (!(restored & (1u << i))) continue;
		members.push_back({roster.players[i], {}, i + 1});
		OnlineMember m;
		m.id = roster.players[i];
		m.owner = m.me = static_cast<unsigned>(i) == host;
		lobby.members.push_back(m);
	}
	unsigned present, owner;
	CHECK(Membership(lobby, room, roster.players[host], present, owner));
	CHECK_EQ(present, restored);
	CHECK(PlayingMembers(present, owner, host, active, excluded));
	CHECK_EQ(present, active);
	const auto peers = transportstart::ReloadPeers(active, host, returning, addresses.data(), members, roster.players[host], id);
	CHECK_EQ(peers.size() + 1, members.size());
	std::array<uint8_t, 0x404> transport{};
	std::array<uint8_t, 0x109> gate{};
	gate[0x108] = static_cast<uint8_t>(31 & ~(1u << host));
	transportstart::RestrictPeers(transport.data(), gate.data(), restored);
	CHECK_EQ(gate[0x108], restored & ~(1u << host));
	CHECK_EQ(transport[0x400], gate[0x108]);
	transportstart::RestrictPeers(transport.data(), gate.data(), 0);
	CHECK_EQ(gate[0x108], 0);
	CHECK_EQ(transport[0x400], 0);

	std::string raw = "settings";
	const size_t offset = raw.size();
	ReturnRoster copy;
	CHECK(ReadReturnRoster(raw, offset, restored, copy));
	CHECK_EQ(copy.generation, 0u);
	++roster.generation;
	raw.append(reinterpret_cast<const char *>(&roster), sizeof roster);
	CHECK(ReadReturnRoster(raw, offset, restored, copy));
	CHECK_EQ(copy.SessionId(), roster.SessionId());
	CHECK(copy.SessionId() != room.match);
	CHECK(copy.players == roster.players);
	CHECK(copy.excluded == excluded);
	CHECK(copy.Follows(Original(), excluded));
	CHECK(!copy.Follows(roster, excluded));
	auto wrong = Original();
	wrong.players[returning] = 999;
	CHECK(!copy.Follows(wrong, excluded));
	CHECK(!copy.Follows(Original(), excluded | (1u << returning)));
	CHECK(!ReadReturnRoster(raw, offset + 1, restored, copy));
	CHECK(!ReadReturnRoster(raw, offset - 1, restored, copy));
	CHECK(!ReadReturnRoster(raw, raw.size() + 1, restored, copy));
	roster.excluded |= 1u << returning;
	CHECK(!roster.Valid(restored));
}

void NewStream()
{
	auto original = Original();
	Room room;
	room.lobby = original.lobby;
	room.local = room.host = 0;
	room.roster = original.players;
	std::string old;
	for (unsigned generation = 0; generation < 3; ++generation) {
		original.generation = generation;
		room.match = original.SessionId();
		std::array<Session, 5> peers;
		for (unsigned i = 0; i < peers.size(); ++i) {
			room.local = i;
			CHECK(peers[i].Start(room, 20, 0));
		}
		if (!old.empty()) {
			CHECK(peers[1].Receive(original.players[0], old, 0));
			CHECK(peers[1].Error().empty());
		}
		auto deliver = [&](unsigned from, uint64_t now) {
			for (const auto &wire : peers[from].TakeOutput()) {
				for (unsigned to = 0; to < peers.size(); ++to)
					if (from != to && (peers[from].Recipients(wire) & (1u << to)))
						CHECK(peers[to].Receive(room.roster[from], wire, now));
			}
		};
		for (unsigned pass = 0; pass < 2; ++pass)
			for (unsigned i = 0; i < peers.size(); ++i) deliver(i, 0);
		for (unsigned tick = 20; tick <= 118; ++tick) {
			const uint64_t now = (tick - 19) * kStepMs;
			if (tick == 98) {
				CHECK(peers[4].Submit({4, 0, 1, "order"}, now));
				deliver(4, now);
			}
			for (unsigned i = 0; i < peers.size(); ++i) {
				Frame frame;
				if (!peers[i].Next(now, frame)) {
					Check(false, "Missing frame after rejoin " + peers[i].Error());
					return;
				}
				CHECK_EQ(frame.tick, tick);
				CHECK_EQ(frame.inputs.size(), tick == 98 ? 1u : 0u);
				SyncSnapshot state;
				state.tick = tick;
				state.clock = tick * kStepMs;
				CHECK(peers[i].Record(state));
				deliver(i, now);
			}
		}
		for (const auto &peer : peers) CHECK_EQ(peer.Checked(), 99u);
		// Seat 4 leaves at tick 119. The room goes from five players to four
		// before Steam readmits the guest and the host orders a shared reload.
		uint64_t now = 99 * kStepMs;
		for (unsigned i = 0; i < 4; ++i) CHECK(peers[i].Observe(15, 0, now));
		CHECK_EQ(original.Absent(peers[0].Destinations()), 0u);
		now += 1000;
		for (unsigned i = 0; i < 4; ++i) {
			CHECK(peers[i].Observe(15, 0, now));
			deliver(i, now);
		}
		CHECK(original.Check(104, 4, peers[0].Mask(), peers[0].Migrating(), false) == ReturnStatus::Wait);
		CHECK_EQ(original.Absent(peers[0].Destinations()), 16u);
		for (unsigned pass = 0; pass < 2; ++pass) {
			for (unsigned i = 0; i < 4; ++i) {
				Frame frame;
				CHECK(!peers[i].Next(now, frame));
				deliver(i, now);
			}
		}
		CHECK(original.Check(104, 4, peers[0].Mask(), peers[0].Migrating(), false) == ReturnStatus::Allow);
		CHECK_EQ(original.Absent(peers[0].Destinations()), 16u);
		CHECK(peers[0].Submit({0, 0, 1, "#RJ:4"}, now));
		deliver(0, now);
		now += kStepMs;
		for (unsigned i = 0; i < 4; ++i) {
			unsigned present = 31;
			CHECK(PlayingMembers(present, 0, i, peers[i].Mask(), peers[i].Excluded()));
			CHECK_EQ(present, 15u);
			CHECK(peers[i].Observe(present, 0, now));
			Frame frame;
			CHECK(peers[i].Next(now, frame));
			CHECK_EQ(frame.tick, 119u);
			CHECK(frame.inputs.size() == 1 && frame.inputs[0].seat == 0 && frame.inputs[0].packet == "#RJ:4");
			SyncSnapshot state;
			state.tick = frame.tick;
			state.clock = frame.tick * kStepMs;
			CHECK(peers[i].Record(state));
			deliver(i, now);
		}
		for (unsigned i = 0; i < 4; ++i) CHECK_EQ(peers[i].Checked(), 100u);
		peers[0].Abort("turn timeout");
		const auto delayed = peers[0].TakeOutput();
		CHECK_EQ(delayed.size(), 1u);
		if (delayed.empty()) return;
		old = delayed.front();
	}
}
}

int main()
{
	ReloadInterruption();
	Admission();
	Restore(27, 0, 2, 0);
	Restore(15, 0, 4, 0);
	Restore(13, 0, 1, 16);
	Restore(26, 3, 0, 0);
	NewStream();
	return test::Summary("turnrejoin");
}
