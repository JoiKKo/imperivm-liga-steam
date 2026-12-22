// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 THIONG
// Part of Imperivm Liga Steam. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#include "core/framepace.h"

int64_t FrameInterval(int64_t freq, int fps)
{
	return fps > 0 && freq > 0 ? (freq + fps / 2) / fps : 0;
}

unsigned FramePrepareMs(int64_t deadline, int64_t now, int64_t freq, int64_t lastDraw)
{
	if (freq <= 0 || deadline <= now) return 0;
	// Allow 6 ms for drawing and scheduler jitter. A slow draw starts the next frame earlier.
	const int64_t margin = freq / 1000;
	const int64_t budget = lastDraw > 4 * margin ? lastDraw + 2 * margin : 6 * margin;
	const int64_t left = deadline - now;
	if (left <= budget) return 0;
	const int64_t ms = (left - budget) * 1000 / freq;
	return ms < 16 ? static_cast<unsigned>(ms) : 16;
}

int64_t FrameAfterPresent(int64_t deadline, int64_t shown, int64_t interval)
{
	if (interval <= 0) return 0;
	return deadline - shown < (interval + 1) / 2 ? shown + interval : deadline;
}

unsigned FrameWakeMs(int fps, bool world)
{
	// Reserve 4 ms of the world's 16 ms step for drawing. A high cap should not
	// wake the GPU every 4 ms just to wait for the next update of a quiet HUD.
	if (!world || fps <= 60) return 16;
	const int budget = 1000 / fps;
	return budget > 12 ? static_cast<unsigned>(budget) : 12;
}

unsigned FrameRestMs(unsigned elapsed, bool background, bool idle)
{
	const unsigned interval = background ? 33 : idle ? 16 : 0;
	return elapsed < interval ? interval - elapsed : 0;
}

int64_t FramePaceWait(int64_t &deadline, int64_t now, int64_t interval)
{
	if (interval <= 0) {
		deadline = 0;
		return 0;
	}
	if (deadline == 0 || now - deadline >= interval) deadline = now;
	const int64_t wait = deadline > now ? deadline - now : 0;
	deadline += interval;
	return wait;
}
