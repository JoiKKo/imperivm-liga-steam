// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 THIONG
// Part of Imperivm Resurrected. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#include "ui/backdrops.h"

#define NOMINMAX
#include <windows.h>

#include <algorithm>
#include <cstdint>
#include <iterator>
#include <mutex>
#include <vector>

#include "core/log.h"
#include "ui/brandart.h"

namespace ui {
namespace {

constexpr const wchar_t *kFiles[] = {
	L"backdrop-map.jpg",
	L"scenes\\02-opciones.jpg",
	L"scenes\\03-sala.jpg",
	L"scenes\\04-batallas.jpg",
	L"scenes\\05-conquista.jpg",
	L"scenes\\06-escaramuza.jpg",
	L"scenes\\07-partidas.jpg",
	L"scenes\\08-perfil.jpg",
	L"scenes\\09-contenido.jpg",
	L"scenes\\10-editor.jpg",
	L"scenes\\11-tutorial.jpg",
	L"scenes\\12-creditos.jpg",
	L"scenes\\13-controles.jpg",
	L"scenes\\14-ajustes-partida.jpg",
	L"scenes\\01-buscador.jpg",
	L"scenes\\02-crear.jpg",
	L"scenes\\03-publica.jpg",
	L"scenes\\04-contrasena.jpg",
	L"scenes\\05-amigos.jpg",
	L"scenes\\06-red-local.jpg",
	L"scenes\\07-liga-1v1.jpg",
	L"scenes\\08-liga-2v2.jpg",
};
static_assert(std::size(kFiles) == static_cast<size_t>(BackdropId::Count));

// A 32-bit client can only afford one full-resolution frame here. Release the decoded original after scaling.
struct Backdrop {
	BackdropId id = BackdropId::Count;
	std::vector<uint32_t> scaled;
	int w = 0, h = 0;
	bool missing[std::size(kFiles)] = {};
};
Backdrop g_backdrop;
std::mutex g_lock;

void ScaleBackdrop(Backdrop &b, const Picture &m, int w, int h)
{
	b.scaled.assign(static_cast<size_t>(w) * h, 0);
	b.w = w;
	b.h = h;
	const float scale = std::max(static_cast<float>(w) / m.w, static_cast<float>(h) / m.h);
	const float offX = (m.w - w / scale) / 2, offY = (m.h - h / scale) / 2;
	if (scale < 1.0f) {
		// Smaller than the picture (a 4K map on a 1080p screen): each pixel is the mean of the picture's pixels it covers, so the
		// map's thin lines stay whole instead of breaking into steps.
		std::vector<int> from(w + 1), rowFrom(h + 1);
		for (int x = 0; x <= w; x++) from[x] = std::max(0, std::min(m.w, static_cast<int>(offX + x / scale + 0.5f)));
		for (int y = 0; y <= h; y++) rowFrom[y] = std::max(0, std::min(m.h, static_cast<int>(offY + y / scale + 0.5f)));
		for (int y = 0; y < h; y++) {
			const int ya = rowFrom[y], yb = std::max(ya + 1, rowFrom[y + 1]);
			uint32_t *out = &b.scaled[static_cast<size_t>(y) * w];
			for (int x = 0; x < w; x++) {
				const int xa = from[x], xb = std::max(xa + 1, from[x + 1]);
				uint32_t sum[3] = {0, 0, 0}, n = 0;
				for (int sy = ya; sy < yb && sy < m.h; sy++) {
					const uint32_t *row = &m.px[static_cast<size_t>(sy) * m.w];
					for (int sx = xa; sx < xb && sx < m.w; sx++) {
						sum[0] += row[sx] & 255;
						sum[1] += (row[sx] >> 8) & 255;
						sum[2] += (row[sx] >> 16) & 255;
						n++;
					}
				}
				out[x] = n ? (sum[0] / n) | ((sum[1] / n) << 8) | ((sum[2] / n) << 16) : 0;
			}
		}
		return;
	}
	std::vector<int> x0(w), x1(w);
	std::vector<uint32_t> fx(w);
	for (int x = 0; x < w; x++) {
		const float sx = std::max(0.0f, std::min(m.w - 1.0f, offX + (x + 0.5f) / scale - 0.5f));
		x0[x] = static_cast<int>(sx);
		x1[x] = std::min(m.w - 1, x0[x] + 1);
		fx[x] = static_cast<uint32_t>((sx - x0[x]) * 256);
	}
	for (int y = 0; y < h; y++) {
		const float sy = std::max(0.0f, std::min(m.h - 1.0f, offY + (y + 0.5f) / scale - 0.5f));
		const int y0 = static_cast<int>(sy), y1 = std::min(m.h - 1, y0 + 1);
		const uint32_t fy = static_cast<uint32_t>((sy - y0) * 256);
		const uint32_t *r0 = &m.px[static_cast<size_t>(y0) * m.w], *r1 = &m.px[static_cast<size_t>(y1) * m.w];
		uint32_t *out = &b.scaled[static_cast<size_t>(y) * w];
		for (int x = 0; x < w; x++) {
			const uint32_t a = r0[x0[x]], bb = r0[x1[x]], c = r1[x0[x]], d = r1[x1[x]], wx = fx[x];
			uint32_t px = 0;
			for (int shift = 0; shift < 24; shift += 8) {
				const uint32_t top = ((a >> shift) & 255) * (256 - wx) + ((bb >> shift) & 255) * wx;
				const uint32_t bottom = ((c >> shift) & 255) * (256 - wx) + ((d >> shift) & 255) * wx;
				px |= ((top * (256 - fy) + bottom * fy) >> 16) << shift;
			}
			out[x] = px;
		}
	}
}

// Keep the header and footer legible on bright skies. Native previews have their menu on the left instead.
void Shade(Backdrop &b, bool preview)
{
	const int w = b.w, h = b.h;
	for (int y = 0; y < h; y++) {
		const int edge = std::min(y, h - 1 - y);
		const int light = std::clamp(edge * 880 / h + 8, 78, 244);
		uint32_t *row = b.scaled.data() + static_cast<size_t>(y) * w;
		for (int x = 0; x < w; x++) {
			const uint32_t level = preview ? std::clamp(x * 480 / w - 76, 84, 256) : light;
			const uint32_t px = row[x];
			row[x] = (((px & 0xff00ff) * level >> 8) & 0xff00ff) | (((px & 0xff00) * level >> 8) & 0xff00) |
				(preview ? 0xff000000u : 0u);
		}
	}
}

bool Prepare(Backdrop &b, BackdropId id, int w, int h)
{
	const size_t i = static_cast<size_t>(id);
	if (b.missing[i]) return false;
	if (b.id == id && b.w == w && b.h == h) return true;
	Picture picture;
	if (!LoadPicture(BrandFile(kFiles[i]), picture)) {
		b.missing[i] = true;
		LogW("ui", "missing or unreadable backdrop: brand/%ls", kFiles[i]);
		return false;
	}
	ScaleBackdrop(b, picture, w, h);
	if (id != BackdropId::Default) Shade(b, id == BackdropId::Editor || id == BackdropId::Tutorial);
	b.id = id;
	return true;
}

}

bool PaintMenuBackdrop(uint32_t *buf, int w, int h, BackdropId id)
{
	if (!buf || w <= 0 || h <= 0 || static_cast<size_t>(id) >= std::size(kFiles)) return false;
	std::lock_guard<std::mutex> guard(g_lock);
	if (!Prepare(g_backdrop, id, w, h)) {
		if (id == BackdropId::Editor || id == BackdropId::Tutorial || !Prepare(g_backdrop, BackdropId::Default, w, h)) return false;
	}
	GdiFlush();
	std::copy(g_backdrop.scaled.begin(), g_backdrop.scaled.end(), buf);
	return true;
}

}
