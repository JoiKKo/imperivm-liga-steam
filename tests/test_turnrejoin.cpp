// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Imperivm Resurrected contributors
// Part of Imperivm Liga Steam. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#include "check.h"
#include "game/gamemenu.h"
#include "net/transportstart.h"
#include "net/turnduel.h"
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
	CHECK(roster.Check(102, 2, 1, false, false, true) != ReturnStatus::Allow);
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

void DuelAdmission()
{
	OnlineLobby info;
	info.id = 42;
	info.owner = 101;
	info.startedMs = 456789;
	info.myNumber = 3;
	info.playing = info.password = true;
	ReadTurnMode(info, ModeKey(true, 100, 1, true));
	CHECK(info.reconnectPause);
	CHECK(ReturnInvitation(info, 101, 456789, 101));
	ReadTurnMode(info, ModeKey(true, 100, 2));
	CHECK(!info.reconnectPause);
	CHECK(ReturnInvitation(info, 101, 456789, 101));
	CHECK(!ReturnInvitation(info, 100, 456789, 101));
	CHECK(!ReturnInvitation(info, 101, 456789, 100));
	CHECK(!ReturnInvitation(info, 101, 456788, 101));
	CHECK(!ReturnInvitation(info, 101, 0, 101));
	info.kickedMe = true;
	CHECK(!ReturnInvitation(info, 101, 456789, 101));
	info.kickedMe = false;
	info.coordinatedTurns = false;
	CHECK(!ReturnInvitation(info, 101, 456789, 101));
	info.coordinatedTurns = true;
	info.playing = false;
	CHECK(!ReturnInvitation(info, 101, 456789, 101));
	info.playing = true;
	info.myNumber = 0;
	CHECK(!ReturnInvitation(info, 101, 456789, 101));

	auto roster = Original();
	CHECK_EQ(roster.DuelOpponent(0), kSeats);
	CHECK(roster.Check(101, 1, 1, false, false, true) == ReturnStatus::Ended);
	roster.players = {100, 101};
	CHECK_EQ(roster.DuelOpponent(0), 1u);
	CHECK_EQ(roster.DuelOpponent(1), 0u);
	CHECK_EQ(roster.DuelOpponent(2), kSeats);
	CHECK(roster.Check(101, 1, 0, false, false, true) == ReturnStatus::Ended);
	CHECK(roster.Check(101, 1, 4, false, false, true) == ReturnStatus::Ended);
	roster.players[1] = 100;
	CHECK_EQ(roster.DuelOpponent(0), kSeats);
}

void TeamReservations()
{
	for (unsigned size : {2u, 3u, 4u}) {
		ReturnRoster start{42, 456789};
		for (unsigned i = 0; i < size * 2; ++i) start.players[i] = 100 + i;
		const unsigned all = start.Absent(0);
		start.team = (1u << size) - 1;
		// Only the last human is still in the game. Another seat returns
		// while a third one is still waiting on its own original deadline.
		const unsigned last = 1u << (size * 2 - 1);
		CHECK(!start.reconnectPause);
		CHECK(start.Check(100, 0, last, false, false, true) == ReturnStatus::Ended);
		start.reconnectPause = 1;
		CHECK(start.Check(100, 0, last, false, false) == ReturnStatus::Ended);
		CHECK(start.Check(100, 0, last, false, false, true) == ReturnStatus::Allow);
		CHECK(start.Check(101, 0, last, false, false, true) == ReturnStatus::UnknownSeat);
		CHECK(start.Check(100, 0, last, true, false, true) == ReturnStatus::Wait);
		CHECK(start.Check(100, 0, last, false, true, true) == ReturnStatus::Ended);
		CHECK(start.Check(100, 0, 0, false, false, true) == ReturnStatus::Ended);
		auto first = start;
		first.generation++;
		first.waitUsed = all ^ last;
		first.waitLeftMs[1] = 24789;
		CHECK_EQ(first.Pending(), 2u);
		CHECK(first.Valid(last | 1));
		CHECK(first.Follows(start, 0));
		auto altered = first;
		altered.reconnectPause = 0;
		CHECK(!altered.Follows(start, 0));
		CHECK(!altered.Valid(last | 1));
		altered = first;
		altered.abandoned = 4;
		CHECK(!altered.Valid(last | 1));
		altered.excluded = 4;
		CHECK(altered.Valid(last | 1));
		CHECK(!altered.Follows(start, 4));
		CHECK(altered.Follows(start, 4, 4));
		CHECK(altered.Check(102, 2, last | 1, false, false) == ReturnStatus::Abandoned);
		ReturnRoster read;
		const auto wire = std::string("save") + std::string(reinterpret_cast<const char *>(&first), sizeof first);
		CHECK(ReadReturnRoster(wire, 4, last | 1, read));
		CHECK_EQ(read.waitUsed, all ^ last);
		CHECK_EQ(read.waitLeftMs[1], 24789u);
		CHECK_EQ(read.team, start.team);
		CHECK(!ReadReturnRoster(wire, 4, last | 3, read));
		CHECK(!ReadReturnRoster(wire.substr(0, wire.size() - 1), 4, last | 1, read));
		auto second = first;
		second.generation++;
		second.waitLeftMs = {};
		CHECK(second.Valid(last | 3));
		CHECK(second.Follows(first, 0));
		second.waitUsed &= ~1u;
		CHECK(!second.Follows(first, 0));
		second.waitUsed = first.waitUsed;
		second.team ^= all;
		CHECK(!second.Follows(first, 0));
		second.team = 1;
		CHECK(!second.Valid(last | 3));
		auto invalid = first;
		invalid.waitLeftMs[1] = kTeamWaitMs + 1;
		CHECK(!invalid.Valid(last | 1));
		invalid = first;
		invalid.waitUsed = 0;
		CHECK(!invalid.Valid(last | 1));
		invalid = first;
		invalid.excluded = 2;
		CHECK(!invalid.Valid(last | 1));
		invalid = first;
		invalid.team = 0;
		CHECK(!invalid.Valid(last | 1));
	}
}

void DuelDeadline()
{
	int result[6] = {};
	result[4] = 0x12345604;
	CHECK(!GameMenuConfirmedQuit(result, 3));
	result[4] = 0x02dfbdfd;
	CHECK(!GameMenuConfirmedQuit(nullptr, 3));
	CHECK(!GameMenuConfirmedQuit(result, 1));
	CHECK(GameMenuConfirmedRestart(result, 1));
	CHECK(!GameMenuConfirmedRestart(nullptr, 1));
	CHECK(!GameMenuConfirmedRestart(result, 2));
	CHECK(!GameMenuConfirmedRestart(result, 3));
	CHECK(BlockMatchRestart(true, false, true, false));
	CHECK(BlockMatchRestart(true, false, false, true));
	CHECK(BlockMatchRestart(true, false, true, true));
	CHECK(!BlockMatchRestart(true, true, true, true));
	CHECK(!BlockMatchRestart(true, false, false, false));
	CHECK(!BlockMatchRestart(false, false, true, true));
	CHECK(!GameMenuConfirmedQuit(result, 2));
	CHECK(GameMenuConfirmedQuit(result, 3));
	result[5] = 1;
	CHECK(!GameMenuConfirmedRestart(result, 1));
	CHECK(!GameMenuConfirmedQuit(result, 3));
	DuelWait immediate;
	CHECK(immediate.Resolve(0, true, false, false, false) == DuelDecision::NoPause);
	CHECK(immediate.Resolve(0, true, false, true, true) == DuelDecision::Abandoned);
	CHECK(immediate.Resolve(0, false, false, true, false) == DuelDecision::PreserveResult);
	CHECK(!immediate.Active());
	const uint64_t start = (1ull << 32) - 5000;
	DuelWait wait;
	CHECK(!wait.Active() && !wait.Reloading());
	CHECK(!wait.BeginReload(start));
	CHECK(wait.Resolve(start, true, false, false, true) == DuelDecision::Wait);
	CHECK(wait.Active());
	CHECK_EQ(wait.SecondsLeft(start), 120u);
	wait.Start(start + 45000);
	CHECK_EQ(wait.SecondsLeft(start + 60000), 60u);
	CHECK(!wait.Expired(start + 119999));
	CHECK(wait.Resolve(start + 119999, true, false, false, true) == DuelDecision::Wait);
	CHECK_EQ(wait.SecondsLeft(start + 119999), 1u);
	CHECK(wait.Expired(start + 120000));
	CHECK(wait.Resolve(start + 120000, true, false, false, true) == DuelDecision::Timeout);
	CHECK(wait.Resolve(start + 120000, false, false, false, true) == DuelDecision::PreserveResult);
	CHECK_EQ(wait.SecondsLeft(start + 120000), 0u);
	CHECK(!wait.BeginReload(start + 120000));

	DuelWait over;
	CHECK(over.Resolve(0, false, true, false, true) == DuelDecision::Surrender);
	CHECK(over.Resolve(0, false, false, false, true) == DuelDecision::PreserveResult);
	CHECK(!over.Active());

	DuelWait retry;
	retry.Start(start);
	CHECK(retry.BeginReload(start + 20000));
	retry.CancelReload();
	CHECK(!retry.Reloading() && retry.Active());
	CHECK_EQ(retry.SecondsLeft(start + 90000), 30u);
	CHECK(retry.BeginReload(start + 119999));
	CHECK(!retry.BeginReload(start + 119999));
	CHECK(retry.Reloading() && !retry.Expired(start + 125000));
	CHECK(retry.Resolve(start + 125000, true, false, false, true) == DuelDecision::Wait);
	retry.CancelReload();
	CHECK(retry.Resolve(start + 125000, true, false, false, true) == DuelDecision::Timeout);
	CHECK(retry.Expired(start + 125000));
	CHECK(!retry.BeginReload(start + 125000));
}

void DuelReturn(unsigned firstLeaver)
{
	// Sparse seats make the native slot distinct from the Steam room number.
	constexpr unsigned seats[] = {2, 6};
	constexpr unsigned both = (1u << seats[0]) | (1u << seats[1]);
	ReturnRoster roster{42, 456789};
	roster.reconnectPause = 1;
	roster.players[seats[0]] = 100;
	roster.players[seats[1]] = 101;
	std::array<uint32_t, kSeats> addresses{};
	addresses[seats[0]] = 0x7f4d0001u;
	addresses[seats[1]] = 0x7f4d0002u;
	const std::vector<SeatMember> members = {{101, {}, 2}, {100, {}, 1}};
	std::array<Session, 2> peers;
	std::string delayed;
	unsigned host = 0;
	uint64_t now = 100;
	for (unsigned round = 0; round < 3; ++round) {
		Room room;
		room.lobby = roster.lobby;
		room.match = roster.SessionId();
		room.host = seats[host];
		room.roster = roster.players;
		for (unsigned i : {0u, 1u}) {
			room.local = seats[i];
			CHECK(peers[i].Start(room, 20, now));
			CHECK(!peers[i].LastPlayer());
			CHECK_EQ(peers[i].Mask(), both);
		}
		if (!delayed.empty()) CHECK(peers[host].Receive(roster.players[seats[1 - host]], delayed, now));
		auto deliver = [&](unsigned from) {
			for (const auto &wire : peers[from].TakeOutput())
				CHECK(peers[1 - from].Receive(roster.players[seats[from]], wire, now));
		};
		for (unsigned pass = 0; pass < 2; ++pass) {
			deliver(0);
			deliver(1);
		}
		for (unsigned tick = 20; tick <= 22; ++tick) {
			now += kStepMs;
			if (tick == 21) {
				CHECK(peers[1 - host].Submit({seats[1 - host], 0, 1, "order"}, now));
				deliver(1 - host);
			}
			for (unsigned i : {host, 1 - host}) {
				Frame frame;
				if (!peers[i].Next(now, frame)) {
					Check(false, "Missing duel frame " + peers[i].Error());
					return;
				}
				CHECK_EQ(frame.tick, tick);
				CHECK_EQ(frame.inputs.size(), tick == 21 ? 1u : 0u);
				if (!frame.inputs.empty()) CHECK_EQ(frame.inputs.front().seat, seats[1 - host]);
				SyncSnapshot state;
				state.tick = tick;
				state.clock = tick * kStepMs;
				CHECK(peers[i].Record(state));
				deliver(i);
			}
		}
		for (const auto &peer : peers) CHECK_EQ(peer.Checked(), 3u);
		if (round == 2) break;

		const unsigned away = round ? 1 - firstLeaver : firstLeaver;
		host = 1 - away;
		auto &survivor = peers[host];
		const unsigned local = seats[host], slot = seats[away];
		const unsigned active = 1u << local;
		const uint64_t id = roster.players[slot];
		CHECK(survivor.Observe(active, local, now));
		CHECK(survivor.Observe(active, local, now + 999));
		CHECK(!survivor.LastPlayer());
		now += 1000;
		CHECK(survivor.Observe(active, local, now));
		CHECK(survivor.LastPlayer() && !survivor.Migrating());
		CHECK_EQ(survivor.Mask(), active);
		CHECK_EQ(survivor.Owner(), local);
		CHECK_EQ(roster.Absent(active), 1u << slot);
		DuelWait wait;
		wait.Start(now);
		peers[away].Abort("turn timeout");
		const auto wire = peers[away].TakeOutput();
		CHECK_EQ(wire.size(), 1u);
		if (wire.empty()) return;
		delayed = wire.front();
		now += 119999;
		CHECK(survivor.Receive(id, delayed, now));
		Frame frame;
		CHECK(!survivor.Next(now, frame));
		CHECK(survivor.TakeOutput().empty() && survivor.Error().empty());
		CHECK(!survivor.Removed() && !survivor.HasInputCredit());
		CHECK_EQ(survivor.Checked(), 3u);
		CHECK(roster.Check(id, slot, active, false, false) == ReturnStatus::Ended);
		CHECK(roster.Check(999, slot, active, false, false, true) == ReturnStatus::UnknownSeat);
		CHECK(roster.Check(id, local, active, false, false, true) == ReturnStatus::UnknownSeat);
		CHECK(roster.Check(id, slot, active, true, false, true) != ReturnStatus::Allow);
		CHECK(roster.Check(id, slot, active, false, true, true) == ReturnStatus::Ended);
		auto excluded = roster;
		excluded.excluded = 1u << slot;
		CHECK(excluded.Check(id, slot, active, false, false, true) != ReturnStatus::Allow);
		CHECK(roster.Check(id, slot, active, false, false, wait.Active()) == ReturnStatus::Allow);
		CHECK(wait.BeginReload(now));
		now += 8000;
		CHECK(wait.Reloading() && !wait.Expired(now));
		const unsigned restored = transportstart::ReloadMask(active, local, slot);
		CHECK_EQ(restored, both);
		const auto targets = transportstart::ReloadPeers(active, local, slot, addresses.data(), members, roster.players[local], id);
		CHECK(targets.size() == 1 && targets.front() == id);
		auto next = roster;
		++next.generation;
		CHECK(next.Valid(restored) && next.Follows(roster, 0));
		CHECK(next.SessionId() != roster.SessionId());
		const std::string bytes(reinterpret_cast<const char *>(&next), sizeof next);
		CHECK(ReadReturnRoster(bytes, 0, restored, roster));
		CHECK_EQ(roster.generation, round + 1);
	}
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
	DuelAdmission();
	TeamReservations();
	DuelDeadline();
	DuelReturn(0);
	DuelReturn(1);
	Restore(27, 0, 2, 0);
	Restore(15, 0, 4, 0);
	Restore(13, 0, 1, 16);
	Restore(26, 3, 0, 0);
	NewStream();
	return test::Summary("turnrejoin");
}
