// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 THIONG
// Part of Imperivm Liga Steam. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#include "core/workers.h"

#define NOMINMAX
#include <windows.h>

#include <algorithm>
#include <cstdint>
#include <thread>

unsigned Workers::ProcessorsFor(unsigned reported, std::uintptr_t affinity)
{
	// Windows can return an empty mask for a process spanning processor groups.
	if (!affinity) return reported;
	unsigned allowed = 0;
	for (; affinity; affinity &= affinity - 1) allowed++;
	return reported ? std::min(reported, allowed) : allowed;
}

unsigned Workers::DetectProcessors()
{
	DWORD_PTR processMask = 0, systemMask = 0;
	if (!GetProcessAffinityMask(GetCurrentProcess(), &processMask, &systemMask)) processMask = 0;
	return ProcessorsFor(std::thread::hardware_concurrency(), processMask);
}
