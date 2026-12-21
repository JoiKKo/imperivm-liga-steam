// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 THIONG
// Part of Imperivm Resurrected. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#include "ui/mpui_internal.h"

#include <algorithm>
#include <cstdint>
#include <iterator>
#include <map>
#include <string>

#include "net/steamclans.h"
#include "ui/modui.h"
#include "ui/textedit.h"

namespace mpui_impl {
namespace {
constexpr int kRosterPane = kPaneIdBase + 0x23;
constexpr int kStandingsPane = kPaneIdBase + 0x28, kInvitationsPane = kPaneIdBase + 0x29;
constexpr UINT kLine = DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS;

uint64_t AccountAt(const Clan &c, int row, const ClanDirectory *d)
{
	if (row == 0) return c.leader;
	if (row < 0) return 0;
	size_t i = static_cast<size_t>(row - 1);
	if (i < c.members.size()) return c.members[i];
	i -= c.members.size();
	if (i < c.academy.size()) return c.academy[i];
	i -= c.academy.size();
	return d && i < d->pending.size() ? std::next(d->pending.begin(), i)->first : 0;
}

ClanRole RosterRole(const ClanPanel &v, uint64_t id)
{
	if (v.directory) {
		const auto pending = v.directory->pending.find(id);
		if (pending != v.directory->pending.end()) return pending->second;
	}
	return v.clan.Role(id);
}

}

void PaintClanRoster(Painter &p, const State &st, const Clan &c, int x, int y, int w, int h, bool editable)
{
	const ClanDirectory *d = editable ? st.clans.directory.get() : nullptr;
	const int confirmed = 1 + static_cast<int>(c.members.size() + c.academy.size());
	const int count = confirmed + (d ? static_cast<int>(d->pending.size()) : 0);
	const int rowH = 64, roleW = 126;
	PaintSectionLabel(p, x, y, w - 56, 24, "Roster");
	p.Font(1);
	p.Text(x + w - 56, y, 56, 24, std::to_string(confirmed), pal::text, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
	p.Fill(x, y + 36, w, 1, pal::lineStrong);
	std::map<uint64_t, std::string> names;
	for (const auto &f : SteamFriendsInfo()) names[f.id] = f.name;
	for (const auto &m : st.room.members) names[m.id] = m.name;
	names[st.view == kViewClans ? st.clans.me : st.warDraft.me] = st.player;
	PaneSpec spec;
	spec.id = st.view == kViewClans ? kRosterPane : kPaneWarRoster;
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
		const uint64_t id = AccountAt(c, i, d);
		const bool pending = i >= confirmed;
		const ClanRole role = pending ? RosterRole(st.clans, id) : c.Role(id);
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
		p.Text(x + 12, ry + 8, rw - roleW - 20, 24, pending ? label : ClanLabel(c.tag, role, label), pal::text, kLine);
		p.Font(3);
		p.Text(x + 12, ry + 32, rw - 24, 22, number, pal::caption, kLine);
		p.raw = false;
		p.Font(4);
		p.TextCaps(x + rw - roleW, ry + 8, roleW - 8, 24, i == 0 ? "Leader" : role == ClanRole::Academy ? "Academy" : "Member",
			i == 0 ? pal::warn : role == ClanRole::Academy ? pal::redText : pal::textDim, DT_RIGHT | DT_SINGLELINE | DT_VCENTER);
		if (pending) p.Text(x + rw - roleW, ry + 32, roleW - 8, 22, "Pending", pal::warn, DT_RIGHT | DT_SINGLELINE | DT_VCENTER);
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
		g_s.scrolls.pos.erase(kStandingsPane);
		g_s.scrolls.pos.erase(kInvitationsPane);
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
	if (action == kClanTab) {
		v.standings = arg != 0;
		v.confirmLeave = false;
		return;
	}
	if (action == kClanAccept) {
		if (!v.directory || v.clan.leader || v.standings || arg < 0 || arg >= static_cast<int>(v.directory->invitations.size())) return;
		RequestClanEdit(action, std::next(v.directory->invitations.begin(), arg)->first);
		return;
	}
	if (action == kClanLeave) {
		if (!v.directory || !v.clan.leader || v.clan.leader == v.me) return;
		if (v.confirmLeave && arg == 1) RequestClanEdit(action, v.clan.leader);
		v.confirmLeave = arg == 0;
		return;
	}
	if (v.clan.leader && v.clan.leader != v.me) return;
	if (action == kFieldClanTag || action == kFieldClanAccount) {
		FocusField(action == kFieldClanTag ? kClanTagField : kClanAccountField);
		return;
	}
	if (action == kClanPick) {
		if (const uint64_t id = AccountAt(v.clan, arg, v.directory.get())) v.account = std::to_string(id);
		return;
	}
	RequestClanEdit(action);
}

namespace {

void PaintClanStandings(Painter &p, const State &st, int x, int y, int w, int h)
{
	const ClanPanel &v = st.clans;
	const auto &list = v.directory->clans;
	if (list.empty()) {
		p.Font(0);
		p.TextWrapped(x, y + 20, w, 80, Tr("No clans have registered on Steam yet."), pal::textDim);
		return;
	}
	const int mx = st.mouseX, my = st.mouseY, rw = w - 14, numberW = std::min(104, (rw - 168) / 3);
	const int points = x + rw - 30 - 3 * numberW;
	const UINT center = DT_CENTER | DT_VCENTER | DT_SINGLELINE;
	PaintSectionLabel(p, x + 10, y, points - x - 16, 24, "Clans");
	p.Font(4);
	p.TextCaps(points, y, numberW, 24, "Points", pal::caption, center, 0);
	p.TextCaps(points + numberW, y, numberW, 24, "Wins", pal::caption, center, 0);
	p.TextCaps(points + 2 * numberW, y, numberW, 24, "Defeats", pal::caption, center, 0);
	p.Fill(x, y + 32, w, 1, pal::lineStrong);
	p.Font(3);
	p.TextWrapped(x, y + h - 54, w, 54, Tr("Select a clan to see its war history. Both leaders must agree on the result for points to count."), pal::caption);
	const int rowH = 64;
	PaneSpec spec{kStandingsPane, x, y + 38, w, h - 100, static_cast<int>(list.size()) * rowH, -1, &st.dropBar, mx, my};
	ScrollPane pane(p, spec, st.scrolls.Of(spec.id));
	for (int i = 0; i < static_cast<int>(list.size()); ++i) {
		const int ry = pane.Top() + i * rowH;
		if (!pane.Shows(ry, rowH)) continue;
		const ClanSummary &c = list[i];
		const bool own = v.clan.leader == c.leader, hot = !v.loading && p.Hover(x, ry, rw, rowH, mx, my);
		if (hot || own) p.Fill(x, ry, rw, rowH, hot ? pal::wellHover : pal::well);
		if (own) p.Fill(x, ry, 3, rowH, pal::red);
		p.Font(1);
		p.raw = true;
		p.Text(x + 10, ry + 6, points - x - 16, 26, "#" + std::to_string(i + 1) + "   " + c.tag, own ? pal::warn : pal::text, kLine);
		p.raw = false;
		p.Font(3);
		p.Text(x + 10, ry + 32, points - x - 16, 24, Tr("Players") + "  " + std::to_string(1 + c.members + c.academy), pal::caption, kLine);
		p.Font(1);
		p.Text(points, ry, numberW, rowH, std::to_string(c.points), pal::warn, center);
		p.Font(0);
		p.Text(points + numberW, ry, numberW, rowH, std::to_string(c.wins), pal::text, center);
		p.Text(points + 2 * numberW, ry, numberW, rowH, std::to_string(c.losses), pal::text, center);
		p.Text(x + rw - 30, ry, 30, rowH, "›", hot ? pal::redText : pal::caption, center);
		p.Fill(x, ry + rowH - 1, rw, 1, pal::hairline);
		if (!v.loading) p.AddHit(x, ry, rw, rowH, kWarHistory, i + 1);
	}
}

void PaintClanInvites(Painter &p, const State &st, int x, int y, int w, int h)
{
	const ClanPanel &v = st.clans;
	const auto &d = *v.directory;
	if (d.invitations.empty()) {
		p.Font(0);
		p.TextWrapped(x, y + 20, w, 100, Tr("No invitations yet. Share your SteamID64 with a clan leader, then press Refresh."), pal::textDim);
		return;
	}
	const int mx = st.mouseX, my = st.mouseY, rowH = 74;
	PaneSpec spec{kInvitationsPane, x, y, w, h, static_cast<int>(d.invitations.size()) * rowH, -1, &st.dropBar, mx, my};
	ScrollPane pane(p, spec, st.scrolls.Of(spec.id));
	int i = -1;
	for (const auto &[leader, role] : d.invitations) {
		const int ry = pane.Top() + ++i * rowH;
		if (!pane.Shows(ry, rowH)) continue;
		const auto clan = std::find_if(d.clans.begin(), d.clans.end(), [&](const ClanSummary &c) { return c.leader == leader; });
		if (clan == d.clans.end()) continue;
		p.Font(1);
		p.raw = true;
		p.Text(x + 8, ry + 8, w - 186, 26, clan->tag, pal::text, kLine);
		p.raw = false;
		p.Font(3);
		p.Text(x + 8, ry + 36, w - 186, 24, Tr(role == ClanRole::Academy ? "Academy" : "Member") + "  ·  " + std::to_string(leader), pal::caption, kLine);
		p.Button(x + w - 158, ry + 15, 140, 44, "Accept", kClanAccept, i, mx, my, !v.loading, true);
		p.Fill(x, ry + rowH - 1, w - 14, 1, pal::hairline);
	}
}

void PaintSteamClans(Painter &p, const State &st)
{
	const ClanPanel &v = st.clans;
	const ScreenLayout l = ScreenLayoutFor(st.viewW, st.viewH, false);
	const int mx = st.mouseX, my = st.mouseY;
	const int width = std::min(1440, l.w - 2 * l.margin), left = (l.w - width) / 2;
	const int gap = 24, pad = width < 1200 ? 18 : 26, col = (width - gap) / 2, w = col - 2 * pad;
	const int h = std::min(710, l.h - l.top - l.margin), x = left + pad, rx = x + col + gap, y = l.top + pad;
	const int bottom = l.top + h - pad, by = bottom - 42;
	const bool joined = v.clan.leader != 0, leader = joined && v.clan.leader == v.me;
	PaintGlassCard(p, left, l.top, col, h);
	PaintGlassCard(p, left + col + gap, l.top, col, h);
	PaintSectionLabel(p, x, y, w - 166, 40, joined ? "Your clan" : "Clans on Steam");
	p.Button(x + w - 150, y, 150, 40, "Refresh", kClans, 0, mx, my, !v.loading);
	p.Fill(x, y + 54, w, 1, pal::lineStrong);
	if (v.me) {
		p.Font(3);
		p.Text(x, by - 4, w - 150, 22, "Your SteamID64", pal::caption, kLine);
		p.Font(1);
		p.Text(x, by + 16, w - 150, 28, std::to_string(v.me), pal::text, kLine);
		p.Button(x + w - 134, by, 134, 42, "Copy", kClanCopyId, 0, mx, my);
	}
	if (!v.directory || v.unreadable) {
		p.Font(0);
		p.TextWrapped(x, y + 76, w, 150, v.notice, v.error ? pal::bad : pal::caption);
		PaintSectionLabel(p, rx, y, w, 40, "Standings");
		return;
	}
	const int body = y + 70, footer = by - 76;
	const bool compact = footer - body < 342;
	if (leader || !joined) {
		PaintSectionLabel(p, x, body, w, 22, "Clan tag");
		PaintField(p, st, x, body + 30, w - 180, 42, v.tag, "Clan tag", st.focus == kClanTagField, kFieldClanTag);
		p.Button(x + w - 168, body + 30, 168, 42, joined ? "Save tag" : "Create clan", kClanSave, 0, mx, my,
			!v.loading && v.me && !v.tag.empty() && v.tag != v.clan.tag, true);
		p.Font(3);
		p.Text(x, body + 78, w, 24, "Use 1 to 10 visible characters without spaces.", pal::caption, kLine);
		if (leader) {
			const int ay = body + (compact ? 114 : 142);
			PaintSectionLabel(p, x, ay, w, 22, "Steam account");
			PaintField(p, st, x, ay + 30, w, 42, v.account, "SteamID64", st.focus == kClanAccountField, kFieldClanAccount);
			const uint64_t id = ClanParseSteamId(v.account);
			const ClanRole role = RosterRole(v, id);
			const int bw = (w - 20) / 3;
			const bool edit = !v.loading && id && id != v.me;
			p.Button(x, ay + 84, bw, 40, "To clan", kClanMember, 0, mx, my, edit && role != ClanRole::Member, true);
			p.Button(x + bw + 10, ay + 84, bw, 40, "To academy", kClanAcademy, 0, mx, my, edit && role != ClanRole::Academy);
			p.Button(x + 2 * bw + 20, ay + 84, bw, 40, v.directory->pending.count(id) ? "Cancel" : "Remove",
				kClanRemove, 0, mx, my, edit && role != ClanRole::None);
			p.Font(3);
			if (ay + 196 <= footer) p.TextWrapped(x, ay + 136, w, 58, Tr("Invite by SteamID64 or select a player to change their role. Players join when they accept."), pal::textDim);
		}
		else {
			p.TextWrapped(x, body + 126, w, 96, Tr("Create a clan or accept an invitation. Share your SteamID64 with the leader who wants to invite you."), pal::textDim);
			if (body + 280 < footer) {
				PaintSectionLabel(p, x, body + 222, w, 24, "In-game preview");
				p.Font(1);
				p.raw = true;
				p.Text(x, body + 250, w, 30, ClanLabel(v.tag, ClanRole::Member, st.player), pal::text, kLine);
				p.raw = false;
			}
		}
	}
	else {
		p.Font(2);
		p.raw = true;
		p.Text(x, body, w, 48, v.clan.tag, pal::text, kLine);
		p.raw = false;
		p.Font(1);
		p.Text(x, body + 52, w, 28, v.clan.Role(v.me) == ClanRole::Academy ? "Academy" : "Member", pal::warn, kLine);
		p.Font(3);
		p.Text(x, body + 92, w, 28, Tr("Leader") + "   " + std::to_string(v.clan.leader), pal::caption, kLine);
		if (!v.confirmLeave) p.Button(x, body + 144, w, 44, "Leave clan", kClanLeave, 0, mx, my, !v.loading);
		else {
			p.Button(x, body + 144, (w - 12) / 2, 44, "Cancel", kClanLeave, -1, mx, my);
			p.Button(x + (w + 12) / 2, body + 144, (w - 12) / 2, 44, "Confirm departure", kClanLeave, 1, mx, my, !v.loading, true);
		}
	}
	p.Fill(x, footer, w, 1, pal::lineStrong);
	p.Font(3);
	p.TextWrapped(x, footer + 8, w, 60, Tr("Other players can see clan tags, SteamIDs, invitations and results on Steam."), pal::caption);
	const int tab = (w - 10) / 2;
	const std::string first = joined ? Tr("Roster") : Tr("Invitations") + "  (" + std::to_string(v.directory->invitations.size()) + ")";
	p.Button(rx, y, tab, 40, first, kClanTab, 0, mx, my, !v.loading, !v.standings);
	p.Button(rx + tab + 10, y, tab, 40, "Standings", kClanTab, 1, mx, my, !v.loading, v.standings);
	const int listBottom = (joined ? by - 14 : bottom) - (v.notice.empty() ? 0 : 64);
	if (v.standings) PaintClanStandings(p, st, rx, body, w, listBottom - body);
	else if (!joined) PaintClanInvites(p, st, rx, body, w, listBottom - body);
	else PaintClanRoster(p, st, v.clan, rx, body, w, listBottom - body, leader);
	if (!v.notice.empty()) {
		p.Font(3);
		p.TextWrapped(rx, listBottom + 6, w, 54, v.notice, v.error ? pal::bad : v.loading ? pal::caption : pal::ok);
	}
	if (joined) p.Button(rx, by, w, 42, "War history", kWarHistory, 0, mx, my, !v.loading);
}
}

void PaintClans(Painter &p, const State &st)
{
	const ClanPanel &v = st.clans;
	if (v.history.open) {
		PaintWarHistory(p, st);
		return;
	}
	if (steamclans::Enabled()) {
		PaintSteamClans(p, st);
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
