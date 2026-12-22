// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 JoiKKo
// Part of Imperivm Liga Steam. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#pragma once
#include <algorithm>
#include <cstddef>
#include <cstdint>

namespace mpui_impl {
constexpr uint64_t kLeagueChatLog = UINT64_MAX;
constexpr uint64_t kRoomsChatLog = UINT64_MAX - 1;

struct ChatPosition {
	int scroll = 0, wheelRest = 0;
	uint64_t readThrough = 0;

	void Bottom() { scroll = wheelRest = 0; }

	// Public feeds number their retained messages consecutively. Track the first visible row and its
	// offset, since a new message can evict an old one without changing the total height at all.
	template<class Rows>
	void Place(const Rows &rows, int total, int height, uint64_t tail, uint64_t session, bool visible)
	{
		if (rows.empty() || generation != session || tail < lastSerial) *this = {};
		generation = session;
		const int limit = (std::max)(0, total - height);
		const uint64_t first = tail >= rows.size() ? tail - rows.size() + 1 : 0;
		if (scroll > 0) {
			if (session && anchor) {
				const int delta = scroll - lastScroll;
				if (anchor < first || anchor - first >= rows.size()) scroll = limit;
				else scroll = limit - rows[static_cast<size_t>(anchor - first)].y - inset + delta;
			}
			else scroll += (std::max)(0, total - lastTotal);
		}
		scroll = std::clamp(scroll, 0, limit);
		anchor = 0;
		if (session && scroll > 0 && first) {
			const int top = limit - scroll;
			size_t i = 0;
			while (i + 1 < rows.size() && rows[i + 1].y <= top) ++i;
			anchor = first + i;
			inset = top - rows[i].y;
		}
		if (visible && !scroll) readThrough = tail;
		lastTotal = total;
		lastScroll = scroll;
		lastSerial = tail;
	}

private:
	uint64_t generation = 0, lastSerial = 0, anchor = 0;
	int lastTotal = 0, lastScroll = 0, inset = 0;
};

struct ChatPositions {
	uint64_t room = 0;
	ChatPosition league, rooms, match;

	ChatPosition &Current()
	{
		if (room == kLeagueChatLog) return league;
		if (room == kRoomsChatLog) return rooms;
		return match;
	}

	ChatPosition &Select(uint64_t channel)
	{
		if (channel != kLeagueChatLog && channel != kRoomsChatLog && channel != matchId) {
			match = {};
			matchId = channel;
		}
		room = channel;
		return Current();
	}

private:
	uint64_t matchId = 0;
};
}
