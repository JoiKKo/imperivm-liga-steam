// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Imperivm Liga Steam contributors
// Part of Imperivm Liga Steam. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#include "check.h"

#include <array>
#include <string>

#include "hooks/leagueai.h"
#include "net/leaguereturn.h"
#include "net/transportstart.h"

using namespace leaguereturn;

namespace {
void Script()
{
	CHECK(leagueai::EditorKey("//Player1/MP_AI_Editor"));
	for (int i = 0; i <= 16; ++i) {
		const auto key = "/Scenario/Player" + std::to_string(i) + "/MP_AI_Editor";
		CHECK(leagueai::EditorKey(key) == (i >= 1 && i <= 8));
		CHECK(!leagueai::EditorKey(key + "2"));
		CHECK(!leagueai::EditorKey(key + "/extra"));
	}
	for (const auto key : {"", "/", "MP_AI_Editor", "/Player2/MP_AI_Editor", "/Game/Player01/MP_AI_Editor",
		"/Game/Player1/EEE_TotUnitsKilled", "/Game/Player1/elimination", "/Game/MP_AI_Editor", "/Game/Player1/MP_AI_Editor2"})
		CHECK(!leagueai::EditorKey(key));
}

void Hosts()
{
	constexpr uint32_t start = 62000;
	constexpr uint64_t room = 901;
	for (int local = 0; local < 8; ++local) for (int other = 0; other < 8; ++other) {
		if (local == other) continue;
		const uint64_t host = 100 + local, peer = 100 + other;
		Seat s{room, peer, true, false, true};
		auto request = [&](uint32_t elapsed, bool playing = true, bool connected = false, bool reserved = true) {
			return Check(s, room, peer, playing, connected, reserved, start, start + elapsed);
		};
		CHECK(request(0, true, true, false) == Result::Wait);
		CHECK(request(0, true, false, false) == Result::Wait);
		CHECK(request(0, true, true, true) == Result::Wait);
		CHECK(request(0) == Result::Allow);
		CHECK(Check(s, room, peer + 1, true, false, true, start, start) == Result::WrongSeat);
		CHECK(Check(s, room + 1, peer, true, false, true, start, start) == Result::WrongSeat);
		CHECK(Check(s, room, peer, true, false, true, start, start - 1) == Result::Expired);

		// Native gate after a split, including ownership migration and non-contiguous seats.
		std::array<uint32_t, 8> addresses{};
		addresses[local] = 0x7f4d0001;
		addresses[other] = 0x02004d7f;
		const std::vector<SeatMember> members{{host, {}, 1}, {peer, {}, 2}};
		const auto peers = transportstart::ReloadPeers(1u << local, local, other, addresses.data(), members, host, peer);
		CHECK(peers.size() == 1 && peers.front() == peer);
		CHECK(transportstart::ReloadPeers(1u << local, local, other, addresses.data(), members, host, peer + 1).empty());
		// Eleven attempts at the observed wall times, scaled to the match's 140% pace.
		for (unsigned ms : {48523u, 51802u, 54159u, 55929u, 57489u, 59117u, 60382u, 61583u, 62732u, 64712u, 67879u}) {
			CHECK(request(ms * 14 / 10) == Result::Allow);
			CHECK(request(ms * 14 / 10, false) == Result::Inactive);
		}
		CHECK(request(299999) == Result::Allow);
		CHECK(request(300000) == Result::Expired);
		CHECK(request(300001) == Result::Expired);
		s.gone = true;
		CHECK(request(1) == Result::Expired);
		s.gone = false;
		s.quit = true;
		CHECK(request(1) == Result::Quit);
		s.quit = false;
		s.playing = false;
		CHECK(request(1) == Result::Inactive);
		s.playing = true;
		s.ended = true;
		CHECK(request(1) == Result::Ended);
		s.ended = false;
		s.local = true;
		CHECK(request(1) == Result::WrongSeat);
		s.local = false;
		s.human = false;
		CHECK(request(1) == Result::WrongSeat);
	}
}
}

int main()
{
	Script();
	Hosts();
	CHECK(SharedReload(false, true, false));
	CHECK(SharedReload(true, false, false));
	CHECK(SharedReload(false, false, true));
	CHECK(!SharedReload(false, false, false));
	return test::Summary("leaguereturn");
}
