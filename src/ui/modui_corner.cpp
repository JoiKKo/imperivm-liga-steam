// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 THIONG
// Part of Imperivm Liga Steam. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#define NOMINMAX
#include <windows.h>
#include "core/keypixel.h"
#include "core/version.h"
#include "i18n/tr.h"
#include "ui/modui_internal.h"

using namespace modui_impl;

namespace modui_impl {
namespace {
void BlendPixel(uint32_t *buf, int w, int h, int x, int y, uint32_t color, unsigned a)
{
	if (x < 0 || x >= w || y < 0 || y >= h || !a) return;
	uint32_t &dst = buf[static_cast<size_t>(y) * w + x];
	const uint32_t rb = ((color & 0xff00ff) * a + (dst & 0xff00ff) * (255 - a)) >> 8;
	const uint32_t g = ((color & 0x00ff00) * a + (dst & 0x00ff00) * (255 - a)) >> 8;
	dst = OpacityOver(dst, a) | (rb & 0xff00ff) | (g & 0x00ff00);
}
}

RECT MenuCornerRect(int w, int h)
{
	const int size = std::max(36, std::min(72, h / 20));
	const int margin = std::max(12, size / 3);
	return {margin, h - margin - size, margin + size, h - margin};
}

namespace {
// The version text is drawn on its own canvas and only blended into each frame: drawing it and finding where its ink ends is done again
// only when the text, the scale or the font changes.
struct VersionLabel {
	Canvas canvas;
	bool drawn = false;
	std::wstring text;
	float scale = 0;
	HFONT font = nullptr;
	int inkRight = 0, ascent = 0;
};
VersionLabel g_version, g_credit;

const int kVersionPad = 2;

bool DrawVersionLabel(VersionLabel &v, const std::wstring &ws, float s)
{
	if (v.drawn && v.text == ws && v.scale == s && v.font == g_fonts[3]) return true;
	v.drawn = false;
	HDC measure = CreateCompatibleDC(nullptr);
	HGDIOBJ old = SelectObject(measure, g_fonts[3]);
	SIZE sz = {};
	sz = ui::TextExtent(measure, ws);
	SelectObject(measure, old);
	DeleteDC(measure);
	const int pad = kVersionPad, cw = sz.cx + pad * 2, ch = sz.cy + pad * 2;
	if (!v.canvas.Ensure(cw, ch)) return false;
	HDC dc = v.canvas.dc;
	RECT all = {0, 0, cw, ch};
	HBRUSH black = CreateSolidBrush(RGB(0, 0, 0));
	FillRect(dc, &all, black);
	DeleteObject(black);
	SelectObject(dc, g_fonts[3]);
	SetBkMode(dc, TRANSPARENT);
	SetTextColor(dc, RGB(255, 255, 255));
	RECT tr = {pad, pad, cw, ch};
	DrawTextW(dc, ws.c_str(), static_cast<int>(ws.size()), &tr, DT_LEFT | DT_TOP | DT_SINGLELINE | DT_NOPREFIX);
	GdiFlush();
	TEXTMETRICW tm = {};
	GetTextMetricsW(dc, &tm);
	int inkRight = 0;
	for (int y = 0; y < ch; y++) {
		for (int x = cw - 1; x > inkRight; x--) {
			if ((v.canvas.bits[static_cast<size_t>(y) * cw + x] >> 8) & 0xff) {
				inkRight = x;
				break;
			}
		}
	}
	v.inkRight = inkRight;
	v.ascent = tm.tmAscent;
	v.text = ws;
	v.scale = s;
	v.font = g_fonts[3];
	v.drawn = true;
	return true;
}

void BlendVersionLabel(uint32_t *buf, int w, int h, const VersionLabel &v, int margin, int baseline)
{
	const int cw = v.canvas.w, ch = v.canvas.h;
	const int left = w - margin - (v.inkRight + 1), top = baseline - (kVersionPad + v.ascent);
	const int shadow = std::max(1, static_cast<int>(v.scale + 0.5f));
	for (int pass = 0; pass < 2; pass++) {
		for (int y = 0; y < ch; y++) {
			for (int x = 0; x < cw; x++) {
				const unsigned a = (v.canvas.bits[static_cast<size_t>(y) * cw + x] >> 8) & 0xff;
				if (!a) continue;
				if (pass == 0) BlendPixel(buf, w, h, left + x + shadow, top + y + shadow, 0x000000u, a * 190 / 255);
				else BlendPixel(buf, w, h, left + x, top + y, PixelOf(pal::textDim), a);
			}
		}
	}
}
}

void DrawVersionCorner(uint32_t *buf, int w, int h)
{
	const float s = std::max(kMinScale, std::min(MaxWindowScale(w, h), h / 1080.0f * 1.2f));
	EnsureFonts(s);
	if (!DrawVersionLabel(g_version, W(TrFmt("Imperivm Liga Steam %s", {ModVersionText()})), s)) return;
	const int size = std::max(36, std::min(72, h / 20));
	const int margin = std::max(8, size / 5);
	const int baseline = h - margin;
	if (DrawVersionLabel(g_credit, W(Tr("Modified version of Imperivm Resurrected")), s))
		BlendVersionLabel(buf, w, h, g_credit, margin, baseline - g_version.canvas.h);
	BlendVersionLabel(buf, w, h, g_version, margin, baseline);
}
}
