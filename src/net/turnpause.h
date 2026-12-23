// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Imperivm Resurrected contributors
// Part of Imperivm Liga Steam. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#pragma once
#include "net/transportstart.h"
#include "net/turnqueue.h"

#include <cstring>

namespace turns {
inline bool CapturePause(char *transport, unsigned seat, bool paused, Input &out)
{
	transportstart::PauseRequest request;
	std::memcpy(&request, transport + 0x3f8, sizeof request);
	if (!request.toggle) return false;
	// AdvanceTick would otherwise carry the toggle in this computer's packet alone.
	transportstart::SetRequest(transport, {});
	out = {seat, 0, 0, paused ? (request.notice ? "R" : "r") : (request.notice ? "P" : "p")};
	return true;
}

inline bool ApplyPause(char *transport, const Frame &frame, unsigned local, bool paused)
{
	// The engine toggles at most once after running the turn's orders. A second
	// request for the same state, even in a later frame, must not undo the first.
	transportstart::PauseRequest request{};
	for (const Input &in : frame.inputs) {
		if (!IsPause(in)) continue;
		const char code = in.packet[0];
		if (paused == (code == 'P' || code == 'p')) continue;
		request.toggle = 1;
		if (in.seat == local && (code == 'P' || code == 'R')) request.notice = 1;
	}
	if (!request.toggle) return false;
	std::memcpy(transport + 0x90, &request, sizeof request);
	return true;
}

// The final two native packets have been decoded, but AdvanceTick has not
// tested their pause bits yet. Fold each into its corresponding local slot.
template<typename Flags>
inline void CarryNativePauses(char *transport, unsigned remote, Flags flags)
{
	for (unsigned offset : {0x7cu, 0x54u}) {
		unsigned tick;
		std::memcpy(&tick, transport + offset, sizeof tick);
		for (unsigned seat = 0; seat < kSeats; ++seat) {
			if ((remote & (1u << seat)) && (flags(seat, tick) & 1)) {
				transportstart::PauseRequest local;
				std::memcpy(&local, transport + offset + 0x14, sizeof local);
				if (!local.toggle) {
					local = {1, 0};
					std::memcpy(transport + offset + 0x14, &local, sizeof local);
				}
				break;
			}
		}
	}
}
}
