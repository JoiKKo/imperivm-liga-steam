// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 THIONG
// Part of Imperivm Resurrected. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#include "check.h"
#include "ui/roomexit.h"

int main()
{
	using mpui_impl::SteamRoomExit;
	using Step = SteamRoomExit::Step;
	SteamRoomExit leave;
	CHECK(!leave.Begin(0, 3, 0));
	CHECK(!leave.Begin(8, 0, 0));
	CHECK(leave.Begin(8, 3, 0));
	CHECK(leave.Pending() && !leave.HideClosed(3));
	CHECK(!leave.Begin(8, 3, 900));
	CHECK(leave.Tick(8, 3, 999) == Step::Wait);
	CHECK(leave.Tick(8, 3, 1000) == Step::Retry);
	CHECK(leave.Tick(0, 3, 1001) == Step::LeaveSteam);
	CHECK(leave.Tick(0, 3, 1002) == Step::Wait);
	CHECK(!leave.Pending() && leave.HideClosed(3) && !leave.HideClosed(4));

	CHECK(leave.Begin(9, 4, 1500));
	CHECK(leave.Tick(0, 4, 1501) == Step::LeaveSteam);
	CHECK(leave.Begin(10, 5, 2000));
	CHECK(leave.Tick(11, 5, 3000) == Step::Superseded);
	CHECK(!leave.Pending() && !leave.HideClosed(5));
	CHECK(leave.Begin(11, 5, 3500));
	CHECK(leave.Tick(0, 6, 3501) == Step::Superseded);
	CHECK(!leave.HideClosed(6));

	CHECK(leave.Begin(12, 6, UINT32_MAX - 499));
	CHECK(leave.Tick(12, 6, 499) == Step::Wait);
	CHECK(leave.Tick(12, 6, 500) == Step::Retry);
	CHECK(leave.Tick(12, 6, 1500) == Step::Retry);
	CHECK(leave.Tick(12, 6, 2500) == Step::Failed);
	CHECK(!leave.Pending() && !leave.HideClosed(6));
	CHECK(leave.Begin(12, 6, 2600));
	CHECK(leave.Tick(0, 6, 2700) == Step::LeaveSteam);
	return test::Summary("roomexit");
}
