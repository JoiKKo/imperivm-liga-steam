// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 THIONG
// Part of Imperivm Liga Steam. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#pragma once
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <optional>
#include <string>
#include <vector>

struct SpectatorRecord {
	uint32_t first = 0, count = 0, firstTick = 0, lastTick = 0;
	std::string bytes;
};

enum class SpectatorBatchKind { Snapshot, Ticks, FinalTicks };

struct SpectatorBatch {
	size_t end;
	uint32_t clock;
};

constexpr size_t kSpectatorTickBytes = 192 * 1024;
constexpr size_t kSpectatorSnapshotBytes = 64 * 1024 * 1024;
constexpr size_t kBucketSize = 0xf8;

inline size_t SpectatorBucketCount(uintptr_t begin, uintptr_t end)
{
	if (!begin || end <= begin || (end - begin) % kBucketSize) return 0;
	return (end - begin) / kBucketSize;
}

// Keep complete buckets together. If a batch is too large, serialize a shorter
// prefix and leave the remaining orders for the next capture.
template<class Write>
inline size_t CaptureSpectatorPrefix(size_t count, std::string &bytes, Write write)
{
	while (count) {
		bytes.clear();
		if (!write(count, bytes) || bytes.empty()) break;
		if (bytes.size() <= kSpectatorTickBytes) return count;
		count /= 2;
	}
	bytes.clear();
	return 0;
}

// A command is replayed at its tick. Once the viewer runs past it, appending the command is too late.
inline uint32_t SpectatorClockBefore(uint32_t clock, uint32_t nextTick)
{
	return nextTick ? (std::min)(clock, nextTick - 1) : 0;
}

inline uint32_t SpectatorAdvance(uint32_t current, uint32_t delta, uint32_t speed, uint32_t limit)
{
	if (current >= limit) return current;
	return current + static_cast<uint32_t>((std::min<uint64_t>)(limit - current, uint64_t(delta) * speed));
}

// Only accelerate the part before the recorded end. The game still needs its
// normal update at the end of a saved replay to finish playback.
inline uint32_t ReplayTarget(uint32_t current, uint32_t target, uint32_t speed, uint32_t end)
{
	if (!speed || target <= current) return current;
	if (end && target >= end) return target;
	return SpectatorAdvance(current, target - current, speed, end ? end : UINT32_MAX);
}

// Keep logging every mismatch. Warn the viewer once, after a persistent
// position mismatch, when the catch-up screen has gone away.
inline bool ReplayInitialMismatch(unsigned bucket, unsigned mask)
{
	return bucket == 0 && (mask & 3u) == 3u;
}

struct SpectatorPositionWarning {
	unsigned consecutive = 0;
	bool shown = false;

	void Observe(bool different) { consecutive = different ? consecutive + 1 : 0; }
	bool Take(bool covered, bool initialMismatch = false)
	{
		if (shown || covered || (!initialMismatch && consecutive < 3)) return false;
		shown = true;
		return true;
	}
};

inline SpectatorBatch PlanSpectatorBatch(const std::vector<SpectatorRecord> &records, size_t start, uint32_t visible, SpectatorBatchKind kind)
{
	size_t end = start, bytes = 0;
	while (end < records.size()) {
		const SpectatorRecord &record = records[end];
		if (kind != SpectatorBatchKind::FinalTicks && record.lastTick > visible) break;
		if (kind != SpectatorBatchKind::Snapshot && end > start && (end - start >= 200 || bytes + record.bytes.size() > kSpectatorTickBytes)) break;
		bytes += record.bytes.size();
		++end;
	}
	return {end, end < records.size() ? SpectatorClockBefore(visible, records[end].firstTick) : visible};
}

inline bool ReadSpectatorWord(const std::string &data, size_t &pos, uint32_t &value)
{
	if (pos > data.size() || data.size() - pos < sizeof(value)) return false;
	std::memcpy(&value, data.data() + pos, sizeof(value));
	pos += sizeof(value);
	return true;
}

constexpr uint32_t kSpectatorPaused = 1u, kSpectatorReserveArmy = 2u;

inline uint32_t SpectatorTickFlags(bool paused, bool reserveArmy)
{
	return (paused ? kSpectatorPaused : 0u) | (reserveArmy ? kSpectatorReserveArmy : 0u);
}

struct SpectatorSnapshotHeader {
	uint32_t bytes = 0, buckets = 0, visible = 0;
	std::optional<bool> freeAttachment;
	bool reserveArmy = false;

	// The first snapshot may predate the takeover by coordinated turns.
	// Preserve the rule on delayed batches, retransmissions and rewinds.
	void ObserveTickFlags(uint32_t flags)
	{
		if (flags & kSpectatorReserveArmy) reserveArmy = true;
	}
};

inline std::string SpectatorSnapshotBegin(uint32_t bytes, uint32_t buckets, uint32_t visible, uint32_t clock, bool freeAttachment, bool reserveArmy = false)
{
	const uint32_t words[] = {bytes, buckets, visible, clock, freeAttachment ? 1u : 0u, reserveArmy ? 1u : 0u};
	return std::string(reinterpret_cast<const char *>(words), sizeof(words) - (reserveArmy ? 0 : sizeof(uint32_t)));
}

inline bool ReadSpectatorSnapshotBegin(const std::string &data, SpectatorSnapshotHeader &header)
{
	size_t pos = 0;
	SpectatorSnapshotHeader next;
	if (!ReadSpectatorWord(data, pos, next.bytes) || !next.bytes || !ReadSpectatorWord(data, pos, next.buckets) ||
		!ReadSpectatorWord(data, pos, next.visible)) return false;
	// Older snapshots end after the visible tick or the host's clock. Neither specifies attachment rules.
	uint32_t clock = 0, attachmentFlag = 0;
	if (pos < data.size() && !ReadSpectatorWord(data, pos, clock)) return false;
	if (pos < data.size()) {
		if (!ReadSpectatorWord(data, pos, attachmentFlag) || attachmentFlag > 1) return false;
		next.freeAttachment = attachmentFlag != 0;
	}
	if (pos < data.size()) {
		uint32_t reserve = 0;
		if (!ReadSpectatorWord(data, pos, reserve) || reserve > 1 || pos != data.size()) return false;
		next.reserveArmy = reserve != 0;
	}
	header = next;
	return true;
}

enum class SpectatorReceive { Applied, Duplicate, Retry, Failed };

// A failed native append can leave some buckets in the game, so only retry at a known record boundary.
template<class Append>
SpectatorReceive ApplySpectatorBatch(const std::string &data, size_t pos, uint32_t first, uint32_t count, uint32_t clock,
	size_t &buckets, uint32_t &limit, Append append)
{
	if (first < buckets) return SpectatorReceive::Duplicate;
	if (first > buckets) return SpectatorReceive::Retry;
	for (uint32_t i = 0; i < count; ++i) {
		uint32_t len = 0;
		if (!ReadSpectatorWord(data, pos, len) || !len || len > data.size() - pos) return SpectatorReceive::Retry;
		const int n = append(data.substr(pos, len));
		if (n < 0) return SpectatorReceive::Failed;
		if (n == 0) return SpectatorReceive::Retry;
		buckets += static_cast<size_t>(n);
		pos += len;
	}
	limit = (std::max)(limit, clock);
	return SpectatorReceive::Applied;
}

inline bool ApplySpectatorEnd(const std::string &data, size_t buckets, bool awaitingResend, uint32_t &limit)
{
	size_t pos = 0;
	uint32_t clock = 0, expected = 0;
	if (!ReadSpectatorWord(data, pos, clock)) return false;
	// Older hosts send only the clock. Their last ticks packet must already cover it.
	if (pos == data.size()) return !awaitingResend && clock <= limit;
	if (!ReadSpectatorWord(data, pos, expected) || expected != buckets || pos != data.size()) return false;
	limit = (std::max)(limit, clock);
	return true;
}
