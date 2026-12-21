// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 THIONG
// Part of Imperivm Resurrected. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#include "ui/mpui_internal.h"

#include <algorithm>
#include <utility>

namespace mpui_impl {
namespace {
constexpr UINT kLine = DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS;

const Clan *HostClan(const WarPanel &v)
{
	if (v.loading || !v.error.empty() || !v.directory || !v.me || v.directory->mine.leader != v.me) return nullptr;
	return &v.directory->mine;
}
}

void PaintWar(Painter &p, const State &st)
{
	const WarPanel &v = st.warDraft;
	const Clan *mine = HostClan(v);
	const ScreenLayout l = ScreenLayoutFor(st.viewW, st.viewH, false);
	const int mx = st.mouseX, my = st.mouseY;
	const int width = std::min(1280, l.w - 2 * l.margin), left = (l.w - width) / 2;
	const int gap = 24, pad = 32, col = (width - gap) / 2, w = col - 2 * pad;
	const int h = std::min(mine ? 524 : 318, l.h - l.top - l.margin), x = left + pad, rx = x + col + gap, y = l.top + pad;
	const int by = l.top + h - pad - 48;
	PaintGlassCard(p, left, l.top, col, h);
	PaintGlassCard(p, left + col + gap, l.top, col, h);
	PaintSectionLabel(p, x, y, w, 26, "Your clan");
	if (mine) {
		p.Font(1);
		p.raw = true;
		p.Text(x, y + 34, w - 164, 44, mine->tag, pal::text, kLine);
		p.raw = false;
		p.Button(x + w - 150, y + 34, 150, 44, "Refresh", kWarRefresh, 0, mx, my);
		PaintClanRoster(p, st, *mine, x, y + 102, w, by + 48 - (y + 102), false);
	}
	else {
		p.Font(0);
		if (v.loading) p.Text(x, y + 56, w, 44, "Loading...", pal::textDim, kLine);
		else if (!v.error.empty() || !v.directory) {
			p.TextWrapped(x, y + 60, w, by - y - 76, v.error.empty() ? Tr("Could not load your local clan.") : v.error, pal::warn);
			p.Button(x, by, w, 48, "Retry", kWarRefresh, 0, mx, my, true, true);
		}
		else {
			p.TextWrapped(x, y + 60, w, by - y - 76, Tr("Create a clan on this PC and add players by SteamID64 to try WAR CLANS."), pal::text);
			p.Button(x, by, w, 48, "Create clan", kClans, 0, mx, my, true, true);
		}
	}
	p.Font(2);
	p.Text(rx, y, w - 168, 40, "WAR CLANS", pal::redText, kLine);
	p.Font(4);
	p.TextCaps(rx + w - 168, y, 168, 40, "Local test", pal::warn, DT_RIGHT | DT_VCENTER | DT_SINGLELINE, 1);
	p.Font(0);
	p.TextWrapped(rx, y + 56, w, 100, Tr("The Steam room shows your clan tag. Only players on your local roster can join, even by invitation."), pal::text);
	if (!mine) {
		p.Button(rx, by, w, 48, "Normal room", kWarOff, 0, mx, my);
		return;
	}
	const int sy = y + 166;
	p.Fill(rx, sy - 20, w, 1, pal::hairline);
	PaintSwitch(p, rx, sy, v.academy, Tr("Include academy players"), !mine->academy.empty(), kWarAcademy, 0, mx, my);
	p.Font(3);
	p.TextWrapped(rx, sy + 38, w, 54, mine->academy.empty() ? Tr("Add academy players in Clans to enable this option.") :
		Tr("WAR CLANS rooms do not allow spectators."), pal::textDim);
	if (by - sy >= 190) {
		PaintSectionLabel(p, rx, sy + 104, w, 24, "In-game preview");
		p.Font(1);
		p.raw = true;
		p.Text(rx, sy + 138, w, 32, ClanLabel(mine->tag, v.academy ? ClanRole::Academy : ClanRole::Member,
			v.academy ? Tr("Academy player") : st.player), pal::text, kLine);
		p.raw = false;
	}
	const int bw = (w - 16) / 2;
	p.Button(rx, by, bw, 48, "Normal room", kWarOff, 0, mx, my);
	p.Button(rx + bw + 16, by, bw, 48, "Apply WAR CLANS", kWarApply, 0, mx, my, true, true);
}

void WarAction(int action)
{
	WarPanel &v = g_s.warDraft;
	if (action == kWarOpen && g_s.view == kViewCreate && g_s.createVisibility != 3) {
		v = {};
		v.me = SteamOwnId();
		FocusField(kNoField);
		g_s.scrolls.pos.erase(kPaneWarRoster);
		g_s.view = kViewWar;
		RequestWarDirectory();
		return;
	}
	if (g_s.view != kViewWar) return;
	if (action == kWarOff) {
		FocusField(kNoField);
		v = {};
		g_s.war = {};
		g_s.view = kViewCreate;
		return;
	}
	if (v.loading || g_s.createVisibility == 3 || v.me != SteamOwnId()) return;
	if (action == kWarRefresh) {
		g_s.scrolls.pos.erase(kPaneWarRoster);
		RequestWarDirectory();
		return;
	}
	const Clan *mine = HostClan(v);
	if (!mine) return;
	if (action == kWarAcademy && !mine->academy.empty()) v.academy = !v.academy;
	if (action == kWarApply) {
		FocusField(kNoField);
		v.enabled = true;
		g_s.war = std::move(v);
		v = {};
		g_s.view = kViewCreate;
	}
}
}
