// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Imperivm Liga Steam contributors
// Part of Imperivm Liga Steam. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#pragma once
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>

#include "core/leaguelastmatch.h"

namespace steamcard {
constexpr int RowHeight(bool team) { return team ? 94 : 56; }

// Older Steam rows can contain just one partial game or only season totals.
inline int Count(size_t entries, const LeagueLastMatch &last, const std::array<uint64_t, 2> &opponents)
{
	if (entries) return static_cast<int>(entries);
	return last.known || last.durationMs || last.partnerId || opponents[0] || opponents[1] ||
		!last.myCiv.empty() || !last.partnerCiv.empty() || !last.opponentCivs[0].empty() || !last.opponentCivs[1].empty() ? 1 : 0;
}

struct Columns {
	int nameX, nameW, timeX, timeW;
};

// The result and the duration stay readable even for names wider than the panel.
inline Columns Header(int w, int chipW, int clockW)
{
	const int timeW = (std::min)(w / 3, clockW + 4);
	const int nameX = chipW + 10;
	return {nameX, (std::max)(0, w - timeW - 8 - nameX), w - timeW, timeW};
}

struct Pair {
	int left, middle, right;
};

// Leave room for both civilizations. Give a short label's unused space to the long one.
inline Pair Civs(int w, int left, int right, int connector)
{
	const int middle = (std::min)(w, connector + 16);
	const int room = w - middle;
	const int share = (std::min)(left, room - (std::min)(right, room / 2));
	return {share, middle, (std::min)(right, room - share)};
}
}
