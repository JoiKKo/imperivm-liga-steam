// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 THIONG
// Part of Imperivm Liga Steam. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#include "ui/mpui_internal.h"

#include <algorithm>
#include <cstdio>
#include <string>

#include "net/steamclans.h"
#include "ui/clancrest.h"
#include "ui/leaguemastery.h"
#include "ui/leagueui.h"
#include "ui/mpui_ranked_kit.h"

namespace mpui_impl {
namespace {

std::string Duration(uint32_t ms)
{
	if (!ms) return "—";
	char text[32];
	const unsigned s = ms / 1000;
	if (s >= 3600) sprintf_s(text, "%u:%02u:%02u", s / 3600, s / 60 % 60, s % 60);
	else sprintf_s(text, "%02u:%02u", s / 60, s % 60);
	return text;
}

std::string WarName(const WarPlayer &player)
{
	if (player.name.empty() || player.name == player.tag) return player.tag.empty() ? Tr("Steam player") : player.tag;
	if (player.tag.empty()) return player.name;
	return ClanLabel(player.tag, player.academy ? ClanRole::Academy : ClanRole::Member, player.name);
}

std::string Participants(const WarGame &game)
{
	std::string names;
	for (const WarPlayer &player : game.players) {
		if (!names.empty()) names += " · ";
		names += WarName(player);
	}
	return names;
}

void VerdictChip(Painter &p, const std::string &result, int x, int y, int w)
{
	if (result == "win") Chip(p, x, y, w, 28, "Victory", pal::ok, RGB(0x24, 0x30, 0x20));
	else if (result == "loss") Chip(p, x, y, w, 28, "Defeat", pal::bad, RGB(0x3a, 0x18, 0x1a));
	else if (result == "disputed") Chip(p, x, y, w, 28, "In dispute", pal::warn, RGB(0x3a, 0x31, 0x18));
	else if (result == "mixed") Chip(p, x, y, w, 28, "Mixed result", pal::warn, RGB(0x3a, 0x31, 0x18));
	else if (result == "left") Chip(p, x, y, w, 28, "Left game", pal::textDim, pal::hairline);
	else Chip(p, x, y, w, 28, "No result", pal::textDim, pal::hairline);
}

void PaintMatch(Painter &p, const State &st, const WarGame &g, int x, int y, int w, int h)
{
	const bool unsettled = g.result == "void" || g.result == "disputed";
	const std::string reason = g.endedBy == "surrender" ? Tr("By surrender") : g.endedBy == "desync" ? Tr("Desync mark") :
		g.endedBy == "disconnect" ? Tr("Disconnected game") : std::string();
	if (g.publicSummary && g.players.size() == 2) {
		const UINT center = DT_CENTER | DT_VCENTER | DT_SINGLELINE;
		const int column = (w - 24) / 2, top = y + std::max(0, (h - 304) / 2);
		Caps(p, x, top, w, 36, "Confirmed by both leaders", pal::warn, center);
		for (int i = 0; i < 2; ++i) {
			const WarPlayer &clan = g.players[i];
			const int left = x + (column + 24) * i;
			p.Fill(left, top + 60, column, 162, pal::well);
			p.Fill(left, top + 60, column, 2, clan.result == "win" ? pal::ok : pal::bad);
			Body(p, 32, true);
			RawText(p, left + 18, top + 82, column - 36, 64, clan.tag, pal::text, center);
			VerdictChip(p, clan.result, left + (column - 180) / 2, top + 164, 180);
		}
		Body(p, 20);
		RawText(p, x, top + 246, w, 36, DateText(g.at, true) + "   ·   " + Tr("Duration") + "  " + Duration(g.durationMs) +
			(reason.empty() ? "" : "   ·   " + reason), pal::body, center);
		return;
	}
	const std::string map = g.map.empty() ? "—" : LeagueMapText(g.map);
	Body(p, 19);
	RawText(p, x, y, w, 32, map + "   ·   " + Duration(g.durationMs) + "   ·   " + DateText(g.at, true) +
		(reason.empty() ? "" : "   ·   " + reason), pal::body);
	const int rw = w - 16, team = x + rw * 43 / 100, civ = x + rw * 59 / 100, result = x + rw - 140;
	Caps(p, x + 12, y + 50, team - x - 20, 28, "Player", pal::caption);
	Caps(p, team, y + 50, civ - team - 6, 28, "Team", pal::caption);
	Caps(p, civ, y + 50, result - civ - 6, 28, "Civilization", pal::caption);
	Caps(p, result, y + 50, 140, 28, "Result", pal::caption, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
	p.Fill(x, y + 84, w, 1, pal::lineStrong);
	const int count = static_cast<int>(g.players.size());
	const WarFilePanel &file = st.clans.history.file;
	const int by = y + h - 90, button = (w - 16) / 2;
	p.Fill(x, by - 16, w, 1, pal::lineStrong);
	p.Button(x, by, button, 44, "View screenshot", kWarScreenshot, 0, st.mouseX, st.mouseY, g.screenshot.bytes && !file.request);
	p.Button(x + button + 16, by, button, 44, "Check replay", kWarReplay, 0, st.mouseX, st.mouseY, g.replay.bytes && !file.request);
	const std::string hint = file.request ? Tr("Loading...") : !file.notice.empty() ? file.notice :
		!g.screenshot.bytes && !g.replay.bytes ? Tr("No files available for this War.") : Tr("These files are stored on this PC.");
	Body(p, 17);
	RawText(p, x, by + 52, w, 32, hint, file.error ? pal::bad : !file.notice.empty() ? pal::ok : pal::caption);
	h -= 112;
	const int rowH = FitRowHeight(h, 90, count, 78, 56);
	PaneSpec spec{kPaneWarPlayers, x, y + 90, w, h - 90, count * rowH, -1, &st.dropBar, st.mouseX, st.mouseY};
	ScrollPane pane(p, spec, st.scrolls.Of(spec.id));
	for (int i = 0; i < count; ++i) {
		const int ry = pane.Top() + i * rowH;
		if (!pane.Shows(ry, rowH)) continue;
		const WarPlayer &player = g.players[i];
		if (player.own) p.Fill(x, ry, rw, rowH - 1, pal::well);
		Body(p, 20, true);
		RawText(p, x + 12, ry, team - x - 24, rowH, WarName(player), player.own ? pal::warn : pal::text);
		Body(p, 18);
		RawText(p, team, ry, civ - team, rowH, std::to_string(player.team), pal::body);
		RawText(p, civ, ry, result - civ - 12, rowH, player.civ.empty() ? "—" : LeagueCivName(player.civ), pal::body);
		VerdictChip(p, unsettled ? g.result : player.result, result, ry + (rowH - 28) / 2, 140);
		p.Fill(x, ry + rowH - 1, rw, 1, pal::hairline);
	}
}

void PaintGames(Painter &p, const State &st, int x, int y, int w, int h)
{
	const WarHistoryPanel &v = st.clans.history;
	const auto &games = v.page.games;
	const int mx = st.mouseX, my = st.mouseY, by = y + h - 42;
	const bool first = v.cursors.empty();
	p.Button(x, by, 46, 42, "‹", kWarNewer, 0, mx, my, !first && !v.loading);
	p.Button(x + 56, by, 46, 42, "›", kWarOlder, 0, mx, my, v.page.more && !v.loading);
	p.Font(0);
	RawText(p, x + 120, by, w - 315, 42, TrFmt("Page %s", {std::to_string(v.cursors.size() + 1)}), pal::caption);
	p.Button(x + w - 182, by, 182, 42, first ? "Refresh" : "Newest", kWarLatest, 0, mx, my, !v.loading);
	if (v.loading || !v.error.empty() || games.empty()) {
		Body(p, 20);
		const std::string line = v.loading ? Tr("Loading...") : v.error.empty() ?
			Tr(steamclans::Enabled() ? "No wars recorded for this clan yet." : "No WAR CLANS games saved on this PC yet.") : v.error;
		p.TextWrapped(x, y + 30, w, 80, line, v.error.empty() ? pal::body : pal::bad);
		if (!v.error.empty()) p.Button(x, y + 115, 270, 42, "Retry", kWarLatest, 0, mx, my, true, true);
		else if (!v.loading && !steamclans::Enabled()) {
			p.Font(0);
			p.TextWrapped(x, y + 82, w, 100, Tr("Host a WAR CLANS room with your roster to record a game here."), pal::caption);
		}
		return;
	}
	const int rw = w - 16, chip = rw > 760 ? 152 : 130, players = x + chip + 22;
	const int date = x + rw - 145, time = date - 106, map = players + (time - players) * 47 / 100;
	Caps(p, x, y, chip, 26, "Result", pal::caption, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
	Caps(p, players, y, map - players - 8, 26, steamclans::Enabled() ? "Clans / Players" : "Players", pal::caption);
	Caps(p, map, y, time - map - 8, 26, "Map", pal::caption);
	Caps(p, time, y, date - time - 8, 26, "Duration", pal::caption, DT_LEFT | DT_VCENTER | DT_SINGLELINE, 1);
	Caps(p, date, y, 120, 26, "Date", pal::caption);
	p.Fill(x, y + 34, w, 1, pal::lineStrong);
	const int count = static_cast<int>(games.size()), height = h - 102;
	const int rowH = FitRowHeight(height, 0, count, 82, 64);
	PaneSpec spec{kPaneWarGames, x, y + 36, w, height, count * rowH, -1, &st.dropBar, mx, my};
	ScrollPane pane(p, spec, st.scrolls.Of(spec.id));
	for (int i = 0; i < count; ++i) {
		const int ry = pane.Top() + i * rowH;
		if (!pane.Shows(ry, rowH)) continue;
		const WarGame &g = games[i];
		const bool hot = p.Hover(x, ry, rw, rowH, mx, my);
		if (hot) p.Fill(x, ry, rw, rowH, pal::wellHover);
		VerdictChip(p, g.result, x, ry + (rowH - 28) / 2, chip);
		Body(p, 20, true);
		RawText(p, players, ry, map - players - 10, rowH, Participants(g), pal::text);
		Body(p, 18);
		RawText(p, map, ry, time - map - 12, rowH, g.map.empty() ? "—" : LeagueMapText(g.map), pal::body);
		RawText(p, time, ry, date - time - 8, rowH, Duration(g.durationMs), pal::body);
		const std::string when = DateText(g.at, true);
		p.Font(3);
		RawText(p, date, ry + rowH / 2 - 22, 118, 22, when.substr(0, 10), pal::body);
		RawText(p, date, ry + rowH / 2, 118, 22, when.size() >= 16 ? when.substr(11) : "", pal::caption);
		Body(p, 26, true);
		RawText(p, date + 120, ry, 24, rowH, "›", hot ? pal::redText : pal::caption);
		p.Fill(x, ry + rowH - 1, rw, 1, pal::hairline);
		p.AddHit(x, ry, rw, rowH, kWarDetail, i);
	}
}
}

void PaintWarHistory(Painter &p, const State &st)
{
	const WarHistoryPanel &v = st.clans.history;
	const ScreenLayout l = ScreenLayoutFor(st.viewW, st.viewH, false);
	const int width = std::min(1280, l.w - 2 * l.margin), pad = width < 1200 ? 18 : 28;
	const int left = (l.w - width) / 2, top = l.top, height = std::min(760, l.h - top - l.margin);
	const int x = left + pad, y = top + pad, w = width - 2 * pad, h = height - 2 * pad;
	if (v.file.picture) {
		const Picture &pic = *v.file.picture;
		const int pw = l.w - 2 * (l.margin + pad), ph = l.h - top - l.margin - 2 * pad - 60;
		const int fit = std::max(1, std::min(pw, ph * pic.w / pic.h));
		const int iw = v.file.zoom ? fit * 2 : fit, ih = std::max(1, iw * pic.h / pic.w);
		const int px = l.margin + pad, py = y + 60;
		PaintGlassCard(p, l.margin, top, l.w - 2 * l.margin, l.h - top - l.margin);
		PaintSectionLabel(p, px, y, pw - 424, 42, v.file.zoom ? "Move the pointer to explore the map" : "Final screenshot");
		p.Button(px + pw - 402, y, 220, 42, v.file.zoom ? "Full map" : "Zoom in", kWarMapZoom, 0, st.mouseX, st.mouseY);
		p.Button(px + pw - 166, y, 166, 42, "Back", kWarHistoryBack, 0, st.mouseX, st.mouseY);
		const auto origin = [&](int start, int extent, int size, int cursor) {
			if (size <= extent) return start + (extent - size) / 2;
			const int offset = std::clamp(static_cast<int>(cursor / p.s) - start, 0, extent);
			return start - offset * (size - extent) / extent;
		};
		const int ix = origin(px, pw, iw, st.mouseX - p.ox), iy = origin(py, ph, ih, st.mouseY - p.oy);
		p.Clip(px, py, pw, ph);
		p.Image(ix, iy, iw, ih, pic.px.data(), pic.w, pic.h);
		p.Unclip();
		p.AddHit(std::max(px, ix), std::max(py, iy), std::min(pw, iw), std::min(ph, ih), kWarMapZoom, 1);
		return;
	}
	PaintGlassCard(p, left, top, width, height);
	const WarGame *g = v.detail >= 0 && v.detail < static_cast<int>(v.page.games.size()) ? &v.page.games[v.detail] : nullptr;
	if (steamclans::Enabled()) PaintSectionLabel(p, x, y, w - 188, 24, g ? "War details" : "WAR CLANS history");
	else PaintSectionLabel(p, x, y, w - 188, 24, g ? "War details on this PC" : "War history on this PC");
	Body(p, 32, true);
	int inset = 0;
	if (st.clans.directory) {
		const auto &list = st.clans.directory->clans;
		const auto entry = std::find_if(list.begin(), list.end(), [&](const ClanSummary &c) { return c.leader == v.leader; });
		if (entry != list.end()) {
			PaintClanCrest(p, x, y + 32, 44, ClanCrestId(entry->leader, entry->crest));
			inset = 56;
		}
	}
	RawText(p, x + inset, y + 32, w - 178 - inset, 44, g && !g->tag.empty() ? g->tag : v.tag, pal::text);
	p.Button(x + w - 166, y + 12, 166, 42, "Back", kWarHistoryBack, 0, st.mouseX, st.mouseY);
	if (g) PaintMatch(p, st, *g, x, y + 84, w, h - 84);
	else PaintGames(p, st, x, y + 94, w, h - 94);
}

void WarHistoryAction(int action, int arg)
{
	ClanPanel &clans = g_s.clans;
	if (g_s.view != kViewClans || !clans.me || clans.me != SteamOwnId() || clans.loading || clans.unreadable) return;
	if (!steamclans::Enabled() && clans.me != clans.clan.leader) return;
	WarHistoryPanel &v = clans.history;
	FocusField(kNoField);
	if (action == kWarHistory) {
		if (v.open || arg < 0) return;
		if (arg && (!clans.directory || arg > static_cast<int>(clans.directory->clans.size()) ||
			clans.profile != clans.directory->clans[arg - 1].leader)) return;
		if (!arg && !clans.clan.leader) return;
		v = {};
		v.open = true;
		v.leader = arg ? clans.directory->clans[arg - 1].leader : clans.clan.leader;
		v.tag = arg ? clans.directory->clans[arg - 1].tag : clans.clan.tag;
		RequestWarHistory();
		return;
	}
	if (!v.open || !v.leader) return;
	if (action == kWarMapZoom && v.file.picture) {
		v.file.zoom = !v.file.zoom;
		return;
	}
	if (action == kWarHistoryBack) {
		if (v.file.picture) v.file = {};
		else if (v.detail >= 0) {
			v.file = {};
			v.detail = -1;
		}
		else v = {};
		return;
	}
	if (action == kWarScreenshot || action == kWarReplay) {
		RequestWarFile(action == kWarReplay);
		return;
	}
	if (v.loading) return;
	if (action == kWarDetail && arg >= 0 && arg < static_cast<int>(v.page.games.size())) {
		g_s.scrolls.pos.erase(kPaneWarPlayers);
		v.file = {};
		v.detail = arg;
		return;
	}
	else if (action == kWarLatest) v.cursors.clear();
	else if (action == kWarOlder && v.page.more && !v.page.games.empty()) v.cursors.push_back(v.page.games.back().id);
	else if (action == kWarNewer && !v.cursors.empty()) v.cursors.pop_back();
	else return;
	RequestWarHistory();
}
}
