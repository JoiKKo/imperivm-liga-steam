// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Imperivm Liga Steam contributors
// Part of Imperivm Liga Steam. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#pragma once
#include <cstdint>

namespace telemetry {
// One uninterrupted second of foreground play. Never fold a covered or
// occluded frame into the next sample, even across a 32-bit clock wrap.
struct FrameSample {
	unsigned phase = 0, start = 0, frames = 0;

	unsigned Present(unsigned now, unsigned visiblePhase, bool newPicture = true)
	{
		if (phase != visiblePhase) {
			*this = {visiblePhase, now, 0};
			return 0;
		}
		if (!phase) return 0;
		if (newPicture) ++frames;
		const unsigned elapsed = now - start;
		if (elapsed < 1000) return 0;
		const auto result = static_cast<unsigned>((uint64_t(frames) * 1000 + elapsed / 2) / elapsed);
		const unsigned rate = frames && !result ? 1 : result;
		*this = {phase, now, 0};
		return rate;
	}
};

struct PacketSilence {
	unsigned start = 0, since = 0;
	bool active = false, silent = false;

	// Packet timestamps belong to the transport and can predate the match.
	// Return the length of a new or resolved silence only at its boundary.
	unsigned Observe(unsigned now, int quiet)
	{
		if (quiet < 0) {
			*this = {};
			return 0;
		}
		if (!active) {
			start = now;
			active = true;
		}
		const unsigned age = static_cast<unsigned>(quiet);
		const unsigned duration = age < now - start ? age : now - start;
		if (duration >= 3000) {
			if (silent) return 0;
			silent = true;
			since = now - duration;
			return duration;
		}
		if (!silent) return 0;
		silent = false;
		return now - since;
	}
};
}
