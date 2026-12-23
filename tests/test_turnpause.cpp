// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Imperivm Resurrected contributors
// Part of Imperivm Liga Steam. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#include "check.h"
#include "net/transportstart.h"
#include "net/turnpause.h"
#include "net/turnsession.h"

#include <array>
#include <cstdint>
#include <cstring>
#include <string>

namespace {
using namespace turns;

// The reports give the seats and the stop tick. All requests below are synthetic.
constexpr unsigned kPlayers[] = {0, 1, 2, 5, 6, 7};
constexpr unsigned kFirst = 20, kPause = 1616, kResume = kPause + 260;
static_assert((kResume - kPause) * kStepMs > 31000);

struct Player {
	Session session;
	alignas(4) char transport[0x400]{};
	bool paused = false;
	unsigned clock = 0;

	int32_t Field(unsigned offset) const
	{
		int32_t value;
		std::memcpy(&value, transport + offset, sizeof value);
		return value;
	}

	void Request(unsigned seat, bool notice, const char *expected, uint64_t now)
	{
		transportstart::SetRequest(transport, {1, notice ? 1 : 0});
		Input input;
		CHECK(CapturePause(transport, seat, paused, input));
		CHECK_EQ(Field(0x3f8), 0);
		CHECK_EQ(Field(0x3fc), 0);
		CHECK(IsPause(input));
		CHECK_EQ(input.seat, seat);
		CHECK_EQ(input.commands, 0u);
		CHECK_EQ(input.packet, std::string(expected));
		CHECK(session.Submit(input, now));
		CHECK(!CapturePause(transport, seat, paused, input));
	}

	bool Record(unsigned tick)
	{
		SyncSnapshot state;
		state.tick = static_cast<int32_t>(tick);
		state.clock = clock;
		state.turn = kStepMs;
		state.speed = 1000;
		return session.Record(state);
	}

	void Advance(unsigned local, const Frame &frame)
	{
		const unsigned tick = frame.tick;
		const bool change = tick == kPause || tick == kResume;
		CHECK_EQ(ApplyPause(transport, frame, local, paused), change);
		CHECK_EQ(Field(0x90), change ? 1 : 0);
		CHECK_EQ(Field(0x94), tick == kPause && local == 5 ? 1 : 0);
		// AdvanceTick consumes the previous toggle and advances only wall time while paused.
		if (Field(0x90)) paused = !paused;
		std::memset(transport + 0x90, 0, 8);
		CHECK_EQ(paused, tick >= kPause && tick < kResume);
		if (!paused) clock += kStepMs;
		CHECK(Record(tick));
	}
};

void NativeHandoff()
{
	Player player;
	const unsigned previous = 19, current = 20;
	std::memcpy(player.transport + 0x7c, &previous, sizeof previous);
	std::memcpy(player.transport + 0x54, &current, sizeof current);
	const auto flags = [](unsigned seat, unsigned tick) {
		if (seat == 5 && tick == 19) return 1;
		if (seat == 2 && tick == 20) return 3;
		return 2;
	};
	CarryNativePauses(player.transport, 1u << 7, flags);
	CHECK_EQ(player.Field(0x90), 0);
	CHECK_EQ(player.Field(0x68), 0);
	CarryNativePauses(player.transport, 1u << 2, flags);
	CHECK_EQ(player.Field(0x90), 0);
	CHECK_EQ(player.Field(0x68), 1);
	// The native notice of an existing local request survives a simultaneous remote one.
	const int notice = 1;
	std::memcpy(player.transport + 0x6c, &notice, sizeof notice);
	std::memcpy(player.transport + 0x94, &notice, sizeof notice);
	CarryNativePauses(player.transport, (1u << 2) | (1u << 5), flags);
	CHECK_EQ(player.Field(0x90), 1);
	CHECK_EQ(player.Field(0x94), 0);
	CHECK_EQ(player.Field(0x68), 1);
	CHECK_EQ(player.Field(0x6c), 1);
}

void CheckCancellation(std::array<Player, kSeats> &players, const Room &room, uint64_t now)
{
	// Model the old local-only pause. Seat 5 has received the coordinator's
	// running clock, but its own simulation clock stayed at the preceding tick.
	Session &origin = players[5].session;
	CHECK(!players[5].Record(kPause));
	CHECK(origin.Error().find("clock") != std::string::npos);
	const auto direct = origin.TakeOutput();
	CHECK_EQ(direct.size(), 1u);
	if (direct.empty()) return;
	for (unsigned seat : {0u, 1u, 2u, 6u})
		CHECK(!players[seat].session.Receive(room.roster[5], direct.front(), now));
	const auto relay = players[2].session.TakeOutput();
	CHECK_EQ(relay.size(), 1u);
	if (relay.empty()) return;
	CHECK(!players[7].session.Receive(room.roster[2], relay.front(), now));
	for (unsigned seat : kPlayers) {
		const Session &s = players[seat].session;
		CHECK_EQ(s.AbortOrigin(), 5u);
		CHECK_EQ(s.AbortSender(), seat == 7 ? 2u : 5u);
		CHECK_EQ(s.AbortTick(), kPause);
		CHECK_EQ(s.Error(), origin.Error());
		if (seat == 0 || seat == 1) CHECK_EQ(s.Checked(), 1595u);
	}
}

void SixPlayerPause(bool coordinated)
{
	std::array<Player, kSeats> players;
	Room room;
	room.lobby = 11;
	room.match = 22;
	room.host = 0;
	for (unsigned seat : kPlayers) room.roster[seat] = 100 + seat;
	uint64_t now = 0;
	auto deliver = [&](unsigned from) {
		for (const auto &wire : players[from].session.TakeOutput()) {
			for (unsigned to : kPlayers) {
				if (from != to) CHECK(players[to].session.Receive(room.roster[from], wire, now));
			}
		}
	};
	for (unsigned seat : kPlayers) {
		room.local = seat;
		CHECK(players[seat].session.Start(room, kFirst, now));
	}
	for (unsigned seat : kPlayers) deliver(seat);
	for (unsigned seat : kPlayers) deliver(seat);
	for (unsigned seat : kPlayers) CHECK_EQ(players[seat].session.Coordinator(), 0u);

	for (unsigned tick = kFirst; tick <= kResume + 2; ++tick) {
		if (tick == kPause && coordinated) {
			CHECK(players[1].session.Submit({1, 0, 1, "order"}, now));
			players[5].Request(5, true, "P", now);
			// A second request before the first takes effect reaches the next frame.
			players[5].Request(5, false, "p", now);
			players[7].Request(7, false, "p", now);
		} else if (tick == kResume) {
			players[2].Request(2, false, "r", now);
			players[2].Request(2, true, "R", now);
		}
		for (unsigned seat : kPlayers) {
			if (!coordinated && tick == kPause && seat == 7) continue;
			deliver(seat);
		}
		now += kStepMs;
		for (unsigned seat : kPlayers) {
			Player &player = players[seat];
			Frame frame;
			if (!player.session.Next(now, frame)) {
				Check(false, "Missing frame " + std::to_string(tick) + ": " + player.session.Error());
				return;
			}
			CHECK_EQ(frame.tick, tick);
			if (!coordinated && tick == kPause) {
				if (seat == 5) return CheckCancellation(players, room, now);
				// The first three seats keep running until the cancellation arrives.
				player.clock += kStepMs;
				CHECK(player.Record(tick));
				deliver(seat);
				continue;
			}
			if (tick == kPause) {
				CHECK_EQ(frame.inputs.size(), 3u);
				if (frame.inputs.size() != 3) return;
				CHECK_EQ(frame.inputs[0].packet, std::string("order"));
				CHECK(!IsPause(frame.inputs[0]));
				CHECK_EQ(frame.inputs[1].seat, 5u);
				CHECK_EQ(frame.inputs[2].seat, 7u);
			} else if (tick == kPause + 1 || tick == kResume || tick == kResume + 1) {
				CHECK_EQ(frame.inputs.size(), 1u);
				if (frame.inputs.size() != 1) return;
				CHECK_EQ(frame.inputs[0].seat, tick == kPause + 1 ? 5u : 2u);
				CHECK(IsPause(frame.inputs[0]));
			} else CHECK(frame.inputs.empty());
			player.Advance(seat, frame);
			// Leave one confirmation in flight at the stop, as in the two reports.
			if (coordinated || tick != kPause - 1 || seat != 7) deliver(seat);
		}
	}
	for (unsigned seat : kPlayers) {
		const Player &player = players[seat];
		CHECK(player.session.Error().empty());
		CHECK_EQ(player.session.Checked(), kResume + 3 - kFirst);
		CHECK_EQ(player.clock, (kPause + 3 - kFirst) * kStepMs);
	}
}
}

int main()
{
	CHECK(!IsPause(Input{5, 0, 1, "P"}));
	CHECK(!IsPause(Input{5, 0, 0, "PP"}));
	CHECK(!IsPause(Input{5, 0, 0, "X"}));
	NativeHandoff();
	SixPlayerPause(false);
	SixPlayerPause(true);
	return test::Summary("turnpause");
}
