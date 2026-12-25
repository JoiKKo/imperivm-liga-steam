// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Imperivm Liga Steam contributors
// Part of Imperivm Liga Steam. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#pragma once

// The x86 formation code divides each stride by its duration with x87, accumulates
// in float and truncates the scaled average. A renderer's precision or rounding
// mode can change that last integer. Keep the Windows x86 CRT mode during play.
class SimulationPrecision {
public:
	SimulationPrecision() noexcept : saved_(Control())
	{
		const auto simulation = static_cast<unsigned short>((saved_ & ~0x0f00u) | 0x0200u);
		modes_ |= 1u << ((saved_ >> 8) & 15);
		if (simulation != saved_) Set(simulation);
	}
	~SimulationPrecision() noexcept
	{
		if (Control() != saved_) Set(saved_);
	}
	SimulationPrecision(const SimulationPrecision &) = delete;
	SimulationPrecision &operator=(const SimulationPrecision &) = delete;

	// Diagnostic only. Bit (rounding * 4 + precision) for each incoming
	// x87 mode since the last local snapshot on this simulation thread.
	static unsigned TakeModes() noexcept
	{
		const auto modes = modes_;
		modes_ = 0;
		return modes;
	}

private:
	inline static thread_local unsigned modes_ = 0;
	static unsigned short Control() noexcept
	{
		unsigned short wordValue;
		__asm fnstcw wordValue
		return wordValue;
	}
	static void Set(unsigned short wordValue) noexcept
	{
		__asm fldcw wordValue
	}
	unsigned short saved_;
};
