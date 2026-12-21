// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 THIONG
// Part of Imperivm Resurrected. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#include "game/worldcontour.h"

#include <algorithm>
#include <cmath>

namespace {
constexpr int kPad = 6;
// Squared distance to the rim. The wider line is transparent at 3.6 pixels.
constexpr int kReach = 3;
constexpr uint8_t kFar = 13;

bool Silhouette(const WorldSilhouette *shape, int w, int h, std::vector<uint8_t> &mask)
{
	if (!shape || shape->w <= 0 || shape->h <= 0 || static_cast<uint64_t>(shape->w) * shape->h > shape->alpha.size()) return false;
	const int stride = w + 2 * kPad;
	std::vector<float> alpha(mask.size());
	const auto at = [shape](int x, int y) {
		if (x < 0 || y < 0 || x >= shape->w || y >= shape->h) return 0.0f;
		return shape->alpha[static_cast<size_t>(y) * shape->w + x];
	};
	for (int y = 0; y < h; y++) {
		const float v = (y + 0.5f) * shape->h / h - 0.5f;
		const int iy = static_cast<int>(std::floor(v));
		const float fy = v - iy;
		for (int x = 0; x < w; x++) {
			const float u = (x + 0.5f) * shape->w / w - 0.5f;
			const int ix = static_cast<int>(std::floor(u));
			const float fx = u - ix;
			const float top = at(ix, iy) * (1 - fx) + at(ix + 1, iy) * fx;
			const float bottom = at(ix, iy + 1) * (1 - fx) + at(ix + 1, iy + 1) * fx;
			alpha[(y + kPad) * stride + x + kPad] = top * (1 - fy) + bottom * fy;
		}
	}

	// As on the old big map, cut the 3 by 3 average at half opacity.
	bool any = false;
	for (int y = 0; y < h; y++) {
		for (int x = 0; x < w; x++) {
			const int i = (y + kPad) * stride + x + kPad;
			float sum = 0;
			for (int dy = -1; dy <= 1; dy++)
				for (int dx = -1; dx <= 1; dx++) sum += alpha[i + dy * stride + dx];
			if (sum < 4.5f) continue;
			mask[i] = 1;
			any = true;
		}
	}
	return any;
}

void Ellipse(int w, int h, std::vector<uint8_t> &mask)
{
	for (int y = 0; y < h; y++) {
		const float dy = (2 * y + 1 - h) / static_cast<float>(h);
		for (int x = 0; x < w; x++) {
			const float dx = (2 * x + 1 - w) / static_cast<float>(w);
			if (dx * dx + dy * dy <= 1) mask[(y + kPad) * (w + 2 * kPad) + x + kPad] = 1;
		}
	}
}

// The padding joins all four sides. Holes that cannot be reached from it belong to the building.
void MarkOutside(std::vector<uint8_t> &mask, int stride)
{
	const int n = static_cast<int>(mask.size());
	std::vector<int> stack;
	stack.reserve(n);
	const auto visit = [&](int i) {
		if (mask[i]) return;
		mask[i] = kFar;
		stack.push_back(i);
	};
	visit(0);
	while (!stack.empty()) {
		const int i = stack.back();
		stack.pop_back();
		const int x = i % stride;
		if (x > 0) visit(i - 1);
		if (x + 1 < stride) visit(i + 1);
		if (i >= stride) visit(i - stride);
		if (i + stride < n) visit(i + stride);
	}
	for (uint8_t &v : mask)
		if (v != kFar) v = 0;
}

uint8_t Coverage(float v) { return static_cast<uint8_t>(255 * std::clamp(v, 0.0f, 1.0f) + 0.5f); }
}

WorldContour MakeWorldContour(const WorldSilhouette *shape, int w, int h)
{
	if (w <= 0 || h <= 0 || w > 512 || h > 512) return {};
	WorldContour out;
	out.w = w + 2 * kPad;
	out.h = h + 2 * kPad;
	std::vector<uint8_t> mask(static_cast<size_t>(out.w) * out.h);
	if (!Silhouette(shape, w, h, mask)) Ellipse(w, h, mask);
	MarkOutside(mask, out.w);
	out.pixels.resize(mask.size() * 2);

	// Only the inner rim can be the nearest solid pixel to an outside point.
	for (int y = kPad; y < out.h - kPad; y++) {
		for (int x = kPad; x < out.w - kPad; x++) {
			const int i = y * out.w + x;
			if (mask[i] || !(mask[i - 1] || mask[i + 1] || mask[i - out.w] || mask[i + out.w])) continue;
			out.pixels[2 * i] = out.pixels[2 * i + 1] = Coverage(0.8f);
			for (int dy = -kReach; dy <= kReach; dy++) {
				for (int dx = -kReach; dx <= kReach; dx++) {
					uint8_t &d = mask[i + dy * out.w + dx];
					d = std::min(d, static_cast<uint8_t>(dx * dx + dy * dy));
				}
			}
		}
	}
	for (size_t i = 0; i < mask.size(); i++) {
		if (!mask[i] || mask[i] == kFar) continue;
		const float d = std::sqrt(static_cast<float>(mask[i]));
		out.pixels[2 * i] = Coverage(2.6f - d);
		out.pixels[2 * i + 1] = Coverage(3.6f - d);
	}
	return out;
}
