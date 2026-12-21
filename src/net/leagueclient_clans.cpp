// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Imperivm Resurrected contributors
// Part of Imperivm Resurrected. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#include "net/clanclient.h"

#define NOMINMAX
#include <windows.h>

#include <cstdint>
#include <mutex>
#include <string>
#include <utility>

#include "core/json.h"
#include "core/winpath.h"
#include "net/steamclan_registry.h"
#include "net/steamclans.h"
#include "net/steamnet.h"
#include "net/warlocal.h"

namespace {
// UI edits, name lookups and pending War reports run on different workers.
std::mutex g_registry;

bool EnsureFolder(const std::string &path)
{
	if (CreateDirectoryA(path.c_str(), nullptr)) return true;
	if (GetLastError() != ERROR_ALREADY_EXISTS) return false;
	const DWORD attr = GetFileAttributesA(path.c_str());
	return attr != INVALID_FILE_ATTRIBUTES && (attr & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) == FILE_ATTRIBUTE_DIRECTORY;
}

bool Folder(uint64_t actor, std::string &dir)
{
	dir = winpath::GameDir() + "\\imperivm-resurrected";
	if (!EnsureFolder(dir)) return false;
	dir += "\\Clans";
	if (!EnsureFolder(dir)) return false;
	dir += "\\" + std::to_string(actor);
	return EnsureFolder(dir);
}

bool Load(uint64_t actor, std::string &dir, ClanRoster &roster)
{
	if (!Folder(actor, dir)) return false;
	const std::string path = dir + "\\roster.json";
	const DWORD attr = GetFileAttributesA(path.c_str());
	if (attr == INVALID_FILE_ATTRIBUTES) return GetLastError() == ERROR_FILE_NOT_FOUND;
	Json data;
	return !(attr & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) && ReadJsonFile(path, data) && roster.FromJson(data) &&
		roster.clans.size() == 1 && roster.clans.front().leader == actor;
}

const char *Failure(ClanResult code)
{
	switch (code) {
	case ClanResult::InvalidId: return "Enter a 17-digit SteamID64.";
	case ClanResult::InvalidTag: return "Use 1 to 10 visible characters without spaces.";
	case ClanResult::NotLeader: return "Only the leader can edit the clan. The leader cannot be moved or removed.";
	case ClanResult::NotMember: return "This account is not in your clan.";
	default: return "Could not save your local clan.";
	}
}

bool Session(uint64_t actor)
{
	return actor && actor == SteamOwnId() && ClanParseSteamId(std::to_string(actor)) == actor;
}
}

ClanResponse ClanFetch(const ClanQuery &q)
{
	std::lock_guard<std::mutex> lock(g_registry);
	ClanResponse reply;
	if (!Session(q.actor)) {
		reply.error = "Sign in to Steam to manage your clan.";
		return reply;
	}
	ClanRoster roster;
	std::string dir;
	if (steamclans::Enabled()) {
		if (!Folder(q.actor, dir)) {
			reply.error = "Could not load your local clan.";
			return reply;
		}
		return steamclans::Fetch(q, dir);
	}
	if (!Load(q.actor, dir, roster)) {
		reply.error = "Could not load your local clan.";
		return reply;
	}
	switch (q.op) {
	case ClanOp::Accept:
	case ClanOp::Leave:
		reply.error = "Could not load clans from Steam.";
		return reply;
	case ClanOp::Tag:
	case ClanOp::Role: {
		const ClanResult status = q.op == ClanOp::Tag ? roster.SetTag(q.actor, q.tag) : roster.SetRole(q.actor, q.target, q.role);
		if (status != ClanResult::Ok) reply.error = Failure(status);
		else if (!Session(q.actor) || !WriteJsonFile(dir + "\\roster.json", roster.ToJson())) reply.error = "Could not save your local clan.";
		if (!reply.error.empty()) return reply;
		break;
	}
	case ClanOp::Directory: break;
	case ClanOp::War:
		if (roster.clans.empty() || q.ids.size() != 1 || !q.ids.count(q.actor)) {
			reply.error = "Check your roster and set up WAR CLANS again.";
			return reply;
		}
		reply.war = std::move(roster);
		// Only the host queues a start snapshot. This local marker never enters Steam lobby data.
		reply.ticket = "local";
		return reply;
	case ClanOp::Labels:
		for (uint64_t id : q.ids) {
			if (const Clan *c = roster.Find(id)) reply.names[id] = {c->tag, c->Role(id) == ClanRole::Academy};
		}
		return reply;
	case ClanOp::History:
	case ClanOp::Screenshot:
	case ClanOp::Replay:
		if (roster.clans.empty() || (q.op == ClanOp::History && q.target != q.actor)) {
			reply.error = "Could not load your local clan.";
			return reply;
		}
		return LocalWarHistory(dir, q);
	}
	if (!roster.clans.empty()) {
		const Clan &c = roster.clans.front();
		reply.directory.clans.push_back({c.leader, c.tag, static_cast<int>(c.members.size()), static_cast<int>(c.academy.size())});
		reply.directory.mine = std::move(roster.clans.front());
	}
	return reply;
}

WarDelivery ClanSendWar(uint64_t actor, bool start, const Json &body)
{
	std::lock_guard<std::mutex> lock(g_registry);
	std::string dir;
	ClanRoster roster;
	if (!Session(actor) || !Folder(actor, dir)) return WarDelivery::Retry;
	if (body.Get("media")) return LocalWarSend(dir, actor, {}, false, body);
	if (body.Get("steamWar")) {
		if (!steamclans::Enabled()) return WarDelivery::Retry;
		return steamclans::Deliver(dir, actor, start, body);
	}
	if (!Load(actor, dir, roster)) return WarDelivery::Retry;
	if (roster.clans.empty()) return WarDelivery::Rejected;
	return LocalWarSend(dir, actor, roster, start, body);
}
