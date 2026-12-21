// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 THIONG
// Part of Imperivm Resurrected. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#include "ui/mpui_internal.h"

#include <algorithm>
#include <cstdint>
#include <map>
#include <string>

#include "ui/modui.h"
#include "ui/textedit.h"

namespace mpui_impl {
namespace {
constexpr int kRosterPane = kPaneIdBase + 0x23;
constexpr UINT kLine = DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS;

uint64_t AccountAt(const Clan &c, int row)
{
	if (row == 0) return c.leader;
	if (row < 0) return 0;
	size_t i = static_cast<size_t>(row - 1);
	if (i < c.members.size()) return c.members[i];
	i -= c.members.size();
	return i < c.academy.size() ? c.academy[i] : 0;
}

}

void PaintClanRoster(Painter &p, const State &st, const Clan &c, int x, int y, int w, int h, bool editable)
{
	const int count = 1 + static_cast<int>(c.members.size() + c.academy.size());
	const int rowH = 64, roleW = 126;
	PaintSectionLabel(p, x, y, w - 56, 24, "Roster");
	p.Font(1);
	p.Text(x + w - 56, y, 56, 24, std::to_string(count), pal::text, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
	p.Fill(x, y + 36, w, 1, pal::lineStrong);
	std::map<uint64_t, std::string> names;
	for (const auto &f : SteamFriendsInfo()) names[f.id] = f.name;
	for (const auto &m : st.room.members) names[m.id] = m.name;
	names[c.leader] = st.player;
	PaneSpec spec;
	spec.id = editable ? kRosterPane : kPaneWarRoster;
	spec.x = x;
	spec.y = y + 44;
	spec.w = w;
	spec.h = h - 44;
	spec.contentH = count * rowH;
	spec.drag = &st.dropBar;
	spec.mx = st.mouseX;
	spec.my = st.mouseY;
	ScrollPane pane(p, spec, st.scrolls.Of(spec.id));
	const uint64_t selected = editable ? ClanParseSteamId(st.clans.account) : 0;
	for (int i = 0; i < count; ++i) {
		const int ry = pane.Top() + i * rowH;
		if (!pane.Shows(ry, rowH)) continue;
		const uint64_t id = AccountAt(c, i);
		const ClanRole role = c.Role(id);
		const std::string number = std::to_string(id);
		const bool pick = editable && i > 0;
		const int rw = w - 12;
		if (pick && (id == selected || p.Hover(x, ry, rw, rowH, st.mouseX, st.mouseY))) {
			p.Fill(x, ry, rw, rowH, pal::wellHover);
			p.Fill(x, ry, 3, rowH, pal::red);
		}
		if (pick) p.AddHit(x, ry, rw, rowH, kClanPick, i);
		const std::string label = names[id].empty() ? Tr("Steam player") : names[id];
		p.Font(1);
		p.raw = true;
		p.Text(x + 12, ry + 8, rw - roleW - 20, 24, ClanLabel(c.tag, role, label), pal::text, kLine);
		p.Font(3);
		p.Text(x + 12, ry + 32, rw - 24, 22, number, pal::caption, kLine);
		p.raw = false;
		p.Font(4);
		p.TextCaps(x + rw - roleW, ry + 8, roleW - 8, 24, i == 0 ? "Leader" : role == ClanRole::Academy ? "Academy" : "Member",
			i == 0 ? pal::warn : role == ClanRole::Academy ? pal::redText : pal::textDim, DT_RIGHT | DT_SINGLELINE | DT_VCENTER);
		p.Fill(x, ry + rowH - 1, rw, 1, pal::hairline);
	}
}

void ClanAction(int action, int arg)
{
	ClanPanel &v = g_s.clans;
	if (action == kClans) {
		g_s.view = kViewClans;
		if (v.loading && v.me == SteamOwnId()) return;
		g_s.scrolls.pos.erase(kRosterPane);
		v = {};
		v.me = SteamOwnId();
		RequestClanEdit(kClans);
		return;
	}
	if (g_s.view != kViewClans || v.history.open || !v.me || v.me != SteamOwnId()) return;
	if (action == kClanCopyId) {
		if (ClipboardSet(std::to_string(v.me))) ModUiToast(Tr("Copied"));
		return;
	}
	if (v.loading || v.unreadable) return;
	if (action == kFieldClanTag || action == kFieldClanAccount) {
		FocusField(action == kFieldClanTag ? kClanTagField : kClanAccountField);
		return;
	}
	if (action == kClanPick) {
		if (const uint64_t id = AccountAt(v.clan, arg)) v.account = std::to_string(id);
		return;
	}
	RequestClanEdit(action);
}

void PaintClans(Painter &p, const State &st)
{
	const ClanPanel &v = st.clans;
	if (v.history.open) {
		PaintWarHistory(p, st);
		return;
	}
	const ScreenLayout l = ScreenLayoutFor(st.viewW, st.viewH, false);
	const int mx = st.mouseX, my = st.mouseY;
	const int gap = 28, pad = 28, width = std::min(1380, l.w - 2 * l.margin);
	const bool exists = v.me && v.clan.leader == v.me;
	const int left = (l.w - width) / 2, top = l.top, h = std::min(exists ? 636 : 406, l.h - top - l.margin);
	const int col = (width - gap) / 2, x = left + pad, header = top + pad, y = header + 46, w = col - 2 * pad, rx = x + col + gap;
	const bool compact = h < 614;
	PaintGlassCard(p, left, top, col, h);
	PaintGlassCard(p, left + col + gap, top, col, h);
	p.Font(4);
	p.TextCaps(x, header, 158, 26, "Local test", pal::warn, kLine, 1);
	p.Font(3);
	p.Text(x + 160, header, w - 160, 26, "Changes are only visible on this PC.", pal::text, kLine);
	p.Fill(x, header + 34, w, 1, pal::lineStrong);
	PaintSectionLabel(p, x, y, w, 24, "Clan tag");
	const int buttonsY = top + h - pad - 42, idY = buttonsY - 62;
	if (v.me) {
		const int copyW = std::min(154, w / 3);
		p.Font(3);
		p.Text(rx, idY, w - copyW - 12, 20, "Your SteamID64", pal::caption, kLine);
		p.Font(1);
		p.Text(rx, idY + 20, w - copyW - 12, 26, std::to_string(v.me), pal::text, kLine);
		p.Button(rx + w - copyW, idY, copyW, 42, "Copy", kClanCopyId, 0, mx, my);
	}
	if (v.unreadable || (v.loading && !exists && v.tag.empty())) {
		p.Font(0);
		p.TextWrapped(x, y + 44, w, 100, v.notice, v.error ? pal::bad : pal::textDim);
		if (!v.loading) p.Button(x, y + 160, w, 44, "Retry", kClans, 0, mx, my, true, true);
		PaintSectionLabel(p, rx, header, w, 24, "Roster");
		return;
	}
	const int button = 166;
	PaintField(p, st, x, y + 36, w - button - 12, 44, v.tag, "Clan tag", st.focus == kClanTagField, kFieldClanTag);
	p.Button(x + w - button, y + 36, button, 44, exists ? "Save tag" : "Create clan", kClanSave, 0, mx, my, !v.loading && v.me && !v.tag.empty() && v.tag != v.clan.tag, true);
	p.Font(3);
	p.TextWrapped(x, y + 92, w, 44, !v.me ? "Sign in to Steam to manage your clan." : "Use 1 to 10 visible characters without spaces.", pal::textDim);
	const int previewY = y + (compact ? 126 : 160);
	p.Fill(x, previewY - (compact ? 6 : 20), w, 1, pal::hairline);
	PaintSectionLabel(p, x, previewY, w, 24, "In-game preview");
	for (int i = 0; i < 2; ++i) {
		const int py = previewY + (compact ? 26 : 36) + i * 36;
		p.Font(3);
		p.Text(x, py, 124, 30, i ? "Academy" : "Member", pal::textDim);
		p.Font(1);
		p.raw = true;
		p.Text(x + 128, py, w - 128, 30, ClanLabel(v.tag, i ? ClanRole::Academy : ClanRole::Member, st.player), pal::text, kLine);
		p.raw = false;
	}
	if (exists) {
		const int accountY = previewY + (compact ? 114 : 138);
		p.Fill(x, accountY - (compact ? 8 : 20), w, 1, pal::hairline);
		PaintSectionLabel(p, x, accountY, w, 24, "Steam account");
		PaintField(p, st, x, accountY + 36, w, 44, v.account, "SteamID64", st.focus == kClanAccountField, kFieldClanAccount);
		const ClanRole role = v.clan.Role(ClanParseSteamId(v.account));
		const int bw = (w - 24) / 3;
		const bool edit = !v.loading && !v.account.empty() && role != ClanRole::Leader;
		p.Button(x, accountY + 94, bw, 42, "To clan", kClanMember, 0, mx, my, edit && role != ClanRole::Member, true);
		p.Button(x + bw + 12, accountY + 94, bw, 42, "To academy", kClanAcademy, 0, mx, my, edit && role != ClanRole::Academy);
		p.Button(x + 2 * bw + 24, accountY + 94, bw, 42, "Remove", kClanRemove, 0, mx, my, edit && role != ClanRole::None);
		p.Font(3);
		if (accountY + 200 <= top + h) p.TextWrapped(x, accountY + 150, w, 50, "Paste a SteamID64 or select a player from the roster to change their role.", pal::textDim);
	}
	const int footer = idY - (v.notice.empty() ? 16 : 80);
	if (exists) PaintClanRoster(p, st, v.clan, rx, header, w, footer - header - 10, true);
	else {
		PaintSectionLabel(p, rx, header, w, 24, "Roster");
		p.Font(0);
		p.TextWrapped(rx, header + 44, w, 98, "Create your clan to become its leader. You can then add players to the clan or its academy by SteamID64.", pal::text);
	}
	p.Fill(rx, footer, w, 1, pal::lineStrong);
	p.Font(3);
	if (!v.notice.empty()) p.TextWrapped(rx, footer + 10, w, 62, v.notice, v.error ? pal::bad : v.loading ? pal::caption : pal::ok);
	const int refresh = std::min(180, w / 3);
	if (exists) p.Button(rx, buttonsY, w - refresh - 12, 42, "War history", kWarHistory, 0, mx, my, !v.loading, true);
	p.Button(rx + w - refresh, buttonsY, refresh, 42, "Refresh", kClans, 0, mx, my, !v.loading);
}
}
