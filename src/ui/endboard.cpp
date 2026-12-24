// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Imperivm Liga Steam contributors
// Part of Imperivm Liga Steam. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#include "ui/endboard.h"

#include <algorithm>
#include <cstdint>
#include <string>
#include <vector>

#include "ui/brandart.h"
#include "ui/endportrait.h"
#include "ui/gamemenuui_view.h"
#include "ui/widgets.h"

namespace gamemenuui {
namespace {
using namespace ui;
using namespace endstats;
constexpr int kW = kBoardWidth, kH = kBoardHeight;
constexpr int kX = 404, kWidth = 1156;
constexpr int kCols[] = {325, 128, 104, 132, 119, 90, 129, 129};
constexpr UINT kCenter = DT_CENTER | DT_SINGLELINE | DT_VCENTER;
constexpr UINT kLeft = DT_LEFT | DT_SINGLELINE | DT_VCENTER;
constexpr UINT kRight = DT_RIGHT | DT_SINGLELINE | DT_VCENTER;
constexpr COLORREF kCream = RGB(255, 242, 208), kGold = RGB(249, 203, 111), kWhite = RGB(252, 250, 244);
constexpr COLORREF kLine = RGB(140, 113, 74), kBright = RGB(255, 231, 66), kBlack = RGB(12, 9, 6);
constexpr COLORREF kTeam[] = {RGB(33, 113, 43), RGB(149, 53, 38), RGB(39, 82, 147), RGB(97, 63, 135),
	RGB(149, 87, 30), RGB(25, 100, 107), RGB(115, 64, 81), RGB(77, 89, 46)};

struct Labels {
	Painter &p;
	HGDIOBJ original;
	bool raw;

	explicit Labels(Painter &p) : p(p), original(GetCurrentObject(p.dc, OBJ_FONT)), raw(p.raw) { p.raw = true; }
	~Labels()
	{
		p.raw = raw;
		SelectObject(p.dc, original);
	}

	void Font(int size, BrandFace face = BrandFace::UiStrong)
	{
		SelectObject(p.dc, BrandFont(face, std::max(10, p.S(size)), 1.0f));
	}

	void Write(int x, int y, int w, int h, const std::string &text, COLORREF ink = kWhite, UINT align = kCenter, bool caps = false)
	{
		auto draw = [&](int top, COLORREF c) {
			if (caps) p.TextCaps(x, top, w, h, text, c, align, 0);
			else p.Text(x, top, w, h, text, c, align);
		};
		draw(y + std::max(1, static_cast<int>(1.0f / p.s + 0.5f)), kBlack);
		draw(y, ink);
	}
};

COLORREF Shade(COLORREF color, int percent)
{
	const auto part = [percent](int channel) { return std::min(255, channel * percent / 100); };
	return RGB(part(GetRValue(color)), part(GetGValue(color)), part(GetBValue(color)));
}

void Plaque(Painter &p, int x, int y, int w, int h, COLORREF color, COLORREF edge)
{
	if (w <= 0) return;
	const int step = std::max(1, static_cast<int>(1.0f / p.s + 0.5f));
	for (int dy = 0; dy < h; dy += step) {
		const int inset = std::min(w / 2, std::max(0, 7 - std::min(dy, h - 1 - dy)));
		const bool border = !dy || dy + step >= h;
		p.Fill(x + inset, y + dy, w - inset * 2, std::min(h - dy, step),
			border ? edge : Shade(color, 123 - 62 * dy / h));
		if (!border) {
			p.Fill(x + inset, y + dy, 1, step, edge);
			p.Fill(x + w - inset - 1, y + dy, 1, step, edge);
		}
	}
}

std::string Rate(const endstats::Row &r)
{
	if (!r.recorded) return "—";
	const auto text = Ratio(r.sample.values[kStatKilled], r.sample.values[kStatLost]);
	const auto dot = text.find('.');
	return dot == std::string::npos ? text : TrFmt("%s.%s", {text.substr(0, dot), text.substr(dot + 1)});
}

std::string Number(const endstats::Row &r, Column col)
{
	return Grouped(static_cast<int64_t>(Value(r, col)));
}

void Card(Labels &t, const Summary &s)
{
	Painter &p = t.p;
	const auto *star = s.Featured();
	t.Font(star && star->mvp ? 48 : (LoadBrandFonts() ? 26 : 16), BrandFace::Display);
	t.Write(188, 167, 119, 54, star && star->mvp ? Tr("MVP") : Tr("Player"), kGold, kCenter, true);
	if (s.heroPortrait) {
		const RECT at = p.R(153, 290, 186, 187);
		const int saved = SaveDC(p.dc);
		const HRGN mask = CreateEllipticRgn(at.left, at.top, at.right, at.bottom);
		if (saved && mask) {
			ExtSelectClipRgn(p.dc, mask, RGN_AND);
			PaintEndPortrait(p, *s.heroPortrait, 151, 288, 190);
		}
		if (saved) RestoreDC(p.dc, saved);
		if (mask) DeleteObject(mask);
	}
	else {
		PaintOrnament(p, kOrnamentSwords, 190, 328, 112, 112, kGold);
	}
	t.Font(19);
	std::string hero = s.heroName;
	if (s.heroLevel > 0) {
		if (!hero.empty()) hero += "  ·  ";
		hero += TrFmt("Level %s", {std::to_string(s.heroLevel)});
	}
	t.Write(122, 504, 247, 29, hero.empty() ? Tr("No hero recorded") : hero, kGold);
	t.Font(32);
	t.Write(124, 535, 244, 38, star ? star->player.name : "—", kCream);
	t.Font(20);
	t.Write(125, 572, 242, 26, star ? star->civilization : "", kWhite);
	const auto line = [&](int y, const std::string &label, const std::string &value) {
		p.Fill(139, y, 215, 1, kLine);
		t.Font(21);
		t.Write(141, y + 2, 95, 43, label, kCream, kLeft);
		t.Font(26);
		t.Write(237, y + 2, 116, 43, value, kGold, kRight);
	};
	line(604, Tr("Kills"), star ? Number(*star, Kills) : "—");
	line(650, Tr("Hit damage"), star ? Number(*star, Damage) : "—");
	line(696, Tr("K/D"), star ? Rate(*star) : "—");
}

void PlayerLine(Labels &t, const Summary &s, const endstats::Row &r, int y, int h, int team, int count)
{
	auto &p = t.p;
	if (r.mvp) {
		p.Frame(kX + 4, y + 1, kWidth - 8, h - 2, kGold);
		p.Fill(kX + 5, y + 3, 5, h - 6, kBright);
	}
	else p.Fill(kX + 14, y + h - 1, kWidth - 28, 1, RGB(90, 81, 69));
	const auto rgb = r.player.rgb;
	p.Ellipse(kX + 21, y + h / 2 - 9, 18, 18, RGB(rgb >> 16 & 255, rgb >> 8 & 255, rgb & 255));
	const int nameX = kX + 54;
	const int line = std::min(h / 2, 27);
	const int mid = y + h / 2;
	t.Font(std::min(22, h / 2));
	t.Write(nameX, mid - line - 1, kCols[0] - 61, line + 4, r.player.name, r.mvp ? kGold : kWhite, kLeft);
	t.Font(std::min(count > 2 ? 16 : 18, line - 5));
	std::string detail = r.civilization;
	if (count > 2) detail = TrFmt("Team %s", {std::to_string(team + 1)}) + "  ·  " + detail;
	if (r.mvp) detail = Tr("[MVP]") + "  " + detail;
	t.Write(nameX, mid, kCols[0] - 61, line - 2, detail, r.mvp ? kBright : kCream, kLeft);
	int x = kX + kCols[0];
	t.Font(21);
	const auto ink = [&](Column col) { return Leads(s.rows, r, col) ? kBright : kWhite; };
	if (r.recorded) {
		t.Write(x, y, 58, h, Number(r, Kills), ink(Kills), kRight);
		t.Write(x + 58, y, 12, h, "/");
		t.Write(x + 70, y, 58, h, Number(r, Losses), ink(Losses), kLeft);
	}
	else t.Write(x, y, kCols[1], h, "—");
	x += kCols[1];
	int col = 2;
	for (Column field : {KillRatio, Damage, Captures, Level, Gold, Food}) {
		t.Write(x + 3, y, kCols[col] - 6, h, field == KillRatio ? Rate(r) : Number(r, field), ink(field));
		x += kCols[col++];
	}
}

COLORREF TeamColor(int index, int count)
{
	return kTeam[count == 2 ? 1 - index : index % 8];
}

void Roster(Labels &t, const Summary &s, const std::vector<TeamTotal> &teams)
{
	auto &p = t.p;
	const std::string columns[] = {Tr("Player"), Tr("K/D"), Tr("Ratio"), Tr("Hit damage"), Tr("Captures"), Tr("Level"), Tr("Gold"), Tr("Food")};
	static_assert(std::size(columns) == std::size(kCols));
	p.Frame(kX, 155, kWidth, 45, kLine);
	int x = kX;
	for (int col = 0; col < 8; ++col) {
		t.Font(LoadBrandFonts() ? 24 : (col == 2 || col == 5 ? 15 : 19), BrandFace::Display);
		if (col) p.Fill(x, 164, 1, 26, kLine);
		t.Write(x + 3, 155, kCols[col] - 6, 45, columns[col], kCream, kCenter, true);
		x += kCols[col];
	}
	const int n = static_cast<int>(teams.size());
	const bool head = n <= 2;
	const int headerH = head ? 34 : 0;
	const int gap = n > 3 ? 5 : 8;
	const int available = 436 - headerH * n - gap * (n - 1);
	const int height = std::min(86, available / std::max(1, static_cast<int>(s.rows.size())));
	const bool local = n && teams.back().local;
	int y = 207 + (available - height * static_cast<int>(s.rows.size())) / 2;
	for (int i = 0; i < n; ++i) {
		const auto &team = teams[i];
		const COLORREF color = TeamColor(i, n);
		if (head) {
			Plaque(p, kX, y, kWidth, headerH, Shade(color, 80), Shade(color, 185));
			PaintOrnament(p, team.local ? kOrnamentShields : kOrnamentSwords, kX + 18, y + 4, 27, 26, kCream);
			const std::string label = local ? (team.local ? Tr("Your team") : Tr("Opposing team")) : TrFmt("Team %s", {std::to_string(i + 1)});
			t.Font(25, BrandFace::Display);
			t.Write(kX + 56, y, kWidth - 210, headerH, label, kCream, kLeft, true);
			if (team.won) t.Write(kX + kWidth - 187, y, 162, headerH, Tr("Victory"), kGold, kRight, true);
			y += headerH;
		}
		const int start = y;
		for (const auto &row : s.rows) {
			if (row.player.team != team.id) continue;
			PlayerLine(t, s, row, y, height, i, n);
			y += height;
		}
		p.Frame(kX, start, kWidth, y - start, Shade(color, 146));
		p.Fill(kX, start, 4, y - start, Shade(color, 185));
		y += gap;
	}
}

void Totals(Labels &t, const std::vector<TeamTotal> &teams, bool damage)
{
	Painter &p = t.p;
	const int y = damage ? 657 : 715, h = 43;
	const int x = kX + 294, w = kWidth - 294;
	const int count = static_cast<int>(teams.size());
	Plaque(p, kX, y, 274, h, RGB(54, 43, 29), kLine);
	PaintOrnament(p, damage ? kOrnamentSwords : kOrnamentFlag, kX + 15, y + 7, 29, 29, kGold);
	t.Font(26, BrandFace::Display);
	t.Write(kX + 51, y, 213, h, damage ? Tr("Total damage") : Tr("Captures"), kCream, kCenter, true);
	auto total = [&](int i) { return damage ? teams[i].damage : teams[i].captures; };
	if (count == 2) {
		const int64_t left = total(1), right = total(0);
		const int green = ShareWidth(w, left, right);
		if (left < 0 || right < 0 || left + right == 0) Plaque(p, x, y, w, h, RGB(53, 48, 40), kLine);
		else {
			Plaque(p, x, y, green, h, kTeam[0], Shade(kTeam[0], 194));
			Plaque(p, x + green, y, w - green, h, kTeam[1], Shade(kTeam[1], 194));
		}
		t.Font(26);
		t.Write(x + 24, y, w / 2 - 30, h, Grouped(left), kWhite, kLeft);
		t.Write(x + w / 2, y, w / 2 - 24, h, Grouped(right), kWhite, kRight);
	}
	else {
		for (int i = 0; i < count; ++i) {
			const auto color = Shade(TeamColor(i, count), total(i) > 0 ? 100 : 55);
			const int pos = x + w * i / count, span = w * (i + 1) / count - (pos - x) - 3;
			Plaque(p, pos, y, span, h, color, Shade(color, 194));
			t.Font(count > 5 ? 17 : 23);
			t.Write(pos + 4, y, span - 8, h, Grouped(total(i)), total(i) > 0 ? kWhite : kCream);
		}
	}
}

void Actions(Labels &t, const View &v)
{
	const int y = 800, h = 63;
	auto &p = t.p;
	auto button = [&](int x, int w, const std::string &text, int action, int arg) {
		const bool enabled = action && (action != kActButton || arg);
		const bool hot = enabled && p.Hover(x, y, w, h, v.mouseX, v.mouseY);
		Plaque(p, x, y, w, h, hot ? RGB(113, 79, 30) : RGB(54, 39, 23), enabled ? kGold : kLine);
		p.Frame(x + 6, y + 5, w - 12, h - 10, hot ? kGold : kLine);
		t.Font(28, BrandFace::Display);
		t.Write(x + 14, y, w - 28, h, text, enabled ? kCream : kLine, kCenter, true);
		if (enabled) p.AddHit(x, y, w, h, action, arg);
	};
	int stats = 0, quit = 0;
	for (const auto &row : v.rows) {
		if (!row.enabled) continue;
		if (row.id == kEndStatistics) stats = row.id;
		if (row.id == kEndQuit || row.id == kEndQuitReplay) quit = row.id;
	}
	button(415, 307, Tr("Statistics"), kActButton, stats);
	button(744, 242, Tr("View map"), kActEndMap, 0);
	button(1008, 226, Tr("Menu"), kActEndToggle, 0);
	button(1256, 235, Tr("Quit"), kActButton, quit);
}

// Only the frame is cached. The terrain, the native scoreboard and the moving camera are composed on every draw.
struct Frame {
	Picture image;
	std::vector<uint32_t> plate;
	int width = 0, height = 0;

	Frame() { LoadResourcePicture(L"LIGA_END_BOARD", image); }

	void BlendOver(PanelRender &r)
	{
		if (width != r.pw || height != r.ph) {
			if (image.px.empty()) r.p.Fill(0, 0, kW, kH, RGB(18, 14, 11));
			else r.p.Image(0, 0, kW, kH, image.px.data(), image.w, image.h);
			GdiFlush();
			plate.assign(r.canvas.bits, r.canvas.bits + static_cast<size_t>(r.pw) * r.ph);
			width = r.pw;
			height = r.ph;
			const RECT frame = r.p.R(49, 47, 1575, 858);
			const RECT crown = r.p.R(524, 0, 618, 149);
			const RECT table = r.p.R(kX, 155, kWidth, 488);
			const RECT card = r.p.R(124, 504, 244, 240);
			const int fade = std::max(1, r.p.S(18));
			for (int y = 0; y < height; ++y) {
				const bool tableRow = y >= table.top && y < table.bottom;
				const bool cardRow = y >= card.top && y < card.bottom;
				for (int x = 0; x < width; ++x) {
					auto &c = plate[static_cast<size_t>(y) * width + x];
					const bool outside = x < frame.left || x >= frame.right || y >= frame.bottom ||
						(y < frame.top && (x < crown.left || x >= crown.right));
					const unsigned light = std::max({c & 255, (c >> 8) & 255, (c >> 16) & 255});
					const bool text = (tableRow && x >= table.left && x < table.right) ||
						(cardRow && x >= card.left && x < card.right);
					unsigned a = outside ? 0 : std::min(249u, (text ? 150u : 126u) + light);
					if (!outside && y < frame.top) {
						const int edge = std::min({y, x - static_cast<int>(crown.left), static_cast<int>(crown.right) - 1 - x});
						const unsigned opacity = std::min(255u, 255u * edge / fade + light);
						a = a * opacity / 255;
					}
					c = (a << 24) | (((c & 0xff00ff) * a >> 8) & 0xff00ff) | (((c & 0xff00) * a >> 8) & 0xff00);
				}
			}
		}
		for (int y = 0; y < height; ++y) {
			const size_t offset = static_cast<size_t>(y) * width;
			auto *row = r.buf + static_cast<size_t>(y + r.oy) * r.w + r.ox;
			for (int x = 0; x < width; ++x) {
				const uint32_t src = plate[offset + x], dst = row[x], a = src >> 24;
				if (a) {
					const auto rb = ((dst & 0xff00ff) * (256 - a) >> 8) & 0xff00ff;
					const auto g = ((dst & 0x00ff00) * (256 - a) >> 8) & 0x00ff00;
					row[x] = OpacityOver(dst, a) | ((src & 0xffffff) + rb + g);
				}
				r.canvas.bits[offset + x] = row[x];
			}
		}
	}
};
}

bool BeginEndBoard(ui::PanelRender &r, int players)
{
	if (r.w < 1 || r.h < 1) return false;
	const auto layout = EndBoardLayoutFor(r.w, r.h, players);
	if (!r.Begin(kW, kH, 0, false, layout.scale)) return false;
	r.p.ox = r.ox = layout.x;
	r.p.oy = r.oy = layout.y;
	static Frame frame;
	frame.BlendOver(r);
	return true;
}

void PaintEndBoard(ui::Painter &p, const View &v)
{
	Labels t(p);
	Result result = Result::Unknown;
	for (const auto &row : v.end.rows) if (row.player.local) result = row.result;
	const auto title = result == Result::Victory ? Tr("Victory") : result == Result::Defeat ? Tr("Defeat") : Tr("Summary");
	t.Font(80, BrandFace::Display);
	t.Write(596, 0, 480, 86, title, result == Result::Defeat ? RGB(255, 158, 113) : kGold, kCenter, true);
	t.Font(23);
	const std::string time = StatsFormatTime(v.end.clockMs);
	const int clockWidth = std::min(145, p.TextWidth(time) + 10);
	std::string mode = v.end.title;
	if (p.TextWidth(mode) > 425 - clockWidth) mode = mode.substr(0, mode.find(" - "));
	if (p.TextWidth(mode) > 425 - clockWidth) t.Font(19);
	const int nameWidth = std::min(432 - clockWidth, p.TextWidth(mode) + 8);
	const int left = (kW - clockWidth - nameWidth - 24) / 2;
	t.Write(left, 89, nameWidth, 35, mode, kCream);
	p.Diamond(left + nameWidth + 12, 107, 3, kGold);
	t.Font(23);
	t.Write(left + nameWidth + 24, 89, clockWidth, 35, time, kCream);
	const auto teams = Teams(v.end);
	Card(t, v.end);
	Roster(t, v.end, teams);
	Totals(t, teams, true);
	Totals(t, teams, false);
	Actions(t, v);
}
}
