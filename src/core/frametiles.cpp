// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 THIONG
// Part of Imperivm Liga Steam. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#include "core/frametiles.h"

#include <emmintrin.h>

#include <cstring>

namespace {
bool OnlyKey(const uint16_t *src, int pitch, int w, int h, uint16_t key)
{
	if (src[0] != key) return false;
	const __m128i color = _mm_set1_epi16(static_cast<short>(key));
	for (int y = 0; y < h; y++) {
		const uint16_t *row = src + y * pitch;
		__m128i different = _mm_setzero_si128();
		int x = 0;
		for (; x + 32 <= w; x += 32) {
			const auto delta = [&](int i) { return _mm_xor_si128(_mm_loadu_si128(reinterpret_cast<const __m128i *>(row + i)), color); };
			const __m128i a = _mm_or_si128(delta(x), delta(x + 8)), b = _mm_or_si128(delta(x + 16), delta(x + 24));
			different = _mm_or_si128(different, _mm_or_si128(a, b));
		}
		for (; x + 8 <= w; x += 8) {
			const __m128i pixels = _mm_loadu_si128(reinterpret_cast<const __m128i *>(row + x));
			different = _mm_or_si128(different, _mm_xor_si128(pixels, color));
		}
		if (_mm_movemask_epi8(_mm_cmpeq_epi16(different, _mm_setzero_si128())) != 0xffff) return false;
		for (; x < w; x++) {
			if (row[x] != key) return false;
		}
	}
	return true;
}

void ConvertRow(const uint16_t *src, uint32_t *dst, int count, const uint32_t *lut, uint16_t key)
{
	if (count && src[0] != key && src[count / 2] != key) {
		for (int x = 0; x < count; x++) dst[x] = lut[src[x]];
		return;
	}
	const __m128i color = _mm_set1_epi16(static_cast<short>(key)), none = _mm_setzero_si128();
	const auto block = [&](int x) {
		if (_mm_movemask_epi8(_mm_cmpeq_epi16(_mm_loadu_si128(reinterpret_cast<const __m128i *>(src + x)), color)) == 0xffff) {
			_mm_storeu_si128(reinterpret_cast<__m128i *>(dst + x), none);
			_mm_storeu_si128(reinterpret_cast<__m128i *>(dst + x + 4), none);
			return;
		}
		for (int i = x; i < x + 8; i++) dst[i] = lut[src[i]];
	};
	int x = 0;
	for (; x + 32 <= count; x += 32) {
		block(x);
		block(x + 8);
		block(x + 16);
		block(x + 24);
	}
	for (; x + 8 <= count; x += 8) block(x);
	for (; x < count; x++) dst[x] = lut[src[x]];
}

bool SamePixels(const uint32_t *a, const uint32_t *b, int n)
{
	int x = 0;
	for (; x + 8 <= n; x += 8) {
		const __m128i first = _mm_cmpeq_epi32(_mm_loadu_si128(reinterpret_cast<const __m128i *>(a + x)), _mm_loadu_si128(reinterpret_cast<const __m128i *>(b + x)));
		const __m128i second =
			_mm_cmpeq_epi32(_mm_loadu_si128(reinterpret_cast<const __m128i *>(a + x + 4)), _mm_loadu_si128(reinterpret_cast<const __m128i *>(b + x + 4)));
		if (_mm_movemask_epi8(_mm_and_si128(first, second)) != 0xffff) return false;
	}
	for (; x < n; x++) {
		if (a[x] != b[x]) return false;
	}
	return true;
}
}

void FrameTiles::Fit(int w, int h)
{
	w = std::max(w, 0);
	h = std::max(h, 0);
	if (w == w_ && h == h_) return;
	const int cols = (w + kSide - 1) / kSide, rows = (h + kSide - 1) / kSide;
	on_.assign(static_cast<size_t>(cols) * rows, 0);
	w_ = w;
	h_ = h;
	cols_ = cols;
	rows_ = rows;
}

void FrameTiles::Add(int left, int top, int right, int bottom)
{
	left = std::max(left, 0);
	top = std::max(top, 0);
	right = std::min(right, w_);
	bottom = std::min(bottom, h_);
	if (left >= right || top >= bottom) return;
	for (int r = top / kSide; r <= (bottom - 1) / kSide; r++) {
		for (int c = left / kSide; c <= (right - 1) / kSide; c++) on_[static_cast<size_t>(r) * cols_ + c] = 1;
	}
}

void FrameTiles::Add(const FrameTiles &other)
{
	if (other.w_ != w_ || other.h_ != h_) return;
	for (size_t i = 0; i < on_.size(); i++) on_[i] |= other.on_[i];
}

void FrameTiles::AddAll()
{
	std::fill(on_.begin(), on_.end(), static_cast<uint8_t>(1));
}

void FrameTiles::Blit(std::vector<uint32_t> &frame, FrameTiles &clear, const uint16_t *src, int pitch, int left, int top, int right, int bottom,
	const uint32_t *lut, uint16_t key)
{
	if (left < 0 || top < 0 || right > w_ || bottom > h_ || left >= right || top >= bottom || frame.size() != static_cast<size_t>(w_) * h_) return;
	clear.Fit(w_, h_);
	for (int y = top; y < bottom;) {
		const int row = y / kSide, endY = std::min((row + 1) * kSide, bottom);
		int first = left;
		const auto write = [&](int end) {
			if (first == end) return;
			for (int i = y; i < endY; i++) {
				ConvertRow(src + (i - top) * pitch + (first - left), &frame[static_cast<size_t>(i) * w_ + first], end - first, lut, key);
			}
		};
		for (int x = left; x < right;) {
			const int col = x / kSide, endX = std::min((col + 1) * kSide, right);
			const size_t tile = static_cast<size_t>(row) * cols_ + col;
			// A partial blit can preserve a known empty tile but cannot prove the rest of it is empty.
			const bool full = x == col * kSide && y == row * kSide && endX == std::min((col + 1) * kSide, w_) && endY == std::min((row + 1) * kSide, h_);
			const bool empty = (full || clear.on_[tile]) && OnlyKey(src + (y - top) * pitch + (x - left), pitch, endX - x, endY - y, key);
			if (empty && clear.on_[tile]) {
				write(x);
				first = endX;
			}
			else on_[tile] = 1;
			clear.on_[tile] = empty;
			x = endX;
		}
		write(right);
		y = endY;
	}
}

void FrameTiles::Clear()
{
	std::fill(on_.begin(), on_.end(), static_cast<uint8_t>(0));
}

bool FrameTiles::Any() const
{
	return std::find(on_.begin(), on_.end(), static_cast<uint8_t>(1)) != on_.end();
}

void CopyTiles(std::vector<uint32_t> &to, const std::vector<uint32_t> &from, const FrameTiles &where)
{
	const size_t w = static_cast<size_t>(where.Width());
	if (to.size() != w * where.Height() || from.size() != to.size()) return;
	where.Runs([&](int left, int top, int right, int bottom) {
		for (int y = top; y < bottom; y++) memcpy(&to[y * w + left], &from[y * w + left], static_cast<size_t>(right - left) * 4);
	});
}

void CopyChangedTiles(std::vector<uint32_t> &to, const std::vector<uint32_t> &from, const FrameTiles &where, FrameTiles &changed)
{
	const size_t w = static_cast<size_t>(where.Width());
	if (to.size() != w * where.Height() || from.size() != to.size()) return;
	where.Runs([&](int left, int top, int right, int bottom) {
		for (int x = left; x < right; x += FrameTiles::kSide) {
			const int n = std::min(FrameTiles::kSide, right - x);
			int y = top;
			while (y < bottom && SamePixels(&to[y * w + x], &from[y * w + x], n)) y++;
			if (y == bottom) continue;
			for (; y < bottom; y++) memcpy(&to[y * w + x], &from[y * w + x], static_cast<size_t>(n) * 4);
			changed.Add(x, top, x + n, bottom);
		}
	});
}
