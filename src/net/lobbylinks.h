// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Imperivm Liga Steam contributors
// Part of Imperivm Liga Steam. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#pragma once
#include <cstdint>
#include <map>
#include <utility>
#include <vector>

namespace lobbylinks {
// A VNet datagram needs two 16-bit ports. A single byte never reaches a game socket or counts as game activity.
inline constexpr uint8_t kPulse = 0;

class Schedule {
	struct Pulse {
		uint64_t at;
		bool sent;
	};

public:
	template<class Send>
	void Update(uint64_t lobby, const std::vector<std::pair<uint64_t, int>> &peers, bool countdown, uint64_t now, Send send)
	{
		if (!lobby || lobby != lobby_) last_.clear();
		lobby_ = lobby;
		if (!lobby) return;
		std::map<uint64_t, Pulse> next;
		for (const auto &p : peers) {
			if (!p.first || p.second <= 0 || next.count(p.first)) continue;
			const auto it = last_.find(p.first);
			// Steam may deliver several lobby callbacks before the next periodic update.
			if (it != last_.end() && now - it->second.at < (countdown || !it->second.sent ? 1000u : 30000u)) next.insert(*it);
			else next.emplace(p.first, Pulse{now, send(p.first)});
		}
		last_.swap(next);
	}

private:
	uint64_t lobby_ = 0;
	std::map<uint64_t, Pulse> last_;
};
}
