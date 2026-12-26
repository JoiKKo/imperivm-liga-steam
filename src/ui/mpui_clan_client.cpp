// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 THIONG
// Part of Imperivm Liga Steam. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#include "ui/mpui_internal.h"

#include <algorithm>
#include <memory>
#include <mutex>
#include <set>
#include <utility>
#include <vector>

#include "core/guard.h"
#include "core/winpath.h"
#include "net/clanclient.h"
#include "net/steamclans.h"
#include "net/warroom.h"
#include "ui/clans.h"
#include "ui/modui.h"

namespace mpui_impl {
namespace {
struct Completion {
	unsigned serial;
	ClanQuery query;
	ClanResponse result;
	std::shared_ptr<const Picture> picture;
};

std::mutex g_completedLock;
std::vector<Completion> g_completed;
unsigned g_serial = 0;
WarClans g_approved;
std::string g_ticket;
unsigned g_approvedSerial = 0;

unsigned Submit(const ClanQuery &query)
{
	const unsigned id = ++g_serial;
	SafeThread([id, query] {
		Completion done{id, query};
		if (!Guard("clan request", [&] {
			done.result = ClanFetch(query);
			if (query.op != ClanOp::Screenshot || !done.result.error.empty()) return;
			auto image = std::make_shared<Picture>();
			if (LoadPicture(winpath::Widen(done.result.savedFile, CP_ACP), *image)) done.picture = std::move(image);
			else done.result.error = "Could not open the final screenshot.";
		})) done.result.error = steamclans::Enabled() ? "Could not load clans from Steam." : "Could not load your local clan.";
		std::lock_guard<std::mutex> lock(g_completedLock);
		g_completed.push_back(std::move(done));
	}).detach();
	return id;
}

void FinishEdit(const ClanQuery &query, ClanResponse &reply)
{
	ClanPanel &v = g_s.clans;
	v.loading = false;
	v.error = !reply.error.empty();
	if (v.error) {
		v.unreadable = query.op == ClanOp::Directory;
		v.notice = Tr(reply.error);
		return;
	}
	v.unreadable = false;
	v.clan = reply.directory.mine;
	if (steamclans::Enabled()) {
		v.directory = std::make_shared<ClanDirectory>(std::move(reply.directory));
		v.standings = !v.clan.leader && v.directory->invitations.empty();
		v.confirmLeave = false;
		v.profile = 0;
		if (query.op != ClanOp::Role) v.crest = -1;
		ClanSearchChanged();
	}
	if (query.op != ClanOp::Role) v.tag = v.clan.tag;
	v.account.clear();
	if (query.op == ClanOp::Tag) v.notice = Tr("Clan saved.");
	else if (query.op == ClanOp::Role && v.directory && v.directory->pending.count(query.target)) v.notice = Tr("Invitation pending.");
	else if (query.op == ClanOp::Role) v.notice = Tr(query.role == ClanRole::None ? "Player removed." : "Roster updated.");
	else if (query.op == ClanOp::Accept) v.notice = Tr("You joined the clan.");
	else if (query.op == ClanOp::Leave) v.notice = Tr("You left the clan.");
	else v.notice.clear();
}

void FinishDirectory(ClanResponse &reply)
{
	WarPanel &v = g_s.warDraft;
	v.loading = false;
	v.error = reply.error.empty() ? std::string() : Tr(reply.error);
	if (!v.error.empty()) {
		v.directory.reset();
		return;
	}
	v.directory = std::make_shared<ClanDirectory>(std::move(reply.directory));
	const Clan &mine = v.directory->mine;
	if (v.opponent && std::none_of(v.directory->clans.begin(), v.directory->clans.end(),
		[&](const ClanSummary &c) { return c.leader == v.opponent; })) v.opponent = 0;
	if (!v.opponent && mine.academy.empty()) v.academy = false;
}

std::set<uint64_t> WarLeaders(const WarPanel &v)
{
	std::set<uint64_t> leaders{v.me};
	if (v.opponent && steamclans::Enabled()) leaders.insert(v.opponent);
	return leaders;
}

void FinishWar(const Completion &done)
{
	WarPanel &v = g_s.war;
	v.loading = false;
	if (g_s.view != kViewCreate || !v.enabled || g_s.room.id || g_s.game.active || g_s.connecting) return;
	const ClanResponse &reply = done.result;
	if (!reply.error.empty()) {
		ModUiToast(Tr(reply.error));
		return;
	}
	WarClans approved;
	if (!v.directory || v.directory->mine.leader != v.me || v.academy != done.query.academy ||
		done.query.ids != WarLeaders(v) || !v.directory->Matches(reply.war, done.query.ids) ||
		!approved.Configure(reply.war, v.me, done.query.ids, v.academy)) {
		ModUiToast(Tr("Check the rosters and select the clans again."));
		return;
	}
	for (const Clan &clan : reply.war.clans) ClanCacheRoster(clan, false);
	// Re-run the normal creation checks on the UI thread. This approval is valid only for this call.
	g_approved = std::move(approved);
	g_ticket = reply.ticket;
	g_approvedSerial = done.serial;
	DoAction(kCreateOk, 0);
	g_approvedSerial = 0;
	g_approved = {};
	g_ticket.clear();
}
}

void RequestClanEdit(int action, uint64_t target)
{
	ClanPanel &v = g_s.clans;
	if (!v.me || v.me != SteamOwnId()) {
		v.unreadable = v.error = true;
		v.notice = Tr("Sign in to Steam to manage your clan.");
		return;
	}
	ClanQuery query;
	query.actor = v.me;
	if (action == kClanSave) {
		query.op = ClanOp::Tag;
		query.tag = v.tag;
		if (v.directory) query.crest = v.crest;
	}
	else if (action == kClanAccept || action == kClanLeave) {
		if (!steamclans::Enabled() || !target) return;
		query.op = action == kClanAccept ? ClanOp::Accept : ClanOp::Leave;
		query.target = target;
	}
	else if (action == kClanMember || action == kClanAcademy || action == kClanRemove) {
		query.op = ClanOp::Role;
		query.role = action == kClanMember ? ClanRole::Member : action == kClanAcademy ? ClanRole::Academy : ClanRole::None;
		query.target = ClanParseSteamId(v.account);
		if (!query.target) {
			v.error = true;
			v.notice = Tr("Enter a 17-digit SteamID64.");
			return;
		}
	}
	else if (action != kClans) return;
	v.loading = true;
	v.error = false;
	v.notice = Tr("Loading...");
	v.request = Submit(query);
}

void RequestWarHistory()
{
	WarHistoryPanel &v = g_s.clans.history;
	ClanQuery query{ClanOp::History, g_s.clans.me};
	query.target = v.leader;
	if (!v.cursors.empty()) query.before = v.cursors.back();
	v.page = {};
	v.file = {};
	v.detail = -1;
	v.error.clear();
	v.loading = true;
	v.request = Submit(query);
	g_s.scrolls.pos.erase(kPaneWarGames);
}

void RequestWarFile(bool replay)
{
	WarHistoryPanel &v = g_s.clans.history;
	if (v.file.request || v.detail < 0 || v.detail >= static_cast<int>(v.page.games.size())) return;
	const WarGame &game = v.page.games[v.detail];
	ClanQuery query{replay ? ClanOp::Replay : ClanOp::Screenshot, g_s.clans.me};
	query.game = game.id;
	query.file = replay ? game.replay : game.screenshot;
	if (!query.file.bytes) return;
	v.file = {};
	v.file.request = Submit(query);
}

void RequestWarDirectory()
{
	WarPanel &v = g_s.warDraft;
	if (v.loading) return;
	if (!v.me || v.me != SteamOwnId()) {
		v.error = Tr("Sign in to Steam to manage your clan.");
		return;
	}
	if (!v.directory && g_s.war.me == v.me) {
		v.academy = g_s.war.academy;
		v.opponent = g_s.war.opponent;
	}
	v.loading = true;
	v.error.clear();
	v.request = Submit({ClanOp::Directory, v.me});
}

bool PrepareWarRoom(OnlineCreateSettings &settings)
{
	WarPanel &v = g_s.war;
	if (!v.enabled) {
		WarRoomPrepare({});
		return true;
	}
	if (!v.me || v.me != SteamOwnId() || !v.directory || v.directory->mine.leader != v.me || g_s.view != kViewCreate) {
		ModUiToast(Tr("Check your roster and set up WAR CLANS again."));
		return false;
	}
	if (!g_approvedSerial || g_approvedSerial != v.request) {
		if (!v.loading) {
			ClanQuery query{ClanOp::War, v.me};
			query.ids = WarLeaders(v);
			query.academy = v.academy;
			v.loading = true;
			v.request = Submit(query);
		}
		return false;
	}
	settings.mode = g_approved.Mode();
	settings.spectators = false;
	settings.specDelay = 0;
	WarRoomPrepare(g_approved, g_ticket);
	return true;
}

void ClanFrame()
{
	std::vector<Completion> replies;
	{
		std::lock_guard<std::mutex> lock(g_completedLock);
		replies.swap(g_completed);
	}
	const uint64_t me = SteamOwnId();
	if (g_s.war.enabled && g_s.war.me != me) {
		g_s.war = {};
		if (g_s.view == kViewCreate) g_s.view = kViewList;
	}
	for (Completion &done : replies) {
		if (done.query.actor != me) continue;
		if (done.query.op == ClanOp::Screenshot || done.query.op == ClanOp::Replay) {
			WarHistoryPanel &v = g_s.clans.history;
			if (!v.open || v.file.request != done.serial || v.detail < 0 ||
				v.detail >= static_cast<int>(v.page.games.size()) || v.page.games[v.detail].id != done.query.game) continue;
			v.file.request = 0;
			v.file.error = !done.result.error.empty();
			if (v.file.error) v.file.notice = Tr(done.result.error);
			else if (done.query.op == ClanOp::Screenshot) v.file.picture = std::move(done.picture);
			else v.file.notice = Tr("Replay available in Load game > Replays in the original profile.");
			continue;
		}
		if (done.query.op == ClanOp::History) {
			WarHistoryPanel &v = g_s.clans.history;
			if (!v.open || v.request != done.serial || v.leader != done.query.target) continue;
			v.loading = false;
			v.error = done.result.error.empty() ? std::string() : Tr(done.result.error);
			v.page = std::move(done.result.history);
			continue;
		}
		if (done.query.op == ClanOp::War) {
			if (g_s.war.request == done.serial) FinishWar(done);
			continue;
		}
		if (done.result.error.empty()) ClanCacheRoster(done.result.directory.mine, done.query.op != ClanOp::Directory);
		if (g_s.clans.request == done.serial) FinishEdit(done.query, done.result);
		else if (g_s.warDraft.request == done.serial) FinishDirectory(done.result);
	}
}
}
