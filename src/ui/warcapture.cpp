// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 THIONG
// Part of Imperivm Resurrected. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#include "ui/warcapture.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include <wincodec.h>
#include <wrl/client.h>

#include "core/guard.h"
#include "core/log.h"
#include "core/warhistory.h"
#include "ui/fullscreen.h"
#include "ui/warcapture_layout.h"

namespace gamemenuui {
namespace {
using Microsoft::WRL::ComPtr;

struct Sheet : ui::Canvas {
	~Sheet() { Release(); }
};

std::string EncodePng(int w, int h, std::vector<uint32_t> &pixels)
{
	ComPtr<IStream> stream;
	ComPtr<IWICImagingFactory> factory;
	ComPtr<IWICBitmap> bitmap;
	ComPtr<IWICBitmapEncoder> encoder;
	ComPtr<IWICBitmapFrameEncode> frame;
	if (FAILED(CreateStreamOnHGlobal(nullptr, TRUE, &stream))
		|| FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(factory.GetAddressOf())))
		|| FAILED(factory->CreateBitmapFromMemory(w, h, GUID_WICPixelFormat32bppBGR, w * 4, w * h * 4, reinterpret_cast<BYTE *>(pixels.data()), &bitmap))
		|| FAILED(factory->CreateEncoder(GUID_ContainerFormatPng, nullptr, &encoder))
		|| FAILED(encoder->Initialize(stream.Get(), WICBitmapEncoderNoCache))
		|| FAILED(encoder->CreateNewFrame(&frame, nullptr))
		|| FAILED(frame->Initialize(nullptr))
		|| FAILED(frame->WriteSource(bitmap.Get(), nullptr))
		|| FAILED(frame->Commit()) || FAILED(encoder->Commit())) return {};
	STATSTG stat = {};
	if (FAILED(stream->Stat(&stat, STATFLAG_NONAME)) || !stat.cbSize.QuadPart || stat.cbSize.QuadPart > kWarPngLimit) return {};
	const ULONG bytes = stat.cbSize.LowPart;
	std::string png(bytes, '\0');
	ULONG read = 0;
	if (FAILED(stream->Seek({}, STREAM_SEEK_SET, nullptr)) || FAILED(stream->Read(png.data(), bytes, &read)) || read != bytes) return {};
	return png;
}

// A transparent centre leaves the building visible. A dark keyline keeps even a white or black owner readable.
void MarkForums(ui::Canvas &sheet, const WarOverview &map, const WarMapLayout &layout)
{
	ui::Surface surface;
	if (!surface.Open(sheet.dc)) return;
	for (const WarForum &f : map.forums) {
		const int x = layout.X(f, map), y = layout.Y(f, map);
		const COLORREF color = RGB((f.rgb >> 16) & 255, (f.rgb >> 8) & 255, f.rgb & 255);
		const COLORREF edge = std::max({GetRValue(color), GetGValue(color), GetBValue(color)}) < 80 ? RGB(245, 240, 222) : RGB(18, 14, 12);
		for (int dy = -36; dy <= 36; ++dy) {
			for (int dx = -36; dx <= 36; ++dx) {
				const float d = std::abs(std::sqrt(static_cast<float>(dx * dx + dy * dy)) - 30.0f);
				if (d >= 6.0f) continue;
				surface.Blend(x + dx, y + dy, edge, std::min(1.0f, 6.0f - d));
				if (d < 3.5f) surface.Blend(x + dx, y + dy, color, std::min(1.0f, 3.5f - d));
			}
		}
	}
}

bool Render(const WarCapture &capture)
{
	const WarOverview &map = capture.map;
	if (map.w <= 0 || map.h <= 0 || map.pixels.size() != static_cast<size_t>(map.w) * map.h) return false;
	const auto &stats = capture.end.statsData;
	const int statsH = stats && !stats->history.Empty() ? WarStatsHeight(capture.end) : 0;
	const WarMapLayout layout = FitWarMap(map, kWarStatsW, statsH);
	const int w = layout.w, h = layout.h;
	Sheet sheet;
	if (!sheet.Ensure(w, h)) {
		LogW("match", "WAR CLANS final canvas unavailable");
		return false;
	}
	std::vector<ui::Hit> hits;
	ui::Painter p{sheet.dc, 1.0f, 0, 0, &hits};
	p.noHover = true;
	p.Image(0, 0, w, h, map.pixels.data(), map.w, map.h);
	// The chart draws directly into its DIB. Start with the exact terrain beneath the translucent panel.
	Sheet board;
	if (layout.panelW && board.Ensure(layout.panelW, layout.panelH)) {
		BitBlt(board.dc, 0, 0, board.w, board.h, sheet.dc, layout.x, layout.y, SRCCOPY);
		const float scale = ui::g_fontScale;
		p.dc = board.dc;
		p.s = layout.scale;
		ui::EnsureFonts(p.s);
		ui::UseSharedFonts(p);
		PaintWarStats(p, capture);
		if (scale > 0) ui::EnsureFonts(scale);
		BitBlt(sheet.dc, layout.x, layout.y, board.w, board.h, board.dc, 0, 0, SRCCOPY);
	}
	MarkForums(sheet, map, layout);
	GdiFlush();
	auto pixels = std::make_shared<std::vector<uint32_t>>(sheet.bits, sheet.bits + w * h);
	SafeThread([pixels, context = capture.context, w, h] {
		if (FAILED(CoInitializeEx(nullptr, COINIT_MULTITHREADED))) {
			LogW("match", "WAR CLANS image encoder unavailable");
			return;
		}
		std::string png;
		Guard("WAR CLANS PNG", [&] { png = EncodePng(w, h, *pixels); });
		CoUninitialize();
		if (png.empty()) LogW("match", "WAR CLANS image encoding failed");
		else SaveWarScreenshot(context, png);
	}).detach();
	return true;
}
}

void CaptureWarFinal(const WarCapture &capture)
{
	// Returning from Statistics can create another end dialog for the same game.
	static WarCaptureContext last;
	const WarCaptureContext &ctx = capture.context;
	if (!ctx.actor || (ctx.actor == last.actor && ctx.lobby == last.lobby && ctx.startedAt == last.startedAt)) return;
	Guard("WAR CLANS final image", [&] {
		if (Render(capture)) last = ctx;
	});
}
}
