// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Imperivm Liga Steam contributors
// Part of Imperivm Liga Steam. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.

#pragma once
#include <cstdint>

namespace turns {
enum class DuelDecision { Wait, PreserveResult, Surrender, Abandoned, NoPause, Timeout };

// The turn clock is stopped while the survivor waits. A failed transfer
// returns to the original deadline, even when it fails after the cutoff.
class DuelWait {
public:
	void Start(uint64_t now)
	{
		if (active_) return;
		active_ = true;
		start_ = now;
	}

	bool Active() const { return active_; }
	bool Reloading() const { return reloading_; }

	unsigned SecondsLeft(uint64_t now) const
	{
		const auto elapsed = now - start_;
		if (!active_ || elapsed >= kWaitMs) return 0;
		return static_cast<unsigned>((kWaitMs - elapsed + 999) / 1000);
	}

	bool Expired(uint64_t now) const { return active_ && !reloading_ && !SecondsLeft(now); }

	DuelDecision Resolve(uint64_t now, bool bothPlaying, bool rivalSurrendered, bool rivalQuit, bool reconnectPause)
	{
		if (rivalSurrendered) return DuelDecision::Surrender;
		if (!bothPlaying) return DuelDecision::PreserveResult;
		if (rivalQuit) return DuelDecision::Abandoned;
		if (!reconnectPause) return DuelDecision::NoPause;
		Start(now);
		return Expired(now) ? DuelDecision::Timeout : DuelDecision::Wait;
	}

	bool BeginReload(uint64_t now)
	{
		if (reloading_ || !SecondsLeft(now)) return false;
		reloading_ = true;
		return true;
	}

	void CancelReload() { reloading_ = false; }

private:
	static constexpr uint64_t kWaitMs = 120000;
	uint64_t start_ = 0;
	bool active_ = false, reloading_ = false;
};
}
