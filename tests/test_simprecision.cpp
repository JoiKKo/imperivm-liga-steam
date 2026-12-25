// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Imperivm Liga Steam contributors
// Part of Imperivm Liga Steam. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#include "check.h"

#include <cstdio>

#include "core/simprecision.h"

namespace {
unsigned short ReadMode()
{
	unsigned short mode;
	__asm fnstcw mode
	return mode;
}

void ApplyMode(unsigned short mode)
{
	__asm fldcw mode
}

// Numeric model of the formation's x87 operations, with synthetic strides and
// durations. The 1+2+23+16 group sizes follow the dump at turn 8069.
__declspec(noinline) int FormationStride(int repetitions)
{
	float sum = 0;
	int count = 42, duration = 315;
	for (int i = 0; i < count; ++i) {
		int distance = i == 0 ? 96 : i < 3 ? 64 : i < 26 ? 80 : 48;
		int time = i == 0 ? 440 : i < 3 ? 330 : i < 26 ? 300 : 330;
		__asm {
			fild distance
			fidiv time
			fadd sum
			fstp sum
		}
	}
	double displacement;
	__asm {
		fld sum
		fidiv count
		fimul duration
		fstp displacement
	}
	return static_cast<int>(displacement) * repetitions;
}
}

int main()
{
	const unsigned short original = ReadMode();
	const auto mode = [&](int pc, int rc) { return static_cast<unsigned short>((original & ~0xf00) | pc | rc); };
	ApplyMode(mode(0, 0));
	const int low = FormationStride(1);
	ApplyMode(mode(0x200, 0));
	const int reference = FormationStride(1);
	ApplyMode(original);
	std::printf("unguarded single=%d double=%d\n", low, reference);
	CHECK_EQ(low, 68);
	CHECK_EQ(reference, 67);
	for (int pc : {0, 0x200, 0x300}) {
		for (int rc : {0, 0x400, 0x800, 0xc00}) {
			const auto outside = mode(pc, rc);
			ApplyMode(outside);
			{
				SimulationPrecision guard;
				CHECK_EQ(ReadMode(), mode(0x200, 0));
				for (int n = 1; n <= 256; ++n) {
					SimulationPrecision nested;
					CHECK_EQ(FormationStride(n), reference * n);
				}
				CHECK_EQ(ReadMode(), mode(0x200, 0));
			}
			CHECK_EQ(ReadMode(), outside);
			CHECK_EQ(SimulationPrecision::TakeModes(), (1u << ((pc | rc) >> 8)) | (1u << 2));
			CHECK_EQ(SimulationPrecision::TakeModes(), 0u);
			ApplyMode(original);
		}
	}
	return test::Summary("simprecision");
}
