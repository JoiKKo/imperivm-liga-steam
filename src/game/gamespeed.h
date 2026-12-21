#pragma once
// SPDX-License-Identifier: GPL-3.0-or-later
#include <cstddef>
#include <cstdio>
#include <cstring>

namespace gamespeed {

// The options slider presents a pace of 1000 as 100 % and rounds to steps of five.
constexpr int Percent(int pace)
{
	return (pace / 10 + 2) / 5 * 5;
}

inline void AppendToClock(char *text, size_t capacity, int pace)
{
	// The last slider step produces 3001 before the game clamps it to 3000.
	if (!text || !capacity || !*text || pace < 700 || pace > 3001) return;
	const size_t used = strnlen(text, capacity);
	char suffix[12];
	const int length = std::snprintf(suffix, sizeof(suffix), "  (%d%%)", Percent(pace));
	if (length > 0 && static_cast<size_t>(length) < capacity - used) {
		std::memcpy(text + used, suffix, length + 1);
	}
}

}
