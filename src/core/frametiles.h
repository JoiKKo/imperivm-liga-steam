// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 THIONG
// Part of Imperivm Liga Steam. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#pragma once
#include <algorithm>
#include <cstdint>
#include <vector>

// A set of square tiles of an image of w x h pixels: what of it changed, so only that is copied.
class FrameTiles {
public:
	static constexpr int kSide = 64;

	// Another size empties the set.
	void Fit(int w, int h);
	// The tiles the rectangle touches, cut to the image.
	void Add(int left, int top, int right, int bottom);
	// Of a set of the same size.
	void Add(const FrameTiles &other);
	void AddAll();
	// Blit a clipped DIB into the frame and mark the tiles written. Only this call may change the frame while clear is reused.
	// src starts at the top left of the rectangle, with a signed pitch in pixels.
	void Blit(std::vector<uint32_t> &frame, FrameTiles &clear, const uint16_t *src, int pitch, int left, int top, int right, int bottom,
		const uint32_t *lut, uint16_t key);
	void Clear();
	bool Any() const;
	int Width() const { return w_; }
	int Height() const { return h_; }

	// CopyChangedTiles needs individual rows. For uploads, identical rows share one box.
	template <class F> void Runs(F &&each, bool joinRows = false) const
	{
		if (!cols_) return;
		for (int r = 0; r < rows_; r++) {
			const uint8_t *row = &on_[static_cast<size_t>(r) * cols_];
			const int top = r * kSide;
			if (joinRows) {
				while (r + 1 < rows_ && std::equal(row, row + cols_, &on_[static_cast<size_t>(r + 1) * cols_])) r++;
			}
			for (int c = 0; c < cols_; c++) {
				if (!row[c]) continue;
				const int first = c;
				while (c < cols_ && row[c]) c++;
				each(first * kSide, top, (std::min)(c * kSide, w_), (std::min)((r + 1) * kSide, h_));
			}
		}
	}

private:
	int w_ = 0, h_ = 0, cols_ = 0, rows_ = 0;
	std::vector<uint8_t> on_;
};

// The tiles of `where` from one image to another, both of its size.
void CopyTiles(std::vector<uint32_t> &to, const std::vector<uint32_t> &from, const FrameTiles &where);
// The same, only those that differ, which are added to `changed`.
void CopyChangedTiles(std::vector<uint32_t> &to, const std::vector<uint32_t> &from, const FrameTiles &where, FrameTiles &changed);
