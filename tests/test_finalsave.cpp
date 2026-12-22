// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Imperivm Liga Steam contributors
// Part of Imperivm Liga Steam. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#include "game/autosave.h"
#include "check.h"

int main()
{
	FinalSave match;
	for (uint32_t turn = 0; turn <= 100000; ++turn) CHECK(!match.Due(turn, 0, false));
	CHECK(!match.Due(100000, 100001, false));
	CHECK(!match.Due(100001, 100001, false));
	CHECK(match.Due(100002, 100001, false));
	match.Attempted("Online/final.snr");
	CHECK(match.Owns("Online/final.snr"));
	CHECK(!match.Owns("Online/Autosave rejoin.snr"));
	CHECK(!match.Owns("Online/manual.snr"));
	CHECK(!match.Due(100002, 100001, true));
	CHECK(!match.Due(100002, 100001, false));
	CHECK(!match.Owns("Online/final.snr"));
	CHECK(!match.Due(100003, 100001, false));

	FinalSave pending;
	CHECK(!pending.Due(9909, 0, false));
	CHECK(!pending.Due(9910, 0, true));
	CHECK(!pending.Due(9911, 0, false));
	CHECK(!pending.Due(9913, 9912, true));
	CHECK(pending.Due(9914, 9912, false));
	// The host can still be completing a rejoin on the first eligible frame.
	CHECK(pending.Due(9915, 9912, false));
	pending.Attempted("final.snr");
	CHECK(!pending.Due(9916, 9912, false));

	match = FinalSave();
	CHECK(!match.Due(200, 0, false));
	CHECK(match.Due(300, 299, false));
	match.Attempted("");
	CHECK(!match.Owns(""));
	CHECK(!match.Due(301, 299, false));

	FinalSave alreadyFinished;
	CHECK(!alreadyFinished.Due(0, 0, false));
	CHECK(!alreadyFinished.Due(101, 100, false));
	CHECK(!alreadyFinished.Due(102, 100, false));
	return test::Summary("finalsave");
}
