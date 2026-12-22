// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 JoiKKo
// Part of Imperivm Liga Steam. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#define NOMINMAX
#include "check.h"

#include <algorithm>
#include <cstdint>
#include <vector>

#include "app/worldlabels.h"
#include "core/frametiles.h"
#include "game/respawnsites.h"

namespace {
constexpr int kWidth = 320, kHeight = 180;
constexpr uint32_t kGround = 0xff306090u;
std::vector<RECT> dirty;

void Painted(int left, int top, int right, int bottom)
{
	dirty.push_back({left, top, right, bottom});
}

std::vector<uint32_t> Draw(const ClassicTimers &map, int height = kHeight)
{
	std::vector<uint32_t> frame(kWidth * height, kGround);
	dirty.clear();
	DrawClassicTimers(frame.data(), kWidth, height, map, Painted);
	return frame;
}

void CheckRestored(std::vector<uint32_t> frame, const ClassicTimers &map)
{
	const int h = static_cast<int>(frame.size()) / kWidth;
	for (const RECT &r : dirty) {
		CHECK(r.left >= map.left && r.top >= map.top && r.right <= map.right + 1 && r.bottom <= map.bottom + 1);
		const bool valid = r.left >= 0 && r.top >= 0 && r.left < r.right && r.top < r.bottom && r.right <= kWidth && r.bottom <= h;
		CHECK(valid);
		if (!valid) continue;
		bool changed = false;
		for (int y = r.top; y < r.bottom; ++y) {
			for (int x = r.left; x < r.right; ++x) {
				uint32_t &pixel = frame[y * kWidth + x];
				changed |= pixel != kGround;
				CHECK_EQ(pixel >> 24, 255u);
				pixel = kGround;
			}
		}
		CHECK(changed);
	}
	CHECK(std::all_of(frame.begin(), frame.end(), [](uint32_t p) { return p == kGround; }));
}

void UpdateText()
{
	ClassicTimers map{20, 10, 299, 169, {{150, 100, 245, false}}};
	const auto first = Draw(map);
	CHECK_EQ(dirty.size(), 1u);
	if (dirty.empty()) return;
	const RECT label = dirty.front();
	CHECK_EQ(label.left + (label.right - label.left) / 2, 150);
	CHECK_EQ(label.bottom, 92);
	CheckRestored(first, map);
	CHECK(Draw(map) == first);
	map.labels.front().x += 10;
	Draw(map);
	CHECK(!dirty.empty() && dirty.front().left == label.left + 10);
	map.labels.front().x -= 10;
	map.labels.front().seconds = 244;
	const auto next = Draw(map);
	CHECK(next != first);
	map.labels.front().approximate = true;
	CHECK(Draw(map) != next);
	Draw(map, 1200);
	CHECK(!dirty.empty() && dirty.front().bottom - dirty.front().top > label.bottom - label.top);
	map.labels.clear();
	CheckRestored(Draw(map), map);
	CHECK(dirty.empty());
}

void WideOverview()
{
	constexpr int width = 5120, height = 1440;
	const std::vector<uint32_t> clean(width * height, kGround);
	auto frame = clean;
	ClassicTimers map{1360, 100, 3760, 1300};
	std::vector<RespawnMark> marks = {
		{0, 0, kRespawnMushrooms, false, 11000},
		{600, 300, kRespawnWater, false, 12000},
		{1200, 600, kRespawnRuin, false, 610000, true},
	};
	FrameTiles tiles;
	tiles.Fit(width, height);
	auto refresh = [&](unsigned now) {
		CopyTiles(frame, clean, tiles);
		tiles.Clear();
		dirty.clear();
		map.Place(marks, now, 1201, 601, [](const RespawnMark &mark, int *point) {
			point[0] = mark.x;
			point[1] = mark.y;
			return true;
		});
		DrawClassicTimers(frame.data(), width, height, map, Painted);
		for (const RECT &r : dirty) tiles.Add(r.left, r.top, r.right, r.bottom);
	};
	refresh(10000);
	CHECK_EQ(dirty.size(), 3u);
	if (dirty.size() == 3) {
		CHECK_EQ(dirty[1].left + (dirty[1].right - dirty[1].left) / 2, 2560);
		CHECK_EQ(dirty[1].bottom, 692);
	}
	CHECK(frame != clean);
	refresh(11000);
	CHECK_EQ(dirty.size(), 2u);
	marks[1].stocked = true;
	refresh(11500);
	CHECK_EQ(dirty.size(), 1u);
	marks.clear();
	refresh(12000);
	CHECK(dirty.empty());
	CHECK(frame == clean);
}

void Edges()
{
	ClassicTimers map{20, 10, 299, 169, {{20, 10, 65, false}, {299, 169, 598, true}, {19, 30, 7, false}, {125, 85, 0, false}}};
	CheckRestored(Draw(map), map);
	CHECK_EQ(dirty.size(), 2u);
	if (dirty.size() == 2) {
		CHECK_EQ(dirty[0].left, 20);
		CHECK_EQ(dirty[0].top, 18);
		CHECK_EQ(dirty[1].right, 300);
		CHECK_EQ(dirty[1].bottom, 161);
	}
	map = {-10, -5, kWidth + 10, kHeight + 20, {{0, 0, 5, false}, {kWidth - 1, kHeight - 1, 83, false}}};
	CheckRestored(Draw(map), map);
	CHECK_EQ(dirty.size(), 2u);
	map = {0, 0, 2, 1, {{1, 1, 20, false}}};
	CheckRestored(Draw(map), map);
	CHECK(dirty.empty());
}
}

int main()
{
	UpdateText();
	Edges();
	WideOverview();
	return test::Summary("classictimers");
}
