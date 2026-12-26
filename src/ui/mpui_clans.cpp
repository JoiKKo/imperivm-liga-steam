// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 THIONG
// Part of Imperivm Liga Steam. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#include "ui/mpui_internal.h"

#include <algorithm>
#include <cstdint>
#include <iterator>
#include <string>

#include "net/steamclans.h"
#include "ui/clancrest.h"
#include "ui/leagueemblem.h"
#include "ui/modui.h"
#include "ui/textedit.h"

namespace mpui_impl {
namespace {
constexpr int kRosterPane = kPaneIdBase + 0x23, kPublicPane = kPaneIdBase + 0x2c, kEditPane = kPaneIdBase + 0x2d;
constexpr UINT kCenter = DT_CENTER | DT_VCENTER | DT_SINGLELINE;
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

int ClanIndex(const ClanDirectory &d, uint64_t leader)
{
	for (int i = 0; i < static_cast<int>(d.clans.size()); ++i) if (d.clans[i].leader == leader) return i;
	return -1;
}

int StoredCrest(const ClanPanel &v)
{
	const int i = v.directory ? ClanIndex(*v.directory, v.clan.leader) : -1;
	return ClanCrestId(v.clan.leader ? v.clan.leader : v.me, i < 0 ? -1 : v.directory->clans[i].crest);
}

std::string RosterName(const State &st, uint64_t id)
{
	if (id == (st.view == kViewClans ? st.clans.me : st.warDraft.me) && !st.player.empty()) return st.player;
	for (const auto &m : st.room.members) if (id == m.id && !m.name.empty()) return m.name;
	const auto name = SteamPersonaName(id);
	return name.empty() ? Tr("Steam player") + "  ·  " + std::to_string(id % 10000) : name;
}
}

void PaintClanRoster(Painter &p, const State &st, const Clan &c, int x, int y, int w, int h, bool editable)
{
	const ClanDirectory *d = editable ? st.clans.directory.get() : nullptr;
	const int confirmed = 1 + static_cast<int>(c.members.size() + c.academy.size());
	const int count = confirmed + (d ? static_cast<int>(d->pending.size()) : 0);
	const bool profile = st.view == kViewClans && st.clans.profile != 0;
	const int rowH = profile ? FitRowHeight(h, 44, count, 56, 41) : FitRowHeight(h, 44, count, 62, 56);
	const int roleW = 116, size = std::min(40, rowH - 10);
	PaintSectionLabel(p, x, y, w - 56, 24, profile ? "Confirmed members" : "Roster");
	p.Font(1);
	p.Text(x + w - 56, y, 56, 24, std::to_string(confirmed), pal::text, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
	p.Fill(x, y + 36, w, 1, pal::lineStrong);
	PaneSpec spec;
	spec.id = st.view != kViewClans ? kPaneWarRoster : profile ? kPublicPane : kRosterPane;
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
		const bool link = !pick && st.view == kViewClans && (id >> 32) == 0x01100001ULL;
		const int rw = w - 12;
		if ((pick && id == selected) || ((pick || link) && p.Hover(x, ry, rw, rowH, st.mouseX, st.mouseY))) {
			p.Fill(x, ry, rw, rowH, pal::wellHover);
			p.Fill(x, ry, 3, rowH, pal::red);
		}
		if (pick) p.AddHit(x, ry, rw, rowH, kClanPick, i);
		if (link) p.AddHit(x, ry, rw, rowH, kSteamProfile, static_cast<int>(static_cast<uint32_t>(id)));
		const std::string label = RosterName(st, id);
		const COLORREF edge = i == 0 ? pal::warn : pal::edgeHot;
		const int ax = x + 31 - size / 2, ay = ry + (rowH - size) / 2;
		p.Frame(ax - 2, ay - 2, size + 4, size + 4, edge);
		if (!PaintAvatar(p, ax, ay, size, id)) {
			p.Fill(ax, ay, size, size, pal::well);
			p.Ellipse(x + 25, ay + size / 2 - 12, 12, 12, edge);
			p.RoundRect(x + 19, ay + size / 2 + 2, 24, 11, 5, edge);
		}
		p.Font(1);
		p.raw = true;
		const int mid = ry + rowH / 2;
		p.Text(x + 64, mid - (profile ? 12 : 24), rw - roleW - 70, 24, pending || profile ? label : ClanLabel(c.tag, role, label), pal::text, kLine);
		if (!profile) {
			p.Font(3);
			p.Text(x + 64, mid, rw - roleW - 70, 22, number, pal::caption, kLine);
		}
		p.raw = false;
		p.Font(4);
		p.TextCaps(x + rw - roleW, mid - (pending ? 24 : 12), roleW - 8, 24, i == 0 ? "Leader" : role == ClanRole::Academy ? "Academy" : "Member",
			i == 0 ? pal::warn : role == ClanRole::Academy ? pal::redText : pal::textDim, DT_RIGHT | DT_SINGLELINE | DT_VCENTER);
		if (pending) p.Text(x + rw - roleW, mid, roleW - 8, 22, "Pending", pal::warn, DT_RIGHT | DT_SINGLELINE | DT_VCENTER);
		p.Fill(x, ry + rowH - 1, rw, 1, pal::hairline);
	}
}

void ClanSearchChanged()
{
	ClanPanel &v = g_s.clans;
	g_s.scrolls.pos.erase(kStandingsPane);
	v.matches.clear();
	if (!v.directory || v.search.empty()) return;
	const auto needle = W(v.search);
	if (needle.empty()) return;
	const auto &list = v.directory->clans;
	for (int i = 0; i < static_cast<int>(list.size()); ++i) {
		const auto tag = W(list[i].tag);
		if (FindStringOrdinal(FIND_FROMSTART, tag.c_str(), -1, needle.c_str(), -1, TRUE) >= 0)
			v.matches.push_back(i);
	}
}

void ClanAction(int action, int arg)
{
	ClanPanel &v = g_s.clans;
	if (action == kClans) {
		g_s.view = kViewClans;
		if (v.loading && v.me == SteamOwnId()) return;
		g_s.scrolls.pos.erase(kRosterPane);
		g_s.scrolls.pos.erase(kEditPane);
		g_s.scrolls.pos.erase(kPublicPane);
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
	if (v.directory) {
		if (v.standings && action == kFieldClanSearch) {
			FocusField(kClanSearchField);
			return;
		}
		if (v.standings && action == kClanClearSearch) {
			v.search.clear();
			ClanSearchChanged();
			return;
		}
		if (action == kClanProfile) {
			if (arg < 0 || arg > static_cast<int>(v.directory->clans.size())) return;
			const uint64_t id = arg ? v.directory->clans[arg - 1].leader : 0;
			if (id && !v.directory->PublicRoster(id)) return;
			if (id && !v.standings && !v.directory->invitations.count(id)) return;
			if (v.profile != id) g_s.scrolls.pos.erase(kPublicPane);
			v.profile = id;
			v.confirmLeave = false;
			return;
		}
	}
	if (action == kClanTab) {
		v.profile = 0;
		v.standings = arg != 0;
		v.confirmLeave = false;
		return;
	}
	if (action == kClanAccept) {
		if (!v.directory || v.clan.leader || v.standings || arg < 0 || arg >= static_cast<int>(v.directory->invitations.size())) return;
		RequestClanEdit(action, std::next(v.directory->invitations.begin(), arg)->first);
		return;
	}
	if (v.profile) return;
	if (action == kClanLeave) {
		if (!v.directory || !v.clan.leader || v.clan.leader == v.me) return;
		if (v.confirmLeave && arg == 1) RequestClanEdit(action, v.clan.leader);
		v.confirmLeave = arg == 0;
		return;
	}
	if (v.clan.leader && v.clan.leader != v.me) return;
	if (action == kClanCrest) {
		if (!v.directory || arg < 0 || arg >= 64) return;
		v.crest = arg == StoredCrest(v) ? -1 : arg;
		return;
	}
	if (action == kFieldClanTag || action == kFieldClanAccount) {
		FocusField(action == kFieldClanTag ? kClanTagField : kClanAccountField);
		return;
	}
	if (action == kClanPick) {
		if (const uint64_t id = AccountAt(v.clan, arg, v.directory.get())) v.account = std::to_string(id);
		return;
	}
	if (action == kClanSave || action == kClanMember || action == kClanAcademy || action == kClanRemove)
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
	const int mx = st.mouseX, my = st.mouseY, rw = w - 14;
	const bool filtered = !v.search.empty();
	const int count = static_cast<int>(filtered ? v.matches.size() : list.size());
	PaintField(p, st, x, y, w - (filtered ? 56 : 0), 38, v.search, Tr("Search by clan tag"), st.focus == kClanSearchField, kFieldClanSearch);
	if (filtered) p.Button(x + w - 46, y, 46, 38, "×", kClanClearSearch, 0, mx, my);
	y += 48;
	h -= 48;
	const int numberW = std::min(104, (rw - 222) / 3), points = x + rw - 22 - 3 * numberW;
	PaintSectionLabel(p, x + 10, y, points - x - 16, 24, "Clans");
	p.Font(4);
	p.TextCaps(points, y, numberW, 24, "Points", pal::caption, kCenter, 0);
	p.TextCaps(points + numberW, y, numberW, 24, "Wins", pal::caption, kCenter, 0);
	p.TextCaps(points + 2 * numberW, y, numberW, 24, "Defeats", pal::caption, kCenter, 0);
	p.Fill(x, y + 31, w, 1, pal::lineStrong);
	p.Font(3);
	p.TextWrapped(x, y + h - 44, w, 44, Tr("Select a clan to see its members and war history."), pal::textDim);
	if (!count) {
		p.Text(x, y + 54, w, 32, "No results", pal::caption, kCenter);
		return;
	}
	const int rowH = 62;
	PaneSpec spec{kStandingsPane, x, y + 36, w, h - 86, count * rowH, -1, &st.dropBar, mx, my};
	ScrollPane pane(p, spec, st.scrolls.Of(spec.id));
	for (int row = 0; row < count; ++row) {
		const int ry = pane.Top() + row * rowH;
		if (!pane.Shows(ry, rowH)) continue;
		const int i = filtered ? v.matches[row] : row;
		if (i < 0 || i >= static_cast<int>(list.size())) continue;
		const ClanSummary &c = list[i];
		const bool own = v.clan.leader == c.leader, hot = !v.loading && p.Hover(x, ry, rw, rowH, mx, my);
		const bool selected = c.leader == v.profile;
		if (hot || own || selected) p.Fill(x, ry, rw, rowH, selected ? pal::wellOn : hot ? pal::wellHover : pal::well);
		if (own || selected) p.Fill(x, ry, 3, rowH, selected ? pal::red : pal::warn);
		p.Font(3);
		p.Text(x + 4, ry, 44, rowH, std::to_string(i + 1), i < 3 ? pal::warn : pal::caption, kCenter);
		PaintClanCrest(p, x + 48, ry + 9, 44, ClanCrestId(c.leader, c.crest));
		p.Font(1);
		p.raw = true;
		p.Text(x + 102, ry + 6, points - x - 106, 26, c.tag, own ? pal::warn : pal::text, kLine);
		p.raw = false;
		p.Font(3);
		p.Text(x + 102, ry + 31, points - x - 106, 24, Tr("Players") + "  " + std::to_string(1 + c.members + c.academy), pal::textDim, kLine);
		p.Font(1);
		p.Text(points, ry, numberW, rowH, std::to_string(c.points), pal::warn, kCenter);
		p.Font(0);
		p.Text(points + numberW, ry, numberW, rowH, std::to_string(c.wins), pal::text, kCenter);
		p.Text(points + 2 * numberW, ry, numberW, rowH, std::to_string(c.losses), pal::text, kCenter);
		p.Text(x + rw - 22, ry, 22, rowH, "›", selected || hot ? pal::redText : pal::caption, kCenter);
		p.Fill(x, ry + rowH - 1, rw, 1, pal::hairline);
		if (!v.loading) p.AddHit(x, ry, rw, rowH, kClanProfile, i + 1);
	}
}

void PaintClanProfile(Painter &p, const State &st, const Clan &roster, int index, int x, int y, int w, int bottom)
{
	const ClanSummary &c = st.clans.directory->clans[index];
	const int mx = st.mouseX, my = st.mouseY;
	PaintSectionLabel(p, x, y, w - 156, 40, "Clan profile");
	p.Button(x + w - 134, y, 134, 40, "Back", kClanProfile, 0, mx, my, !st.clans.loading);
	p.Fill(x, y + 54, w, 1, pal::lineStrong);
	PaintClanCrest(p, x, y + 66, 112, ClanCrestId(c.leader, c.crest));
	p.Font(2);
	p.raw = true;
	p.Text(x + 128, y + 71, w - 212, 48, c.tag, pal::text, kLine);
	p.raw = false;
	p.Font(1);
	p.Text(x + w - 80, y + 71, 72, 48, "#" + std::to_string(index + 1), pal::warn, DT_RIGHT | DT_SINGLELINE | DT_VCENTER);
	p.Font(3);
	p.Text(x + 128, y + 121, w - 132, 26, Tr("Players") + "  " + std::to_string(1 + c.members + c.academy) +
		"     ·     " + Tr("Academy") + "  " + std::to_string(c.academy), pal::textDim, kLine);
	const int wars = c.wins + c.losses;
	const int sy = y + 182;
	p.Fill(x, sy, w, 66, pal::well);
	auto stat = [&](int n, const char *label, const std::string &value, COLORREF color) {
		const int sx = x + n * w / 4;
		if (n) p.Fill(sx, sy + 12, 1, 42, pal::lineStrong);
		p.Font(4);
		p.TextCaps(sx, sy + 6, w / 4, 22, label, pal::textDim, kCenter, 0);
		p.Font(1);
		p.Text(sx, sy + 29, w / 4, 28, value, color, kCenter);
	};
	stat(0, "Points", std::to_string(c.points), pal::warn);
	stat(1, "Wins", std::to_string(c.wins), pal::ok);
	stat(2, "Defeats", std::to_string(c.losses), pal::text);
	stat(3, "Victory rate", wars ? std::to_string((c.wins * 100 + wars / 2) / wars) + "%" : "—", pal::text);
	const int ry = sy + 78, by = bottom - 42;
	PaintClanRoster(p, st, roster, x, ry, w, by - ry - 14, false);
	p.Font(3);
	const int button = std::min(w / 2, 242);
	p.TextWrapped(x, by, w - button - 12, 44, Tr("Select a player to open their Steam profile."), pal::caption);
	p.Button(x + w - button, by, button, 42, "War history", kWarHistory, index + 1, mx, my, !st.clans.loading, true);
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
		const int index = ClanIndex(d, leader);
		if (index < 0) continue;
		const ClanSummary &clan = d.clans[index];
		const int info = w - 170;
		const bool hot = !v.loading && p.Hover(x, ry, info, rowH, mx, my);
		if (hot || v.profile == leader) p.Fill(x, ry, info, rowH, hot ? pal::wellHover : pal::wellOn);
		if (!v.loading) p.AddHit(x, ry, info, rowH, kClanProfile, index + 1);
		p.Font(1);
		p.Text(x + info - 26, ry, 26, rowH, "›", hot ? pal::redText : pal::caption, kCenter);
		p.raw = true;
		PaintClanCrest(p, x + 6, ry + 15, 44, ClanCrestId(leader, clan.crest));
		p.Text(x + 60, ry + 8, info - 88, 26, clan.tag, pal::text, kLine);
		p.Font(3);
		p.Text(x + 60, ry + 36, info - 88, 24, Tr(role == ClanRole::Academy ? "Academy" : "Member") + "  ·  " + RosterName(st, leader), pal::textDim, kLine);
		p.raw = false;
		p.Button(x + w - 158, ry + 15, 140, 44, "Accept", kClanAccept, i, mx, my, !v.loading, true);
		p.Fill(x, ry + rowH - 1, w - 14, 1, pal::hairline);
	}
}

void PaintCrestEditor(Painter &p, const State &st, int x, int y, int w)
{
	const ClanPanel &v = st.clans;
	const int current = v.crest < 0 ? StoredCrest(v) : v.crest;
	const int mx = st.mouseX, my = st.mouseY;
	const int fieldX = x + 128, right = x + w, save = v.clan.leader ? 132 : 152;
	PaintClanCrest(p, x, y, 112, current);
	PaintSectionLabel(p, fieldX, y + 4, right - fieldX, 22, "Clan tag and crest");
	PaintField(p, st, fieldX, y + 34, right - fieldX - save - 10, 42, v.tag, "Clan tag", st.focus == kClanTagField, kFieldClanTag);
	p.Button(right - save, y + 34, save, 42, v.clan.leader ? "Save" : "Create clan", kClanSave, 0, mx, my,
		!v.loading && v.me && !v.tag.empty() && (v.tag != v.clan.tag || v.crest >= 0), true);
	p.Font(3);
	p.Text(fieldX, y + 82, right - fieldX, 24, "Use 1 to 10 visible characters without spaces.", pal::caption, kLine);

	auto option = [&](int pos, int top, int height, int id) {
		const int left = x + w * pos / 8 + 2, width = w * (pos + 1) / 8 - w * pos / 8 - 4;
		const bool active = current == id;
		const bool hot = !v.loading && (p.Hover(left, top, width, height, mx, my) || (p.focusAction == kClanCrest && p.focusArg == id));
		p.Fill(left, top, width, height, hot ? pal::wellHover : active ? pal::wellOn : pal::well);
		if (active || hot) p.Frame(left, top, width, height, hot ? pal::text : pal::warn);
		if (!v.loading && !active) p.AddHit(left, top, width, height, kClanCrest, id);
		return left + width / 2;
	};
	for (int i = 0; i < 8; ++i) {
		const int motif = current / 8 * 8 + i;
		const int cx = option(i, y + 120, 50, motif);
		PaintClanCrest(p, cx - 22, y + 123, 44, motif);
		const int swatch = option(i, y + 176, 30, i * 8 + current % 8);
		const uint32_t color = ClanCrestColor(i);
		const int width = w / 8 - 14;
		p.Fill(swatch - width / 2, y + 181, width, 20, RGB(color >> 16, color >> 8, color));
		if (current / 8 == i) p.Diamond(swatch, y + 191, 5, pal::onRed);
	}
}

void PaintClanHome(Painter &p, const State &st, int x, int y, int w, int bottom)
{
	const ClanPanel &v = st.clans;
	const int mx = st.mouseX, my = st.mouseY, by = bottom - 42;
	const bool joined = v.clan.leader != 0, leader = joined && v.clan.leader == v.me;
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
		return;
	}
	const int footer = by - 64, space = footer - y - 74;
	const bool compact = space < 436;
	const int minimum = leader ? 342 : joined ? 192 : 310;
	PaneSpec spec{kEditPane, x, y + 66, w, space, minimum, -1, &st.dropBar, mx, my};
	ScrollPane pane(p, spec, st.scrolls.Of(spec.id));
	const int body = pane.Top();
	const int fullWidth = w;
	if (pane.Scrolls()) w -= 14;
	if (leader || !joined) {
		PaintCrestEditor(p, st, x, body, w);
		if (leader) {
			const int ay = body + (compact ? 218 : 240);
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
			p.Font(3);
			p.TextWrapped(x, body + 232, w, 78, Tr("Create a clan or accept an invitation. Share your SteamID64 with the leader who wants to invite you."), pal::textDim);
			if (body + 382 < footer && !v.tag.empty()) {
				PaintSectionLabel(p, x, body + 322, w, 24, "In-game preview");
				p.Font(1);
				p.raw = true;
				p.Text(x, body + 352, w, 30, ClanLabel(v.tag, ClanRole::Member, st.player), pal::text, kLine);
				p.raw = false;
			}
		}
	}
	else {
		p.Font(2);
		p.raw = true;
		PaintClanCrest(p, x, body + 6, 112, StoredCrest(v));
		p.Text(x + 132, body, w - 132, 48, v.clan.tag, pal::text, kLine);
		p.raw = false;
		p.Font(1);
		p.Text(x + 132, body + 52, w - 132, 28, v.clan.Role(v.me) == ClanRole::Academy ? "Academy" : "Member", pal::warn, kLine);
		p.Font(3);
		p.raw = true;
		p.Text(x + 132, body + 86, w - 132, 28, Tr("Leader") + "   " + RosterName(st, v.clan.leader), pal::textDim, kLine);
		p.raw = false;
		if (!v.confirmLeave) p.Button(x, body + 144, w, 44, "Leave clan", kClanLeave, 0, mx, my, !v.loading);
		else {
			p.Button(x, body + 144, (w - 12) / 2, 44, "Cancel", kClanLeave, -1, mx, my);
			p.Button(x + (w + 12) / 2, body + 144, (w - 12) / 2, 44, "Confirm departure", kClanLeave, 1, mx, my, !v.loading, true);
		}
	}
	pane.End();
	w = fullWidth;
	p.Fill(x, footer, w, 1, pal::lineStrong);
	p.Font(3);
	p.TextWrapped(x, footer + 8, w, 52, Tr("Clan members, SteamIDs, invitations and results are visible on Steam."), pal::caption);
}

void PaintSteamClans(Painter &p, const State &st)
{
	const ClanPanel &v = st.clans;
	const ScreenLayout l = ScreenLayoutFor(st.viewW, st.viewH, false);
	const int mx = st.mouseX, my = st.mouseY;
	const int width = std::min(1440, l.w - 2 * l.margin), left = (l.w - width) / 2;
	const int gap = 24, pad = width < 1200 || l.h < 840 ? 18 : 26, col = (width - gap) / 2, w = col - 2 * pad;
	const int h = std::min(768, l.h - l.top - l.margin), x = left + pad, rx = x + col + gap, y = l.top + pad;
	const int bottom = l.top + h - pad, by = bottom - 42, body = y + 70;
	const bool joined = v.clan.leader != 0, leader = joined && v.clan.leader == v.me;
	PaintGlassCard(p, left, l.top, col, h);
	PaintGlassCard(p, left + col + gap, l.top, col, h);
	const int index = v.directory && v.profile ? ClanIndex(*v.directory, v.profile) : -1;
	const Clan *profile = index < 0 ? nullptr : v.directory->PublicRoster(v.profile);
	if (profile) PaintClanProfile(p, st, *profile, index, x, y, w, bottom);
	else PaintClanHome(p, st, x, y, w, bottom);
	if (!v.directory || v.unreadable) {
		PaintSectionLabel(p, rx, y, w, 40, "Standings");
		return;
	}
	const int tab = (w - 10) / 2;
	const std::string first = joined ? Tr("Roster") : Tr("Invitations") + "  (" + std::to_string(v.directory->invitations.size()) + ")";
	p.Button(rx, y, tab, 40, first, kClanTab, 0, mx, my, !v.loading, !v.standings);
	p.Button(rx + tab + 10, y, tab, 40, "Standings", kClanTab, 1, mx, my, !v.loading, v.standings);
	const int listBottom = (joined && !v.standings ? by - 14 : bottom) - (v.notice.empty() ? 0 : 64);
	if (v.standings) PaintClanStandings(p, st, rx, body, w, listBottom - body);
	else if (!joined) PaintClanInvites(p, st, rx, body, w, listBottom - body);
	else PaintClanRoster(p, st, v.clan, rx, body, w, listBottom - body, leader);
	if (!v.notice.empty()) {
		p.Font(3);
		p.TextWrapped(rx, listBottom + 6, w, 54, v.notice, v.error ? pal::bad : v.loading ? pal::caption : pal::ok);
	}
	if (joined && !v.standings) p.Button(rx, by, w, 42, "War history", kWarHistory, 0, mx, my, !v.loading);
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
