// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 THIONG
// Part of Imperivm Liga Steam. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#include "check.h"

#include <random>

#include "core/frametiles.h"

static int Count(const FrameTiles &t)
{
	int pixels = 0;
	t.Runs([&](int l, int top, int r, int b) { pixels += (r - l) * (b - top); });
	return pixels;
}

static void Sets()
{
	FrameTiles t;
	CHECK(!t.Any());
	t.Add(0, 0, 10, 10);
	CHECK(!t.Any());
	t.Fit(150, 100);
	t.Add(-50, -50, 0, 0);
	t.Add(150, 0, 400, 100);
	t.Add(20, 20, 20, 40);
	CHECK(!t.Any());
	t.Add(63, 63, 65, 64);
	CHECK(Count(t) == 128 * 64);
	t.AddAll();
	CHECK(Count(t) == 150 * 100);
	t.Fit(150, 100);
	CHECK(t.Any());
	t.Fit(100, 150);
	CHECK(!t.Any());
}

static void Uploads()
{
	FrameTiles tiles;
	for (int height : {768, 1080, 1353}) {
		tiles.Fit(1366, height);
		tiles.AddAll();
		int boxes = 0;
		tiles.Runs([&](int l, int t, int r, int b) {
			CHECK(l == 0 && t == 0 && r == 1366 && b == height);
			boxes++;
		}, true);
		CHECK(boxes == 1);
	}
	tiles.Fit(210, 220);
	tiles.Add(0, 0, 64, 128);
	tiles.Add(200, 0, 210, 128);
	tiles.Add(200, 210, 210, 220);
	int boxes = 0, pixels = 0;
	tiles.Runs([&](int l, int t, int r, int b) {
		boxes++;
		pixels += (r - l) * (b - t);
	}, true);
	CHECK(boxes == 3 && pixels == Count(tiles));
}

static void Blits()
{
	const int w = 151, h = 143, pitch = 154;
	const uint16_t key = 0x8421;
	std::vector<uint32_t> lut(65536);
	for (int i = 0; i < 65536; i++) lut[i] = i == key ? 0u : (0xff000000u | i);
	std::vector<uint32_t> frame(w * h, 7), expected(frame), clean(frame);
	std::vector<uint16_t> dib(pitch * h, key);
	FrameTiles written, clear, changed;
	written.Fit(w, h);
	changed.Fit(w, h);
	const auto draw = [&](int l, int t, int r, int b, bool flip) {
		const int step = flip ? -pitch : pitch;
		const uint16_t *src = &dib[(flip ? h - 1 - t : t) * pitch + l];
		written.Blit(frame, clear, src, step, l, t, r, b, lut.data(), key);
		for (int y = t; y < b; y++) {
			for (int x = l; x < r; x++) expected[y * w + x] = lut[src[(y - t) * step + x - l]];
		}
	};
	const auto sync = [&] {
		CopyChangedTiles(clean, frame, written, changed);
		written.Clear();
		changed.Clear();
		return clean == expected && frame == expected;
	};
	draw(0, 0, w, h, false);
	draw(0, 0, w, h, true);
	CHECK(Count(written) == w * h);
	CHECK(sync());
	draw(0, 0, w, h, true);
	CHECK(!written.Any());
	dib[(h - 1) * pitch + w - 1] = 9;
	draw(w - 1, h - 1, w, h, false);
	CHECK(Count(written) == (w - 128) * (h - 128));
	CHECK(sync());
	dib[(h - 1) * pitch + w - 1] = key;
	draw(0, 0, w, h, false);
	CHECK(sync());

	std::mt19937 rnd(19);
	bool same = true;
	for (int i = 0; i < 1200; i++) {
		if (i % 7 == 0) std::fill(dib.begin(), dib.end(), key);
		for (int j = 0; j < 5; j++) dib[rnd() % dib.size()] = static_cast<uint16_t>(rnd());
		const int l = rnd() % w, t = rnd() % h;
		if (i % 3) draw(l, t, l + 1 + rnd() % (w - l), t + 1 + rnd() % (h - t), i % 2 != 0);
		else draw(0, 0, w, h, i % 2 != 0);
		if (i % 4 == 3) same = sync() && same;
	}
	CHECK(same);
}

static void OnlyWhatDiffers()
{
	std::vector<uint32_t> to(200 * 130, 7), from(to);
	FrameTiles where, changed;
	where.Fit(200, 130);
	changed.Fit(200, 130);
	where.AddAll();
	CopyChangedTiles(to, from, where, changed);
	CHECK(!changed.Any());
	from[129 * 200 + 199] = 9;
	CopyChangedTiles(to, from, where, changed);
	CHECK(to == from);
	CHECK(Count(changed) == 8 * 2);
}

// As the render thread keeps its picture: the game writes rectangles, the mod paints over a copy, and the card is sent the tiles. What the
// card ends with is what copying whole images gives.
static void AsWholeImages()
{
	std::mt19937 rnd(5);
	const int w = 333, h = 210;
	const auto upTo = [&](int n) { return static_cast<int>(rnd() % static_cast<unsigned>(n)); };
	std::vector<uint32_t> game(w * h, 1), clean(game), local(game), card(game);
	FrameTiles written, changed, painted, upload;
	for (FrameTiles *t : {&written, &changed, &painted, &upload}) t->Fit(w, h);
	bool same = true;
	for (int step = 0; step < 3000; step++) {
		for (int n = upTo(4); n > 0; n--) {
			const int l = upTo(w), t = upTo(h), r = l + 1 + upTo(w - l), b = t + 1 + upTo(h - t);
			const uint32_t v = static_cast<uint32_t>(upTo(3));
			for (int y = t; y < b; y++) std::fill(game.begin() + y * w + l, game.begin() + y * w + r, v);
			written.Add(l, t, r, b);
		}
		CopyChangedTiles(clean, game, written, changed);
		written.Clear();
		changed.Add(painted);
		CopyTiles(local, clean, changed);
		upload.Add(changed);
		changed.Clear();
		painted.Clear();
		std::vector<uint32_t> whole(game);
		if (upTo(2)) {
			const int l = upTo(w), t = upTo(h), r = (std::min)(w, l + 40), b = (std::min)(h, t + 30);
			for (int y = t; y < b; y++) {
				for (int x = l; x < r; x++) {
					local[y * w + x] += 100;
					whole[y * w + x] += 100;
				}
			}
			painted.Add(l, t, r, b);
			upload.Add(painted);
		}
		// Not every picture reaches the card.
		if (!upTo(4)) continue;
		upload.Runs([&](int l, int t, int r, int b) {
			for (int y = t; y < b; y++) std::copy(local.begin() + y * w + l, local.begin() + y * w + r, card.begin() + y * w + l);
		}, true);
		upload.Clear();
		same = same && card == whole;
	}
	CHECK(same);
}

int main()
{
	Sets();
	Uploads();
	Blits();
	OnlyWhatDiffers();
	AsWholeImages();
	return test::Summary("frametiles");
}
