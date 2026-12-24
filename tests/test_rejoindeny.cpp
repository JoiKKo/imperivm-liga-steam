// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Imperivm Resurrected contributors
// Part of Imperivm Liga Steam. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#include "check.h"
#include "net/rejoindeny.h"

#include <cstdint>
#include <set>
#include <string>
#include <utility>
#include <vector>

int main()
{
	using namespace rejoindeny;
	for (const std::string reason : {"you cannot rejoin while coordinated turns are active",
		"you are out of that game: you were defeated or surrendered", "you left that game and your army is controlled by the AI",
		"the game is paused; ask them to resume it and try again", "your spot in the game could not be found", "another reason"}) {
		CHECK_EQ(Reason("#out:" + reason, "#out:"), reason);
		CHECK_EQ(Reason(reason, "#out:"), reason);
		CHECK(!PeerAbsent(reason));
	}
	for (const std::string reason : {"the host is no longer in that game", "is not in the game either"}) {
		const auto why = Reason("#out:" + reason, "#out:");
		CHECK(PeerAbsent(why));
		CHECK_EQ(why, reason);
	}
	CHECK_EQ(Reason("#out:", "#out:"), std::string("could not contact the host"));
	CHECK(!PeerAbsent(Reason("", "#out:")));

	std::set<uint64_t> asked{1};
	std::vector<std::pair<uint64_t, std::string>> pending{{2, "second"}, {3, "third"}, {2, "second"}};
	constexpr uint64_t me = 9;
	for (const auto *id : {"", "0", "9", "1", "2x", "-1", "18446744073709551616"})
		CHECK(!Redirect(id, me, asked, pending));
	CHECK_EQ(asked.size(), 1u);
	CHECK_EQ(pending.size(), 3u);
	CHECK_EQ(Redirect("2", me, asked, pending), 2ull);
	CHECK_EQ(pending.size(), 1u);
	if (!pending.empty()) CHECK_EQ(pending.front().first, 3ull);
	CHECK_EQ(Redirect("3", me, asked, pending), 3ull);
	CHECK(pending.empty());
	CHECK(!Redirect("1", me, asked, pending));
	CHECK(!Redirect("2", me, asked, pending));
	CHECK(!Redirect("3", me, asked, pending));
	for (uint64_t id = 4; id <= 8; ++id) CHECK_EQ(Redirect(std::to_string(id), me, asked, pending), id);
	CHECK(!Redirect("10", me, asked, pending));
	return test::Summary("rejoindeny");
}
