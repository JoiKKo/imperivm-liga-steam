// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Imperivm Liga Steam contributors
// Part of Imperivm Liga Steam. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#include "game/autosave.h"
#include "hooks/lzis.h"
#include "check.h"

static void CheckSaveCompression()
{
	uint8_t first[] = {0x3d, 0, 0x80, 0, 0, 0x89, 0x5c, 0x24, 0x30, 0x0f, 0x8f, 0x92, 0, 0, 0};
	uint8_t next[] = {0x81, 0xfa, 0, 0x80, 0, 0, 0x7f, 0x3f};
	const auto a = reinterpret_cast<uintptr_t>(first), b = reinterpret_cast<uintptr_t>(next);
	int writes = 0;
	bool failSecond = false;
	const auto patch = [&](uintptr_t site, const void *expected, const void *replacement, size_t bytes) {
		++writes;
		if ((site != a + 10 && site != b + 6) || bytes != 1 || (failSecond && site == b + 6)) return false;
		void *p = reinterpret_cast<void *>(site);
		if (std::memcmp(p, expected, bytes)) return false;
		std::memcpy(p, replacement, bytes);
		return true;
	};
	++next[7];
	CHECK(!PatchLzisDistances(a, b, patch) && writes == 0);
	--next[7];
	++first[2];
	CHECK(!PatchLzisDistances(a, b, patch) && writes == 0);
	--first[2];
	failSecond = true;
	CHECK(!PatchLzisDistances(a, b, patch) && first[10] == 0x8f && next[6] == 0x7f);
	failSecond = false;
	CHECK(PatchLzisDistances(a, b, patch) && first[10] == 0x87 && next[6] == 0x77);

	// Actual input address and empty dictionary entry from the failed final save.
	constexpr uint32_t high = 0x87340ab0u;
	CHECK(static_cast<int32_t>(high) < 0 && high > 32768u);
	for (uint32_t cursor : {0x07340ab0u, 0x80000010u, high}) {
		for (uint32_t candidate : {0u, cursor - 32769, cursor - 32768, cursor - 1}) {
			const uint32_t distance = cursor - candidate;
			const bool outside = candidate == 0 || candidate == cursor - 32769;
			for (uint8_t op : {first[10], next[6]}) {
				const bool jump = (op & 15) == 7 ? distance > 32768u : static_cast<int32_t>(distance) > 32768;
				CHECK(jump == outside);
			}
		}
	}
}

int main()
{
	CheckSaveCompression();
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
