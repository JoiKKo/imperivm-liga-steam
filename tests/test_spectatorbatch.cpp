// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 THIONG
// Part of Imperivm Liga Steam. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#include "check.h"
#include "net/spectatorbatch.h"

static std::string Word(uint32_t n)
{
	return std::string(reinterpret_cast<const char *>(&n), sizeof(n));
}

int main()
{
	CHECK_EQ(SpectatorBucketCount(0, kBucketSize), 0u);
	CHECK_EQ(SpectatorBucketCount(512, 0), 0u);
	CHECK_EQ(SpectatorBucketCount(512, 512 - kBucketSize), 0u);
	CHECK_EQ(SpectatorBucketCount(512, 512 + kBucketSize - 1), 0u);
	CHECK_EQ(SpectatorBucketCount(512, 512 + 2 * kBucketSize), 2u);
	// A host speed change can leave catch-up with less than the new buffer.
	// No playback rate can cross the last announced clock or rewind it.
	CHECK_EQ(SpectatorAdvance(98000, 750, 4, 100000), 100000u);
	CHECK_EQ(SpectatorAdvance(98000, 100, 4, 100000), 98400u);
	CHECK_EQ(SpectatorAdvance(100010, 750, 4, 100000), 100010u);
	CHECK_EQ(SpectatorAdvance(98000, 0x80000000u, 2, 100000), 100000u);
	CHECK_EQ(ReplayTarget(49193, 49361, 8, 71201), 50537u);
	CHECK_EQ(ReplayTarget(49361, 53000, 8, 71201), 71201u);
	CHECK_EQ(ReplayTarget(71201, 71202, 8, 71201), 71202u);
	CHECK_EQ(ReplayTarget(71201, 71202, 0, 71201), 71201u);
	CHECK_EQ(ReplayTarget(71201, 49193, 8, 0), 71201u);
	CHECK_EQ(ReplayTarget(0, 0x40000000u, 8, 0), UINT32_MAX);
	for (unsigned mask = 0; mask < 256; ++mask) {
		SpectatorPositionWarning first;
		first.Observe((mask & 1u) != 0);
		CHECK_EQ(first.Take(false, ReplayInitialMismatch(0, mask)), (mask & 3u) == 3u);
		CHECK(!ReplayInitialMismatch(1, mask));
		CHECK(!first.Take(false));
	}
	SpectatorPositionWarning warning;
	warning.Observe(true);
	warning.Observe(true);
	warning.Observe(false);
	warning.Observe(true);
	CHECK(!warning.Take(false));
	warning.Observe(true);
	CHECK(!warning.Take(false));
	warning.Observe(true);
	CHECK(!warning.Take(true));
	CHECK(warning.Take(false));
	warning.Observe(true);
	CHECK(!warning.Take(false));

	std::string bytes = "previous record";
	unsigned writeCalls = 0;
	CHECK_EQ(CaptureSpectatorPrefix(0, bytes, [&](size_t, std::string &) { ++writeCalls; return true; }), 0u);
	CHECK_EQ(writeCalls, 0u);
	CHECK(bytes.empty());
	CHECK_EQ(CaptureSpectatorPrefix(128, bytes, [&](size_t n, std::string &out) {
		CHECK(out.empty());
		++writeCalls;
		out.assign(n * 3072, 'x');
		return true;
	}), 64u);
	CHECK_EQ(writeCalls, 2u);
	CHECK_EQ(bytes.size(), kSpectatorTickBytes);
	CHECK_EQ(CaptureSpectatorPrefix(1, bytes, [](size_t, std::string &out) {
		out.assign(kSpectatorTickBytes + 1, 'x');
		return true;
	}), 0u);
	CHECK(bytes.empty());
	writeCalls = 0;
	CHECK_EQ(CaptureSpectatorPrefix(14, bytes, [&](size_t, std::string &out) {
		++writeCalls;
		out = "incomplete";
		return false;
	}), 0u);
	CHECK_EQ(writeCalls, 1u);
	CHECK(bytes.empty());

	const std::string legacy = Word(2000) + Word(2) + Word(900);
	SpectatorSnapshotHeader header;
	for (bool freeAttachment : {false, true}) {
		const std::string wire = SpectatorSnapshotBegin(2000, 2, 900, 1200, freeAttachment);
		CHECK_EQ(wire, legacy + Word(1200) + Word(freeAttachment ? 1 : 0));
		CHECK(ReadSpectatorSnapshotBegin(wire, header));
		CHECK_EQ(header.bytes, 2000u);
		CHECK_EQ(header.buckets, 2u);
		CHECK_EQ(header.visible, 900u);
		CHECK(header.freeAttachment.has_value() && *header.freeAttachment == freeAttachment);
		CHECK(!header.reserveArmy);
		CHECK(!ReadSpectatorSnapshotBegin(wire + "x", header));
		CHECK(!ReadSpectatorSnapshotBegin(wire + Word(2), header));
		const auto team = SpectatorSnapshotBegin(2000, 2, 900, 1200, freeAttachment, true);
		CHECK_EQ(team, wire + Word(1));
		CHECK(ReadSpectatorSnapshotBegin(team, header));
		CHECK(header.reserveArmy && header.freeAttachment.has_value() && *header.freeAttachment == freeAttachment);
	}
	CHECK(ReadSpectatorSnapshotBegin(legacy + Word(1200), header));
	CHECK(!header.freeAttachment.has_value());
	CHECK(!header.reserveArmy);
	for (bool paused : {false, true}) {
		const auto initial = SpectatorTickFlags(paused, false);
		CHECK_EQ(initial, paused ? 1u : 0u);
		header.ObserveTickFlags(initial);
		CHECK(!header.reserveArmy);
		const auto coordinated = SpectatorTickFlags(paused, true);
		CHECK_EQ((coordinated & kSpectatorPaused) != 0, paused);
		header.ObserveTickFlags(coordinated);
		CHECK(header.reserveArmy);
		header.ObserveTickFlags(initial);
		CHECK(header.reserveArmy);
		CHECK(ReadSpectatorSnapshotBegin(legacy, header));
		CHECK(!header.reserveArmy);
	}
	CHECK(ReadSpectatorSnapshotBegin(legacy, header));
	CHECK(!header.freeAttachment.has_value());
	CHECK(!ReadSpectatorSnapshotBegin(legacy + "x", header));
	CHECK(!ReadSpectatorSnapshotBegin(legacy + Word(1200) + "x", header));
	CHECK(!ReadSpectatorSnapshotBegin(legacy + Word(1200) + Word(2), header));
	CHECK(!ReadSpectatorSnapshotBegin(SpectatorSnapshotBegin(0, 0, 0, 0, false), header));

	std::vector<SpectatorRecord> records = {{0, 128, 0, 12000, {}}, {128, 128, 12100, 25000, {}}};
	// The delay falls inside a record. Advancing to 18000 would miss its first orders.
	const auto snapshot = PlanSpectatorBatch(records, 0, 18000, SpectatorBatchKind::Snapshot);
	CHECK_EQ(snapshot.end, 1u);
	CHECK_EQ(snapshot.clock, 12099u);
	const auto heartbeat = PlanSpectatorBatch(records, snapshot.end, 20000, SpectatorBatchKind::Ticks);
	CHECK_EQ(heartbeat.end, snapshot.end);
	CHECK_EQ(heartbeat.clock, snapshot.clock);

	// The host is still copying the replay after a late join. The next native bucket starts at 25100.
	const uint32_t captured = SpectatorClockBefore(600000, 25100);
	const auto caughtUp = PlanSpectatorBatch(records, heartbeat.end, captured, SpectatorBatchKind::Ticks);
	CHECK_EQ(caughtUp.end, 2u);
	CHECK_EQ(caughtUp.clock, 25099u);
	CHECK_EQ(SpectatorClockBefore(600000, 0), 0u);

	records[0].bytes.resize(180 * 1024);
	records[1].bytes.resize(20 * 1024);
	for (auto kind : {SpectatorBatchKind::Ticks, SpectatorBatchKind::FinalTicks}) {
		const auto first = PlanSpectatorBatch(records, 0, 30000, kind);
		CHECK_EQ(first.end, 1u);
		CHECK_EQ(first.clock, 12099u);
		const auto second = PlanSpectatorBatch(records, first.end, 30000, kind);
		CHECK_EQ(second.end, 2u);
		CHECK_EQ(second.clock, 30000u);
	}
	CHECK_EQ(PlanSpectatorBatch(records, 0, 30000, SpectatorBatchKind::Snapshot).end, 2u);
	// One instant can span multiple records. Deliver all of them before the viewer plays it.
	records.assign(201, {0, 1, 6000, 6000, {}});
	const auto limited = PlanSpectatorBatch(records, 0, 10000, SpectatorBatchKind::Ticks);
	CHECK_EQ(limited.end, 200u);
	CHECK_EQ(limited.clock, 5999u);
	CHECK_EQ(PlanSpectatorBatch(records, limited.end, 10000, SpectatorBatchKind::Ticks).clock, 10000u);

	size_t buckets = 5;
	uint32_t limit = 100;
	int calls = 0;
	auto append = [&](const std::string &record) {
		++calls;
		return record == "a" ? 3 : 2;
	};
	const std::string a = Word(1) + "a", b = Word(1) + "b";
	CHECK(ApplySpectatorBatch(a + Word(2) + "x", 0, 5, 2, 200, buckets, limit, append) == SpectatorReceive::Retry);
	CHECK_EQ(buckets, 8u);
	CHECK_EQ(limit, 100u);
	CHECK(ApplySpectatorBatch(b, 0, 10, 1, 300, buckets, limit, append) == SpectatorReceive::Retry);
	CHECK(ApplySpectatorBatch(a, 0, 5, 1, 200, buckets, limit, append) == SpectatorReceive::Duplicate);
	CHECK_EQ(calls, 1);
	// A local write failure can retry the same record. A native append failure can have already modified the replay.
	CHECK(ApplySpectatorBatch(b, 0, 8, 1, 200, buckets, limit, [](const std::string &) { return 0; }) == SpectatorReceive::Retry);
	CHECK(ApplySpectatorBatch(b, 0, 8, 1, 200, buckets, limit, [](const std::string &) { return -1; }) == SpectatorReceive::Failed);
	CHECK_EQ(buckets, 8u);
	CHECK_EQ(limit, 100u);
	CHECK(!ApplySpectatorEnd(Word(100) + Word(10), buckets, false, limit));
	CHECK(!ApplySpectatorEnd(Word(200), buckets, false, limit));
	CHECK(!ApplySpectatorEnd(Word(100), buckets, true, limit));
	CHECK(ApplySpectatorBatch(b, 0, 8, 1, 200, buckets, limit, append) == SpectatorReceive::Applied);
	CHECK_EQ(buckets, 10u);
	CHECK_EQ(limit, 200u);
	CHECK_EQ(calls, 2);
	CHECK(ApplySpectatorEnd(Word(200), buckets, false, limit));
	CHECK(!ApplySpectatorEnd(Word(200) + "x", buckets, false, limit));
	CHECK(ApplySpectatorEnd(Word(220) + Word(10), buckets, true, limit));
	CHECK_EQ(limit, 220u);
	return test::Summary("spectatorbatch");
}
