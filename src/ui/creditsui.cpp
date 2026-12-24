// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 THIONG
// Part of Imperivm Liga Steam. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#include "ui/creditsui.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include "core/creditstext.h"
#include "core/log.h"
#include "core/modcredits.h"
#include "game/credits.h"
#include "i18n/tr.h"
#include "net/steamnet.h"
#include "ui/creditsui_view.h"
#include "ui/fullscreen.h"
#include "ui/modui.h"
#include "ui/widgets.h"

using namespace ui;
using namespace creditsui;

namespace {

const DWORD kCloseTimeoutMs = 2000;
const int kWheelStep = 60, kKeyStep = 40;
// A stall of the drawing slows the text down for a moment instead of making it jump.
const double kMaxStep = 0.1;

struct State {
	void *dlg = nullptr;
	View view;
	std::vector<Hit> hits;
	PaintOut out;
	float scale = 1.0f;
	int speed = 100;
	LARGE_INTEGER last = {};
	bool mouseDown = false, dragging = false;
	int dragY = 0;
	double dragScroll = 0;
	double creditsScroll = 0;
	DWORD closedAt = 0;
};

std::mutex g_lock;
State g_s;
Canvas g_canvas;
unsigned g_stamp = 0;

std::string LegalDocument(const wchar_t *name)
{
	HMODULE self = nullptr;
	if (GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
		reinterpret_cast<LPCWSTR>(&LegalDocument), &self)) {
		const HRSRC res = FindResourceW(self, name, reinterpret_cast<LPCWSTR>(RT_RCDATA));
		const HGLOBAL loaded = res ? LoadResource(self, res) : nullptr;
		const auto *text = loaded ? static_cast<const char *>(LockResource(loaded)) : nullptr;
		if (text && SizeofResource(self, res)) return std::string(text, SizeofResource(self, res));
	}
	LogE("ui", "credits: missing license resource");
	return Tr("Document unavailable. Select Source code to view the license files online.");
}

// On the game thread: the game's text is read once, when its screen opens.
std::shared_ptr<Content> Build()
{
	auto c = std::make_shared<Content>();
	c->mod = LigaSteamCredits();
	c->legal = {LegalDocument(L"LIGA_GPL"), LegalDocument(L"LIGA_STEAMWORKS_EXCEPTION"), LegalDocument(L"LIGA_THIRD_PARTY")};
	std::string text;
	if (CreditsGameText(text)) c->game = ParseCredits(text);
	c->stamp = ++g_stamp;
	return c;
}

void SelectPage(State &st, int page)
{
	if (st.view.legalPage < 0) st.creditsScroll = st.view.scroll;
	st.view.legalPage = page;
	st.view.scroll = page < 0 ? st.creditsScroll : 0;
	st.dragging = false;
	st.hits.clear();
	st.out = {};
}

// Closing the game screen and opening the browser must happen outside the lock.
bool Act(State &st, int action, int arg, std::string &url)
{
	View &v = st.view;
	switch (action) {
	case kActJump:
		if (v.legalPage >= 0) {
			if (arg >= 0 && arg < static_cast<int>(v.content->legal.size())) SelectPage(st, arg);
		} else if (arg >= 0 && arg < static_cast<int>(st.out.entries.size())) v.scroll = st.out.entries[arg];
		return false;
	case kActLicense: SelectPage(st, 0); return false;
	case kActBack: SelectPage(st, -1); return false;
	case kActSource: url = v.content->mod.sourceUrl; return false;
	case kActPause: v.paused = !v.paused; return false;
	case kActClose: return true;
	default: return false;
	}
}

bool Handle(UINT msg, WPARAM wp, LPARAM lp, bool &close, std::string &url)
{
	std::lock_guard<std::mutex> lock(g_lock);
	State &st = g_s;
	View &v = st.view;
	const POINT at = {static_cast<short>(LOWORD(lp)), static_cast<short>(HIWORD(lp))};
	switch (msg) {
	case WM_MOUSEMOVE:
		v.mouseX = at.x;
		v.mouseY = at.y;
		if (st.dragging) v.scroll = st.dragScroll - (at.y - st.dragY) / static_cast<double>(st.scale);
		// The game moves its cursor with these.
		return false;
	case WM_LBUTTONDOWN:
	case WM_LBUTTONDBLCLK: {
		st.mouseDown = true;
		int arg = 0;
		const int action = HitActionAt(st.hits, at, arg, kActNone);
		if (action != kActNone) close = Act(st, action, arg, url);
		else if (PtInRect(&st.out.column, at)) {
			st.dragging = true;
			st.dragY = at.y;
			st.dragScroll = v.scroll;
		}
		return true;
	}
	case WM_LBUTTONUP:
		st.mouseDown = false;
		st.dragging = false;
		return true;
	case WM_MOUSEWHEEL:
		v.scroll -= GET_WHEEL_DELTA_WPARAM(wp) * kWheelStep / static_cast<double>(WHEEL_DELTA);
		return true;
	case WM_KEYDOWN:
		switch (wp) {
		case VK_ESCAPE:
			if (v.legalPage >= 0) SelectPage(st, -1);
			else close = true;
			break;
		case VK_SPACE: if (v.legalPage < 0) v.paused = !v.paused; break;
		case VK_TAB: if (v.legalPage < 0) v.fast = !v.fast; break;
		case VK_UP: v.scroll -= kKeyStep; break;
		case VK_DOWN: v.scroll += kKeyStep; break;
		case VK_PRIOR: v.scroll -= st.out.viewport * 0.8; break;
		case VK_NEXT: v.scroll += st.out.viewport * 0.8; break;
		case VK_HOME: v.scroll = 0; break;
		case VK_END:
			if (v.legalPage >= 0) v.scroll = st.out.maxScroll;
			else if (!st.out.entries.empty()) v.scroll = st.out.entries.back();
			break;
		default: break;
		}
		return true;
	case WM_KEYUP:
	case WM_CHAR:
		return true;
	default:
		return msg >= WM_MOUSEFIRST && msg <= WM_MOUSELAST;
	}
}

void Close()
{
	{
		std::lock_guard<std::mutex> lock(g_lock);
		g_s.closedAt = GetTickCount();
		g_s.dragging = false;
	}
	if (CreditsDialogClose()) return;
	std::lock_guard<std::mutex> lock(g_lock);
	g_s.closedAt = 0;
}

}

void CreditsUiGameTick()
{
	void *dlg = CreditsDialogOpen();
	{
		std::lock_guard<std::mutex> lock(g_lock);
		if (g_s.dlg == dlg) return;
		if (!dlg) {
			g_s = State();
			return;
		}
	}
	std::shared_ptr<Content> c = Build();
	const int speed = CreditsDialogSpeed();
	LogI("ui", "credits: %d lines of the game's text in %d index lines", static_cast<int>(c->game.items.size()),
		static_cast<int>(c->game.index.size()));
	std::lock_guard<std::mutex> lock(g_lock);
	g_s = State();
	g_s.dlg = dlg;
	g_s.speed = speed;
	g_s.view.content = std::move(c);
}

bool CreditsUiNeedsDraw()
{
	void *dlg = CreditsDialogOpen();
	std::lock_guard<std::mutex> lock(g_lock);
	if (!dlg) return false;
	// The game's dialog is open but not read yet: the screen's backdrop already covers it, so it never shows for a frame.
	if (g_s.dlg != dlg) return true;
	return !g_s.closedAt || GetTickCount() - g_s.closedAt < kCloseTimeoutMs;
}

void CreditsUiDraw(uint32_t *buf, int w, int h)
{
	View view;
	std::vector<Hit> previous;
	bool mouseDown = false;
	{
		std::lock_guard<std::mutex> lock(g_lock);
		if (!g_s.dlg || CreditsDialogOpen() != g_s.dlg) {
			if (CreditsDialogOpen()) {
				PanelRender shell(g_canvas, buf, w, h);
				if (BeginFullScreen(shell, ScreenViewFor(w, h), ui::BackdropId::Credits)) shell.End();
			}
			return;
		}
		LARGE_INTEGER now, freq;
		QueryPerformanceCounter(&now);
		QueryPerformanceFrequency(&freq);
		if (g_s.view.legalPage >= 0) {
			g_s.view.scroll = std::clamp(g_s.view.scroll, 0.0, static_cast<double>(g_s.out.maxScroll));
		} else if (g_s.last.QuadPart && !g_s.view.paused && !g_s.dragging && !g_s.closedAt) {
			const double step = std::min(kMaxStep, std::max(0.0, static_cast<double>(now.QuadPart - g_s.last.QuadPart) / freq.QuadPart));
			g_s.view.scroll += g_s.speed * (g_s.view.fast ? 2 : 1) * step;
		}
		g_s.last = now;
		const double period = g_s.out.period;
		if (period > 0 && !g_s.dragging) {
			g_s.view.scroll = std::fmod(g_s.view.scroll, period);
			if (g_s.view.scroll < 0) g_s.view.scroll += period;
		}
		view = g_s.view;
		previous = g_s.hits;
		mouseDown = g_s.mouseDown;
	}
	const float s = ScreenScale(w, h);
	const ScreenView screen = ScreenViewFor(w, h);
	PanelRender r(g_canvas, buf, w, h);
	if (!BeginFullScreen(r, screen, ui::BackdropId::Credits)) return;
	r.Press(previous, mouseDown, {view.mouseX, view.mouseY});
	PaintOut out;
	PaintCreditsScreen(r.p, screen.w, screen.h, s, view, out);
	r.End();
	std::lock_guard<std::mutex> lock(g_lock);
	if (g_s.view.content != view.content || g_s.view.legalPage != view.legalPage) return;
	g_s.hits = std::move(r.hits);
	g_s.out = out;
	g_s.scale = s;
}

bool CreditsUiHandleMessage(UINT msg, WPARAM wp, LPARAM lp)
{
	void *dlg = CreditsDialogOpen();
	if (!dlg || ModUiIsOpen()) return false;
	{
		std::lock_guard<std::mutex> lock(g_lock);
		if (g_s.dlg != dlg) return false;
		if (g_s.closedAt) return (msg >= WM_MOUSEFIRST && msg <= WM_MOUSELAST && msg != WM_MOUSEMOVE) || (msg >= WM_KEYFIRST && msg <= WM_KEYLAST && msg != WM_SYSKEYDOWN && msg != WM_SYSKEYUP);
	}
	bool close = false;
	std::string url;
	const bool consumed = Handle(msg, wp, lp, close, url);
	if (!url.empty()) SteamOpenWebPage(url);
	if (close) Close();
	return consumed;
}
