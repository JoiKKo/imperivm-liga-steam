// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 THIONG
// Part of Imperivm Liga Steam. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#include "ui/mpui_internal.h"

#include <algorithm>
#include <utility>

#include "net/steamclans.h"
#include "ui/clancrest.h"

namespace mpui_impl {
namespace {
constexpr int kOpponentsPane = kPaneIdBase + 0x25;
constexpr UINT kLine = DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS;

const Clan *HostClan(const WarPanel &v)
{
	if (v.loading || !v.error.empty() || !v.directory || !v.me || v.directory->mine.leader != v.me) return nullptr;
	return &v.directory->mine;
}

const ClanSummary *Opponent(const WarPanel &v)
{
	if (!v.directory || !v.opponent) return nullptr;
	for (const ClanSummary &c : v.directory->clans) {
		if (c.leader == v.opponent && c.leader != v.me) return &c;
	}
	return nullptr;
}

bool HasAcademy(const WarPanel &v, const Clan &mine)
{
	const ClanSummary *other = Opponent(v);
	return !mine.academy.empty() || (other && other->academy > 0);
}

void PaintOpponents(Painter &p, const State &st, const Clan &mine, int x, int y, int w, int by)
{
	const WarPanel &v = st.warDraft;
	const ClanSummary *other = Opponent(v);
	const int mx = st.mouseX, my = st.mouseY, rw = w - 14;
	const bool academy = HasAcademy(v, mine);
	p.Font(3);
	p.TextWrapped(x, y + 48, w, 82, Tr("Both leaders must play. Ranked wars require equal teams of 1 to 4 players, one clan per side and no AI."), pal::textDim);
	PaintSectionLabel(p, x, y + 136, 140, 28, "Opponent");
	p.Font(1);
	p.raw = true;
	p.Text(x + 144, y + 136, w - 144, 28, other ? other->tag : Tr("Clan practice"), pal::warn, DT_RIGHT | DT_SINGLELINE | DT_VCENTER);
	p.raw = false;
	p.Fill(x, y + 170, w, 1, pal::lineStrong);
	PaintSwitch(p, x, by - 48, v.academy && academy, Tr("Include academy players"), academy, kWarAcademy, 0, mx, my);
	const auto &list = v.directory->clans;
	const int rowH = 48;
	// The practice choice replaces the host's own entry.
	PaneSpec spec{kOpponentsPane, x, y + 176, w, by - y - 236, static_cast<int>(list.size()) * rowH, -1, &st.dropBar, mx, my};
	ScrollPane pane(p, spec, st.scrolls.Of(spec.id));
	int row = 0;
	for (int i = -1; i < static_cast<int>(list.size()); ++i) {
		const ClanSummary *c = i < 0 ? nullptr : &list[i];
		if (c && c->leader == v.me) continue;
		const int ry = pane.Top() + row++ * rowH;
		if (!pane.Shows(ry, rowH)) continue;
		const bool on = c == other, hot = p.Hover(x, ry, rw, rowH, mx, my);
		if (on || hot) p.Fill(x, ry, rw, rowH, hot ? pal::wellHover : pal::well);
		if (on) p.Fill(x, ry, 3, rowH, pal::red);
		p.Font(1);
		p.raw = true;
		if (c) PaintClanCrest(p, x + 7, ry + 2, 44, ClanCrestId(c->leader, c->crest));
		p.Text(x + (c ? 60 : 12), ry, rw - (c ? 246 : 198), rowH, c ? c->tag : Tr("Clan practice"), on ? pal::warn : pal::text, kLine);
		p.raw = false;
		p.Font(3);
		p.Text(x + rw - 182, ry, 170, rowH, c ? std::to_string(c->points) + "  " + Tr("Points") : Tr("No points"), pal::caption, DT_RIGHT | DT_SINGLELINE | DT_VCENTER);
		p.Fill(x, ry + rowH - 1, rw, 1, pal::hairline);
		p.AddHit(x, ry, rw, rowH, kWarOpponent, i + 1);
	}
}
}

void PaintWar(Painter &p, const State &st)
{
	const WarPanel &v = st.warDraft;
	const bool online = steamclans::Enabled();
	const Clan *mine = HostClan(v);
	const ScreenLayout l = ScreenLayoutFor(st.viewW, st.viewH, false);
	const int mx = st.mouseX, my = st.mouseY;
	const int width = std::min(1280, l.w - 2 * l.margin), left = (l.w - width) / 2;
	const int gap = 24, pad = 32, col = (width - gap) / 2, w = col - 2 * pad;
	const int h = std::min(mine ? (online ? 650 : 524) : 318, l.h - l.top - l.margin), x = left + pad, rx = x + col + gap, y = l.top + pad;
	const int by = l.top + h - pad - 48;
	PaintGlassCard(p, left, l.top, col, h);
	PaintGlassCard(p, left + col + gap, l.top, col, h);
	PaintSectionLabel(p, x, y, w, 26, "Your clan");
	if (mine) {
		p.Font(1);
		p.raw = true;
		const auto &clans = v.directory->clans;
		const auto home = std::find_if(clans.begin(), clans.end(), [&](const ClanSummary &c) { return c.leader == mine->leader; });
		const int inset = home == clans.end() ? 0 : 56;
		if (inset) PaintClanCrest(p, x, y + 34, 44, ClanCrestId(home->leader, home->crest));
		p.Text(x + inset, y + 34, w - 164 - inset, 44, mine->tag, pal::text, kLine);
		p.raw = false;
		p.Button(x + w - 150, y + 34, 150, 44, "Refresh", kWarRefresh, 0, mx, my);
		PaintClanRoster(p, st, *mine, x, y + 102, w, by + 48 - (y + 102), false);
	}
	else {
		p.Font(0);
		if (v.loading) p.Text(x, y + 56, w, 44, "Loading...", pal::textDim, kLine);
		else if (!v.error.empty() || !v.directory) {
			p.TextWrapped(x, y + 60, w, by - y - 76, v.error.empty() ? Tr(online ? "Could not load clans from Steam." : "Could not load your local clan.") : v.error, pal::warn);
			p.Button(x, by, w, 48, "Retry", kWarRefresh, 0, mx, my, true, true);
		}
		else {
			p.TextWrapped(x, y + 60, w, by - y - 76, Tr(online ? "Only a clan leader can host WAR CLANS." :
				"Create a clan on this PC and add players by SteamID64 to try WAR CLANS."), pal::text);
			p.Button(x, by, w, 48, online ? "Clans" : "Create clan", kClans, 0, mx, my, true, true);
		}
	}
	p.Font(2);
	p.Text(rx, y, w - 168, 40, "WAR CLANS", pal::redText, kLine);
	p.Font(4);
	p.TextCaps(rx + w - 168, y, 168, 40, online ? "Online" : "Local test", pal::warn, DT_RIGHT | DT_VCENTER | DT_SINGLELINE, 1);
	if (!online || !mine) {
		p.Font(0);
		p.TextWrapped(rx, y + 56, w, 100, Tr(online ? "Only the selected clans can join. Spectators are not allowed." :
			"The Steam room shows your clan tag. Only players on your local roster can join, even by invitation."), pal::text);
	}
	if (!mine) {
		p.Button(rx, by, w, 48, "Normal room", kWarOff, 0, mx, my);
		return;
	}
	if (online) PaintOpponents(p, st, *mine, rx, y, w, by);
	else {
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
	}
	const int bw = (w - 16) / 2;
	p.Button(rx, by, bw, 48, "Normal room", kWarOff, 0, mx, my);
	p.Button(rx + bw + 16, by, bw, 48, "Apply WAR CLANS", kWarApply, 0, mx, my, true, true);
}

void WarAction(int action, int arg)
{
	WarPanel &v = g_s.warDraft;
	if (action == kWarOpen && g_s.view == kViewCreate && g_s.createVisibility != 3) {
		v = {};
		v.me = SteamOwnId();
		FocusField(kNoField);
		g_s.scrolls.pos.erase(kPaneWarRoster);
		g_s.scrolls.pos.erase(kOpponentsPane);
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
	if (action == kWarOpponent && steamclans::Enabled()) {
		if (arg < 0 || arg > static_cast<int>(v.directory->clans.size())) return;
		v.opponent = arg ? v.directory->clans[arg - 1].leader : 0;
		if (!HasAcademy(v, *mine)) v.academy = false;
	}
	if (action == kWarAcademy && HasAcademy(v, *mine)) v.academy = !v.academy;
	if (action == kWarApply) {
		if (v.opponent && !Opponent(v)) return;
		if (!HasAcademy(v, *mine)) v.academy = false;
		FocusField(kNoField);
		v.enabled = true;
		g_s.war = std::move(v);
		v = {};
		g_s.view = kViewCreate;
	}
}
}
