// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 THIONG
// Part of Imperivm Liga Steam. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#include "check.h"

#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <future>
#include <new>
#include <thread>
#include <vector>

#include "core/workers.h"

namespace {
void ProcessorLimits()
{
	CHECK_EQ(Workers::ProcessorsFor(0, 0), 0u);
	CHECK_EQ(Workers::ProcessorsFor(8, 0), 8u);
	CHECK_EQ(Workers::ProcessorsFor(0, 0x81u), 2u);
	CHECK_EQ(Workers::ProcessorsFor(16, 0x80000000u), 1u);
	CHECK_EQ(Workers::ProcessorsFor(32, 0x80000001u), 2u);
	CHECK_EQ(Workers::ProcessorsFor(16, 0x2222u), 4u);
	CHECK_EQ(Workers::ProcessorsFor(64, 0xffffffffu), 32u);
	CHECK_EQ(Workers::ProcessorsFor(2, 0xffu), 2u);
	CHECK_EQ(Workers::ProcessorsFor(64, ~std::uintptr_t{0}), static_cast<unsigned>(sizeof(std::uintptr_t) * 8));
	CHECK_EQ(Workers::HelpersFor(16, 7, Workers::ProcessorsFor(16, 0x80u)), 0);
	CHECK_EQ(Workers::HelpersFor(16, 7, Workers::ProcessorsFor(16, 0x81u)), 1);
}

void HelperLimits()
{
	CHECK_EQ(Workers::HelpersFor(64, 7, 0), 0);
	CHECK_EQ(Workers::HelpersFor(64, 7, 1), 0);
	CHECK_EQ(Workers::HelpersFor(64, 7, 2), 1);
	CHECK_EQ(Workers::HelpersFor(64, 7, 4), 2);
	CHECK_EQ(Workers::HelpersFor(64, 7, 8), 6);
	CHECK_EQ(Workers::HelpersFor(64, 7, 16), 7);
	CHECK_EQ(Workers::HelpersFor(64, 3, 16), 3);
	CHECK_EQ(Workers::HelpersFor(64, 32, 32), 8);
	CHECK_EQ(Workers::HelpersFor(64, 0, 16), 0);
	CHECK_EQ(Workers::HelpersFor(0, 3, 16), 0);
	CHECK_EQ(Workers::HelpersFor(1, 3, 16), 0);
	CHECK_EQ(Workers::HelpersFor(2, 3, 16), 1);
	CHECK_EQ(Workers::HelpersFor(3, 7, 16), 2);
}

// Each part once, and all of them done when it comes back.
void EachOnce()
{
	Workers workers(3);
	int wrong = 0;
	for (int round = 0; round < 20000; round++) {
		const int parts = round % 23;
		int done[23] = {};
		workers.Run(parts, [&](int i) { done[i]++; });
		for (int i = 0; i < 23; i++) wrong += done[i] != (i < parts ? 1 : 0);
	}
	CHECK_EQ(wrong, 0);
}

void Alone()
{
	Workers none(0);
	int sum = 0;
	none.Run(5, [&](int i) { sum += i; });
	CHECK_EQ(sum, 10);
	// Never asked: no thread made, and nothing to wait for.
	Workers unused(3);
}

void ReuseAfterFailure()
{
	Workers workers(1);
	const auto caller = std::this_thread::get_id();
	for (bool callerFails : {true, false}) {
		std::promise<void> second;
		auto ready = second.get_future();
		bool paired = false, caught = false;
		std::atomic<bool> finished{false};
		try {
			workers.Run(2, [&](int i) {
				if (i == 0) {
					// A single-processor run has no helper to claim the other part.
					paired = ready.wait_for(std::chrono::milliseconds(250)) == std::future_status::ready;
					if (!paired) throw std::bad_alloc();
				}
				else second.set_value();
				if ((std::this_thread::get_id() == caller) == callerFails) throw std::bad_alloc();
				std::this_thread::sleep_for(std::chrono::milliseconds(2));
				finished = true;
			});
		}
		catch (const std::bad_alloc &) {
			caught = true;
		}
		CHECK(caught);
		CHECK(!paired || finished.load());
		std::atomic<int> done{0};
		workers.Run(32, [&](int) { done++; });
		CHECK_EQ(done.load(), 32);
	}
}

void Cost()
{
	Workers workers(3);
	std::atomic<int> sum{0};
	const auto start = std::chrono::steady_clock::now();
	for (int i = 0; i < 5000; i++) workers.Run(8, [&](int k) { sum += k; });
	const double us = std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - start).count() / 5000;
	printf("workers: %.1f us for eight empty parts\n", us);
	CHECK_EQ(sum.load(), 5000 * 28);
}
}

int main()
{
	ProcessorLimits();
	HelperLimits();
	EachOnce();
	Alone();
	ReuseAfterFailure();
	Cost();
	return test::Summary("workers");
}
