// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 THIONG
// Part of Imperivm Liga Steam. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#include "check.h"

#include "core/framepace.h"

static void Interval()
{
	CHECK(FrameInterval(600, 60) == 10);
	CHECK(FrameInterval(10000000, 144) == 69444);
	CHECK(FrameInterval(10000000, 0) == 0);
	CHECK(FrameInterval(0, 60) == 0);
}

static void Pace()
{
	int64_t deadline = 0;
	CHECK(FramePaceWait(deadline, 100, 10) == 0);
	CHECK(deadline == 110);
	CHECK(FramePaceWait(deadline, 103, 10) == 7);
	CHECK(deadline == 120);
	CHECK(FramePaceWait(deadline, 120, 10) == 0);
	// A little late: the next one keeps the beat, so the average stays at the limit.
	CHECK(FramePaceWait(deadline, 135, 10) == 0);
	CHECK(deadline == 140);
	CHECK(FramePaceWait(deadline, 141, 10) == 0);
	CHECK(deadline == 150);
	// Late by a whole interval: start again from now.
	CHECK(FramePaceWait(deadline, 170, 10) == 0);
	CHECK(deadline == 180);
	CHECK(FramePaceWait(deadline, 171, 10) == 9);
	// No limit.
	CHECK(FramePaceWait(deadline, 172, 0) == 0);
	CHECK(deadline == 0);
}

static void Prepare()
{
	const int64_t freq = 10000000;
	const int64_t step = FrameInterval(freq, 60);
	const int64_t start = 10000000000LL;
	CHECK(FramePrepareMs(0, start, freq, 0) == 0);
	CHECK(FramePrepareMs(start, start, freq, 0) == 0);
	CHECK(FramePrepareMs(start, start + 1, freq, 0) == 0);
	CHECK(FramePrepareMs(start + step, start, 0, 0) == 0);
	CHECK(FramePrepareMs(start + step, start, freq, 12000) == 10);
	CHECK(FramePrepareMs(start + step, start + 20000, freq, 90000) == 3);
	CHECK(FramePrepareMs(start + step, start + 50000, freq, 90000) == 0);
	CHECK(FramePrepareMs(start + step, start, freq, step) == 0);
	CHECK(FramePrepareMs(start + 2 * step, start, freq, 0) == 16);
	for (int fps = 30; fps <= 60; fps += 30) {
		const int64_t interval = FrameInterval(freq, fps);
		int64_t deadline = start + interval;
		int64_t now = start;
		for (int n = 0; n < 120; n++) {
			// Alternate between an immediate HUD update and a full timeout.
			if (n % 2) now += FramePrepareMs(deadline, now, freq, 60000) * (freq / 1000);
			now += 60000;
			now += FramePaceWait(deadline, now, interval);
			CHECK(now == start + (n + 1) * interval);
			now += (n % 3) * 10000;
		}
	}
}

static void AfterPresent()
{
	CHECK(FrameAfterPresent(200, 101, 0) == 0);
	CHECK(FrameAfterPresent(200, 101, 100) == 200);
	CHECK(FrameAfterPresent(200, 150, 100) == 200);
	CHECK(FrameAfterPresent(200, 151, 100) == 251);
	CHECK(FrameAfterPresent(200, 240, 100) == 340);
	const int64_t interval = FrameInterval(1000000, 60);
	int64_t deadline = interval;
	CHECK(FramePaceWait(deadline, 12000, interval) == interval - 12000);
	// A timer wake and Present took the frame to 29.781 ms. The old deadline left 3.553 ms.
	deadline = FrameAfterPresent(deadline, 29781, interval);
	CHECK(deadline == 29781 + interval);
	CHECK(FramePaceWait(deadline, 30781, interval) == interval - 1000);
}

static void Rest()
{
	CHECK(FrameWakeMs(0, true) == 16);
	CHECK(FrameWakeMs(30, true) == 16);
	CHECK(FrameWakeMs(60, true) == 16);
	CHECK(FrameWakeMs(120, false) == 16);
	CHECK(FrameWakeMs(75, true) == 13);
	CHECK(FrameWakeMs(120, true) == 12);
	CHECK(FrameWakeMs(144, true) == 12);
	CHECK(FrameWakeMs(240, true) == 12);
	CHECK(FrameWakeMs(1000, true) == 12);
	CHECK(FrameRestMs(0, false, false) == 0);
	CHECK(FrameRestMs(4, false, true) == 12);
	CHECK(FrameRestMs(16, false, true) == 0);
	CHECK(FrameRestMs(10, true, false) == 23);
	CHECK(FrameRestMs(40, true, true) == 0);
	CHECK(FrameRestMs(5u - 0xfffffffdu, true, true) == 25);
}

static void Average()
{
	// Asked as soon as each image is shown, 60 per second come out of any faster loop.
	int64_t deadline = 0, now = 0;
	int shown = 0;
	const int64_t interval = FrameInterval(1000000, 60);
	while (now < 1000000) {
		now += FramePaceWait(deadline, now, interval);
		shown++;
		now += 1000;
	}
	CHECK(shown >= 59 && shown <= 61);
}

int main()
{
	Interval();
	Pace();
	Prepare();
	AfterPresent();
	Rest();
	Average();
	return test::Summary("framepace");
}
