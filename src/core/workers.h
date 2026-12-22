// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 THIONG
// Part of Imperivm Liga Steam. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#pragma once
#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <exception>
#include <mutex>
#include <system_error>
#include <thread>
#include <type_traits>

// A few threads that help the one that asks with a short piece of work in parts. It does the parts too, and all of them when no thread
// wakes in time, so it never takes longer than alone by more than a wake-up. One thread asks, always the same.
class Workers {
public:
	explicit Workers(int helpers) : wanted_(helpers) {}
	Workers(const Workers &) = delete;
	Workers &operator=(const Workers &) = delete;
	~Workers()
	{
		{
			std::lock_guard<std::mutex> lock(lock_);
			over_ = true;
		}
		wake_.notify_all();
		for (int i = 0; i < helpers_; i++) threads_[i].join();
	}

	static unsigned ProcessorsFor(unsigned reported, std::uintptr_t affinity);

	// The caller takes a part too. Leave room for the renderer on machines with more than two logical processors.
	static int HelpersFor(int parts, int wanted, unsigned processors)
	{
		if (parts <= 1 || wanted <= 0 || processors <= 1) return 0;
		const unsigned spare = processors > 2 ? processors - 2 : 1;
		const int limit = static_cast<int>((std::min)(spare, static_cast<unsigned>(kMost)));
		return (std::min)({wanted, parts - 1, limit});
	}

	// part(i) for each i below `parts`, in any order and at once; back when all are done.
	template <class Part> void Run(int parts, Part &&part)
	{
		const int count = parts > 1 ? Start(parts) : 0;
		if (!count) {
			for (int i = 0; i < parts; i++) part(i);
			return;
		}
		Job job;
		job.parts = parts;
		job.with = &part;
		job.call = [](void *with, int i) { (*static_cast<std::remove_reference_t<Part> *>(with))(i); };
		{
			std::lock_guard<std::mutex> lock(lock_);
			job_ = &job;
			serial_++;
		}
		if (count == helpers_) wake_.notify_all();
		else {
			for (int i = 0; i < count; i++) wake_.notify_one();
		}
		Work(job);
		{
			std::unique_lock<std::mutex> lock(lock_);
			// Even on failure the helpers must release the stack job before the caller unwinds.
			job_ = nullptr;
			done_.wait(lock, [&] { return inside_ == 0; });
		}
		if (job.failure) std::rethrow_exception(job.failure);
	}

private:
	static const int kMost = 8;
	static unsigned DetectProcessors();
	struct Job {
		std::atomic<int> next{0};
		std::exception_ptr failure;
		int parts = 0;
		void *with = nullptr;
		void (*call)(void *with, int i) = nullptr;
	};

	void Work(Job &job)
	{
		try {
			for (int i = job.next++; i < job.parts; i = job.next++) job.call(job.with, i);
		}
		catch (...) {
			job.next = job.parts;
			std::lock_guard<std::mutex> lock(lock_);
			if (!job.failure) job.failure = std::current_exception();
		}
	}

	// With the first work, not with the object: one that is a global is made while the DLL loads.
	int Start(int parts)
	{
		static const unsigned processors = DetectProcessors();
		const int count = HelpersFor(parts, wanted_, processors);
		while (helpers_ < count) {
			try {
				threads_[helpers_] = std::thread([this] { Help(); });
			}
			catch (const std::system_error &) {
				wanted_ = helpers_;
				return helpers_;
			}
			helpers_++;
		}
		return count;
	}

	void Help()
	{
		unsigned seen = 0;
		std::unique_lock<std::mutex> lock(lock_);
		for (;;) {
			wake_.wait(lock, [&] { return over_ || (job_ && serial_ != seen); });
			if (over_) return;
			seen = serial_;
			Job &job = *job_;
			inside_++;
			lock.unlock();
			Work(job);
			lock.lock();
			if (--inside_ == 0) done_.notify_one();
		}
	}

	std::mutex lock_;
	std::condition_variable wake_, done_;
	std::thread threads_[kMost];
	Job *job_ = nullptr;
	unsigned serial_ = 0;
	int wanted_, helpers_ = 0, inside_ = 0;
	bool over_ = false;
};
