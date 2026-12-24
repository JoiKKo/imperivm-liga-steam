// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Imperivm Resurrected contributors
// Part of Imperivm Liga Steam. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#pragma once
#include "net/steamnet.h"

#include <cstdint>

namespace turns {
// An ACK can be the last one the host needs. A local cancellation after that
// point could cross the GO and leave everyone loading an unoccupied seat.
inline bool CanCancelReturn(bool coordinated, bool acknowledged, bool committed)
{
	return !committed && !(coordinated && acknowledged);
}

class ReloadHostWatch {
public:
	// A replacement owner alone is not proof of departure. Steam can change
	// ownership before the new owner has published a consistent lobby.
	bool Lost(const OnlineRoom &room, uint64_t host, uint64_t now)
	{
		if (!host || !room.id || !room.info.coordinatedTurns || !room.info.playing ||
			room.info.startedMs <= 0 || !room.info.owner || room.info.owner == host) return Clear();
		bool local = false, owner = false;
		for (const auto &m : room.members) {
			if (!m.id || m.id == host || m.owner != (m.id == room.info.owner)) return Clear();
			local |= m.me;
			owner |= m.owner;
		}
		if (!local || !owner) return Clear();
		if (host_ != host || lobby_ != room.id || match_ != room.info.startedMs || now < since_) {
			host_ = host;
			lobby_ = room.id;
			match_ = room.info.startedMs;
			since_ = now;
		}
		return now - since_ >= 3000;
	}

private:
	bool Clear()
	{
		host_ = 0;
		return false;
	}
	uint64_t host_ = 0, lobby_ = 0, since_ = 0;
	long long match_ = 0;
};
}
