// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Imperivm Resurrected contributors
// Part of Imperivm Liga Steam. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#pragma once

#include "net/turnqueue.h"

namespace turns {
// CVXTimer's real-time window immediately after a native turn. Never adjust
// a partly elapsed window, a wrapping timer or an unexpected duration.
struct LocalWindow {
	unsigned sampled, from, until, delay;

	unsigned RecoveryAdvance(unsigned queued, bool paused) const
	{
		if (!queued || paused || sampled != from || until <= from || delay > kStepMs || until - from != kStepMs + delay) return 0;
		// Keep light jitter at 2x. With seconds of frames already received,
		// shorten only the local wait, never the simulation step or input delay.
		if (queued >= kWindow / 2) return kStepMs * 3 / 4;
		if (queued >= kWindow / 8) return kStepMs * 2 / 3;
		return kStepMs / 2;
	}
};
}

namespace rejoin_impl {
// Game thread only. Natural paints and input keep running during recovery.
bool TurnRecovering(const void *game);
}
