// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 THIONG
// Part of Imperivm Liga Steam. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#pragma once

// The ticks of the match up to `target`, as CVXGameTimer::RunTicksUpTo (`run`) does, but no longer than a few milliseconds at once: the rest
// are run in the next updates, with the screen drawn between them. The ticks, their order and the turn of each order are the same.
void RunTicksInParts(void(__fastcall *run)(void *timer, void *edx, unsigned target), void *timer, unsigned target);

// Fast playback can span many changes to passable tiles in a single call.
// Keep the same per-tick preparation as the players, without holding the turn
// at the live frame budget. The spectator controls its own time window.
template<class Prepare, class Run>
void ReplayTicksUntil(const unsigned &tick, unsigned target, Prepare prepare, Run run)
{
	if (target <= tick) {
		run(target);
		return;
	}
	while (tick < target) {
		const unsigned before = tick;
		prepare();
		run(before + 1);
		if (tick <= before) break;
	}
}

void RunReplayTicks(void(__fastcall *run)(void *timer, void *edx, unsigned target), void *timer, void *edx, unsigned target);
