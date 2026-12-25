// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 THIONG
// Part of Imperivm Liga Steam. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#include "ui/spectatorpov.h"

#include <algorithm>
#include <cstdlib>
#include <utility>

#include "game/bigmap.h"
#include "game/controls.h"
#include "game/playerpov_capture.h"
#include "game/worldcam.h"
#include "i18n/tr.h"
#include "net/spectator.h"
#include "ui/modui_internal.h"

using namespace modui_impl;

namespace {
std::wstring SelectionLabel(const PovSelection &pick)
{
	std::string name;
	switch (pick.kind) {
	case PovSelectionKind::Hero: name = pick.held ? Tr("Garrisoned hero") : Tr("Hero"); break;
	case PovSelectionKind::Fort: name = Tr("Fort"); break;
	case PovSelectionKind::Forum: name = Tr("Forum"); break;
	case PovSelectionKind::Barracks: name = Tr("Barracks"); break;
	case PovSelectionKind::Village: name = Tr("Village"); break;
	case PovSelectionKind::Building: name = Tr("Building"); break;
	default: return {};
	}
	if (pick.maximum > 0) name += "  " + std::to_string(pick.health) + "/" + std::to_string(pick.maximum);
	return W(name);
}
}

SpectatorPovPicture SpectatorPovPrepare(int width, int height)
{
	SpectatorPovPicture picture;
	PlayerPovView view;
	if (width <= 0 || height <= 0 || !SpectatorFollowPov(view)) return picture;
	SpectatorState state;
	if (!SpectatorControls(state) || state.follow != view.player || state.followPaused || state.busy) return picture;
	const bool classic = BigMapShown(), overview = WorldCamAt(WorldCamNow()).overview;
	if (view.wholeMap != (classic || overview)) return picture;
	picture.width = width;
	picture.height = height;
	picture.rgb = state.followRgb;
	auto project = [width, height, classic, &view](const PovPoint &point) {
		SpectatorPovPicture::Point pixel;
		if (!view.CanProject(point.space, classic) || !PlayerPovScreenPoint(point, classic, width, height, pixel.x, pixel.y))
			return SpectatorPovPicture::Point{};
		return pixel;
	};
	picture.cursor = project(view.cursor);
	picture.dragStart = project(view.dragStart);
	for (const PlayerPovClick &click : view.clicks) {
		if (click.clock > view.clock || view.clock - click.clock >= kPovClickMs) continue;
		const auto at = project(click.point);
		const auto &point = click.point;
		std::wstring command = point.space == PovSpace::Bar && point.command ? W(ControlsPovCommandName(point.command)) : L"";
		if (at.x < 0 && command.empty()) continue;
		picture.clicks.push_back({at, click.button, view.clock - click.clock, std::move(command)});
	}
	picture.overview = view.wholeMap;
	picture.units.reserve(view.selection.size());
	for (uint16_t handle : view.selection) {
		const auto pick = PlayerPovSelection(view.player, handle, classic, width, height);
		if (pick.kind == PovSelectionKind::None) continue;
		if (pick.kind == PovSelectionKind::Unit) {
			if (pick.x >= 0) picture.units.push_back({pick.x, pick.y});
		} else picture.selected.push_back(pick);
	}
	if (picture.selected.size() == 1) picture.selectionLabel = SelectionLabel(picture.selected.front());
	if (picture.cursor.x < 0 && picture.clicks.empty() && picture.units.empty() && picture.selected.empty()) return {};
	return picture;
}

namespace {
constexpr int kRingWidth = 22, kRingHeight = 10;

bool InSelectionRing(double x, double y)
{
	// The inner ellipse sits one design pixel inside the outer ellipse on all four sides.
	return InUnitEllipse(x, y) && !InUnitEllipse((x * kRingWidth - 1) / (kRingWidth - 2), (y * kRingHeight - 1) / (kRingHeight - 2));
}

void DrawSelection(uint32_t *buf, int width, int height, const std::vector<SpectatorPovPicture::Point> &units, float scale, COLORREF ink, COLORREF shadow)
{
	if (units.empty()) return;
	const int w = static_cast<int>(kRingWidth * scale + 0.5f), h = static_cast<int>(kRingHeight * scale + 0.5f);
	const auto ring = CachedShapeMask(InSelectionRing, w, h);
	Surface surface{buf, width, height, width};
	for (const auto &unit : units) {
		const int left = unit.x - w / 2, top = unit.y - h / 2;
		for (int y = 0; y < h; y++) {
			for (int x = 0; x < w; x++) {
				const uint8_t coverage = ring[y * w + x];
				if (!coverage) continue;
				const float alpha = coverage / 255.0f;
				surface.Blend(left + x, top + y + 1, shadow, 0.55f * alpha);
				surface.Blend(left + x, top + y, ink, 0.9f * alpha);
			}
		}
	}
}

void DrawTag(uint32_t *buf, int width, int height, const std::wstring &text, float anchorX, float anchorY, float gap, float s)
{
	if (!g_spec.text.Ensure(400, 64)) return;
	EnsureFonts(s);
	SelectObject(g_spec.text.dc, g_fonts[3]);
	SIZE size = {};
	if (!GetTextExtentPoint32W(g_spec.text.dc, text.data(), static_cast<int>(text.size()), &size)) return;
	const float pad = 6 * s;
	const float w = std::min({static_cast<float>(width), 400.0f, size.cx + 2 * pad + 1});
	const float h = std::min(static_cast<float>(height), 22 * s);
	const float x = std::clamp(anchorX - w / 2, 0.0f, width - w);
	const float y = std::clamp(anchorY < h + gap ? anchorY + gap : anchorY - h - gap, 0.0f, height - h);
	FillRound(buf, width, height, x, y, w, h, 3 * s, pal::panel, 0.93f);
	DrawLabel(buf, width, height, text, x + pad, y, w - 2 * pad, h, DT_CENTER | DT_END_ELLIPSIS, pal::text, 1);
}

// Keep the marker legible over a roof without covering the building or the unit's feet.
void DrawSelectedObjects(uint32_t *buf, int width, int height, const SpectatorPovPicture &picture, float s, COLORREF ink, COLORREF dark)
{
	for (const auto &pick : picture.selected) {
		const bool hero = pick.kind == PovSelectionKind::Hero;
		const float halfW = (picture.overview ? 9 : hero ? 18 : 46) * s;
		const float halfH = (picture.overview ? 7 : hero ? 23 : 33) * s;
		const float cx = pick.x >= 0 ? static_cast<float>(pick.x) : width / 2.0f;
		const float cy = pick.x >= 0 ? pick.y - (picture.overview ? 0.0f : halfH * 0.68f) : height * 0.80f;
		if (pick.x >= 0) {
			const float arm = (picture.overview ? 5 : hero ? 9 : 15) * s;
			for (int dx : {-1, 1}) for (int dy : {-1, 1}) {
				const float x = cx + dx * halfW, y = cy + dy * halfH;
				const auto corner = [&](float t, COLORREF color) {
					FillRound(buf, width, height, x - (dx > 0 ? arm : 0) - t, y - t, arm + 2 * t, 2 * t, t, color, 0.96f);
					FillRound(buf, width, height, x - t, y - (dy > 0 ? arm : 0) - t, 2 * t, arm + 2 * t, t, color, 0.96f);
				};
				corner(2 * s, dark);
				corner(s, ink);
			}
		}
		if (!picture.selectionLabel.empty()) DrawTag(buf, width, height, picture.selectionLabel, cx, cy, halfH + 5 * s, s);
	}
}
}

void SpectatorPovDraw(uint32_t *buf, int width, int height, const SpectatorPovPicture &picture)
{
	if (!buf || width <= 0 || height <= 0 || width != picture.width || height != picture.height) return;
	const float s = ScreenViewFor(width, height).s;
	const COLORREF dark = RGB(21, 18, 15), light = RGB(255, 250, 237);
	const COLORREF player = RGB((picture.rgb >> 16) & 255, (picture.rgb >> 8) & 255, picture.rgb & 255);
	DrawSelection(buf, width, height, picture.units, picture.overview ? s * 0.55f : s, light, dark);
	DrawSelectedObjects(buf, width, height, picture, s, light, dark);
	const auto &pointer = picture.cursor;
	const auto &start = picture.dragStart;
	if (start.x >= 0 && pointer.x >= 0) {
		const int left = std::min(start.x, pointer.x), top = std::min(start.y, pointer.y);
		const int w = std::abs(start.x - pointer.x), h = std::abs(start.y - pointer.y);
		if (w > 2 && h > 2) {
			StrokeRound(buf, width, height, left - 1.0f, top - 1.0f, w + 2.0f, h + 2.0f, 0, 3 * s, dark, 0.85f);
			StrokeRound(buf, width, height, static_cast<float>(left), static_cast<float>(top), static_cast<float>(w), static_cast<float>(h), 0, s, light, 0.95f);
		}
	}
	const SpectatorPovPicture::Click *latestCommand = nullptr;
	for (const auto &click : picture.clicks) {
		if (!click.command.empty() && (!latestCommand || latestCommand->age >= click.age)) latestCommand = &click;
		if (click.at.x < 0) continue;
		const float elapsed = static_cast<float>(click.age) / kPovClickMs;
		const float radius = (7 + 13 * elapsed) * s, alpha = 1.0f - elapsed;
		auto ring = [&](float r, COLORREF color, float thickness) {
			StrokeRound(buf, width, height, click.at.x - r, click.at.y - r, 2 * r, 2 * r, r, thickness, color, alpha);
		};
		const bool right = click.button == PovClick::Right;
		const COLORREF ink = right ? RGB(255, 204, 93) : light;
		ring(radius + s, dark, 4 * s);
		ring(radius, ink, 2 * s);
		if (right) ring(radius - 4 * s, ink, 1.5f * s);
	}
	if (latestCommand) {
		const auto &at = latestCommand->at;
		DrawTag(buf, width, height, latestCommand->command, at.x >= 0 ? static_cast<float>(at.x) : width / 2.0f,
			at.x >= 0 ? static_cast<float>(at.y) : static_cast<float>(height), 12 * s, s);
	}
	if (pointer.x < 0) return;
	// The tip stays at the remote hotspot. The player's colour sits inside a high-contrast arrow on both light and dark terrain.
	static const std::vector<std::vector<ShapePoint>> arrow = {{{0, 0}, {0, 19}, {4.4f, 15}, {7.4f, 21}, {11, 19.3f}, {8, 13.5f}, {14, 13.5f}}};
	FillShape(buf, width, height, arrow, static_cast<float>(pointer.x), static_cast<float>(pointer.y), s, dark, 1);
	FillShape(buf, width, height, arrow, pointer.x + 1.3f * s, pointer.y + 3.3f * s, 0.72f * s, light, 1);
	FillTriangle(buf, width, height, pointer.x + 3 * s, pointer.y + 7 * s, pointer.x + 3 * s, pointer.y + 14 * s,
		pointer.x + 7.5f * s, pointer.y + 11.5f * s, player, 1);
}
