// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Imperivm Liga Steam contributors
// Part of Imperivm Liga Steam. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#include "check.h"

#include <array>
#include <cstdint>
#include <vector>

#include "net/transportstart.h"

using namespace transportstart;

namespace {
void StartupPause()
{
	StartupRejoin start;
	constexpr uint64_t time = 0xfffffff0ull;
	CHECK(!start.Active(time, 0, 0, true, false, 0));
	start.started = time;
	start.lobby = 71;
	start.owner = 11;
	start.membership = 4;
	start.members = {{11, {}, 1}, {12, {}, 2}, {13, {}, 3}};
	start.seats.number[1] = 3;
	start.seats.number[2] = 2;
	const auto waiting = [&](unsigned elapsed, unsigned tick) {
		return start.Active(time + elapsed, 71, 4, true, false, tick) && start.Connected(12, 2, 2, 0, 6);
	};
	// Elapsed times of the three requests relative to transport construction in the startup report.
	for (unsigned elapsed : {12242u, 15522u, 18082u}) CHECK(waiting(elapsed, 0));
	CHECK(waiting(29999, 19));
	CHECK(!waiting(30000, 0));
	CHECK(!waiting(34000, 1));
	CHECK(!waiting(2000, 20));
	CHECK(!waiting(2000, 8069));
	CHECK(!start.Active(time - 1, 71, 4, true, false, 1));
	CHECK(!start.Active(time, 71, 4, false, false, 1));
	CHECK(!start.Active(time, 71, 4, true, true, 1));
	CHECK(!start.Active(time, 72, 4, true, false, 1));
	CHECK(!start.Active(time, 71, 5, true, false, 1));
	CHECK(!start.Connected(12, 2, 2, 0, 2));
	CHECK(!start.Connected(12, 2, 2, 2, 6));
	CHECK(!start.Connected(12, 2, 2, -1, 6));
	CHECK(!start.Connected(12, 2, -1, 0, 6));
	CHECK(!start.Connected(12, 2, 8, 0, 6));
	CHECK(!start.Connected(12, 2, 1, 0, 6));
	CHECK(!start.Connected(12, 3, 1, 0, 6));
	CHECK(!start.Connected(11, 2, 2, 0, 6));
	CHECK(!start.Connected(14, 2, 2, 0, 6));
	start.members.push_back({14, {}, 2});
	CHECK(!waiting(1000, 1));
}
}

int main()
{
	StartupPause();
	std::array<int32_t, 0x404 / 4> transport;
	transport.fill(-1);
	SetRequest(transport.data(), {});
	CHECK_EQ(transport[0x3f4 / 4], -1);
	CHECK_EQ(transport[0x3f8 / 4], 0);
	CHECK_EQ(transport[0x3fc / 4], 0);
	CHECK_EQ(transport[0x400 / 4], -1);
	for (int toggle : {0, 1}) {
		SetRequest(transport.data(), {toggle, 1});
		void *result = AdvanceFirst(transport.data(), [&](void *t) {
			CHECK(t == transport.data());
			CHECK_EQ(transport[0x3f8 / 4], 0);
			CHECK_EQ(transport[0x3fc / 4], 0);
			return &transport[1];
		});
		CHECK(result == &transport[1]);
		CHECK_EQ(transport[0x3f8 / 4], toggle);
		CHECK_EQ(transport[0x3fc / 4], toggle);
	}

	CHECK_EQ(ReloadMask(0x15, 0, 5), 0x35u);
	CHECK_EQ(ReloadMask(0x15, 0, 4), 0u);
	CHECK_EQ(ReloadMask(0x15, 1, 5), 0u);
	CHECK_EQ(ReloadMask(0x15, -1, 5), 0u);
	CHECK_EQ(ReloadMask(0x15, 0, 8), 0u);
	CHECK_EQ(ReloadMask(0x115, 0, 5), 0u);
	const std::array<uint32_t, 8> addresses = {0x7f4d0001, 0x7f4d0002, 0x03004d7f, 0x7f4d0004, 0x7f4d0005, 0x06004d7f, 0, 0};
	std::vector<SeatMember> room = {{16, {}, 6}, {11, {}, 1}, {15, {}, 5}, {13, {}, 3}, {12, {}, 2}, {19, {}, 9}};
	auto peers = [&] { return ReloadPeers(0x15, 0, 5, addresses.data(), room, 11, 16); };
	CHECK(peers() == std::vector<uint64_t>({13, 15, 16}));
	CHECK(ReloadPeers(0x15, 0, 5, addresses.data(), room, 11, 12).empty());
	CHECK(ReloadPeers(0x15, 0, 5, addresses.data(), room, 99, 16).empty());
	room.push_back({23, {}, 3});
	CHECK(peers().empty());
	room.pop_back();
	room.erase(room.begin() + 3);
	CHECK(peers().empty());
	room.push_back({13, {}, 3});
	room.push_back({14, {}, 4});
	CHECK(ReloadPeers(0x35, 4, 3, addresses.data(), room, 15, 14) == std::vector<uint64_t>({11, 13, 14, 16}));
	std::array<uint8_t, 0x160> gate;
	gate.fill(0xab);
	for (int slot : {0, 2, 4, 5}) {
		gate[0x108] = static_cast<uint8_t>(0x3f & ~(1u << slot));
		RestrictPeers(transport.data(), gate.data(), ReloadMask(0x15, 0, 5));
		CHECK_EQ(gate[0x108], 0x35 & ~(1 << slot));
		CHECK_EQ(transport[0x400 / 4] & 0xff, gate[0x108]);
		CHECK_EQ(gate[0x107], 0xab);
		CHECK_EQ(gate[0x109], 0xab);
	}
	gate[0x108] = 0x2f;
	RestrictPeers(transport.data(), gate.data(), ReloadMask(0x35, 4, 3));
	CHECK_EQ(gate[0x108], 0x2d);
	return test::Summary("transportstart");
}
