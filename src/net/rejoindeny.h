// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Imperivm Resurrected contributors
// Part of Imperivm Liga Steam. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#pragma once
#include <algorithm>
#include <charconv>
#include <cstdint>
#include <set>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

namespace rejoindeny {
inline std::string Reason(std::string_view wire, std::string_view prefix)
{
	if (wire.substr(0, prefix.size()) == prefix) wire.remove_prefix(prefix.size());
	return wire.empty() ? "could not contact the host" : std::string(wire);
}

// Older hosts used #out: both for absent peers and for final decisions on the returning player.
inline bool PeerAbsent(std::string_view reason)
{
	return reason == "the host is no longer in that game" || reason == "is not in the game either";
}

inline uint64_t Redirect(std::string_view id, uint64_t me, std::set<uint64_t> &asked,
	std::vector<std::pair<uint64_t, std::string>> &remaining)
{
	if (id.empty() || asked.size() >= 8) return 0;
	uint64_t owner = 0;
	const auto end = id.data() + id.size();
	const auto parsed = std::from_chars(id.data(), end, owner);
	if (parsed.ec != std::errc{} || parsed.ptr != end || !owner || owner == me || !asked.insert(owner).second) return 0;
	// A later timeout must not select the same owner from the saved list.
	remaining.erase(std::remove_if(remaining.begin(), remaining.end(), [owner](const auto &p) {
		return p.first == owner;
	}), remaining.end());
	return owner;
}
}
