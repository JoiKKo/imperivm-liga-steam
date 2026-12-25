// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Imperivm Liga Steam contributors
// Part of Imperivm Liga Steam. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#include "check.h"
#include "net/lobbylinks.h"

int main()
{
	static_assert(sizeof(lobbylinks::kPulse) < 4, "A lobby pulse must not be a VNet datagram");
	// Four minutes in the room, including a failed first send and the final five-second countdown.
	lobbylinks::Schedule schedule;
	const std::vector<std::pair<uint64_t, int>> peers{{11, 1}, {22, 2}, {33, 0}, {0, 4}};
	std::vector<uint64_t> host, guest;
	uint64_t now = 0;
	unsigned attempts = 0;
	auto send = [&](uint64_t id) {
		++attempts;
		CHECK(id == 11 || id == 22);
		if (!now && id == 22) return false;
		auto &times = id == 11 ? host : guest;
		if (!times.empty()) CHECK(now - times.back() <= 30000);
		times.push_back(now);
		return true;
	};
	for (int callback = 0; callback < 10; ++callback) schedule.Update(1, peers, false, now, send);
	CHECK_EQ(attempts, 2u);
	for (; now < 240000; now += 1000) schedule.Update(1, peers, now >= 235000, now, send);
	CHECK_EQ(host.size(), 13u);
	CHECK_EQ(guest.size(), 13u);
	CHECK_EQ(guest.front(), 1000u);
	CHECK_EQ(guest.back(), 239000u);
	schedule.Update(0, peers, true, now, send);
	CHECK_EQ(guest.size(), 13u);
	schedule.Update(2, peers, false, now, send);
	schedule.Update(2, {{11, 1}}, false, now, send);
	schedule.Update(2, peers, false, now, send);
	CHECK_EQ(guest.size(), 15u);
	CHECK_EQ(host.size(), 14u);
	schedule.Update(3, peers, false, now, send);
	CHECK_EQ(host.size(), 15u);
	return test::Summary("lobbylinks");
}
