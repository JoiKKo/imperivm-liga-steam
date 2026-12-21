// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 THIONG
// Part of Imperivm Resurrected. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#include "net/warroom.h"

#include <windows.h>

#include <mutex>
#include <set>

#include "net/steamnet.h"

namespace {
// Steam increments the membership counter before installing the first set of peers, even before
// the new lobby is published to the UI. Never rely on the room title or on a visitor's local roster.
struct Session {
	WarClans rules;
	std::string ticket;
	uint32_t membership = 0;
	uint64_t lobby = 0;
	std::map<uint64_t, DWORD> kicked;
	DWORD checked = 0;
	bool armed = false;
};
Session g_session;
std::mutex g_lock;

bool Current()
{
	return g_session.armed && g_session.membership == SteamMembership();
}
}

void WarRoomPrepare(const WarClans &policy, const std::string &ticket)
{
	std::lock_guard<std::mutex> lock(g_lock);
	g_session = {};
	if (policy.Mode().empty()) return;
	g_session.rules = policy;
	g_session.ticket = ticket;
	g_session.armed = true;
	g_session.membership = SteamMembership() + 1;
}

std::string WarRoomTicket(uint64_t lobby)
{
	std::lock_guard<std::mutex> lock(g_lock);
	return lobby && Current() && lobby == g_session.lobby ? g_session.ticket : std::string();
}

void WarRoomCreateFailed()
{
	std::lock_guard<std::mutex> lock(g_lock);
	if (!Current()) g_session = {};
}

void WarRoomFilter(std::map<uint64_t, int> &peers)
{
	std::lock_guard<std::mutex> lock(g_lock);
	if (!Current()) return;
	for (auto it = peers.begin(); it != peers.end();) {
		if (!g_session.rules.Allows(it->first)) it = peers.erase(it);
		else ++it;
	}
}

void WarRoomTick()
{
	const DWORD now = GetTickCount();
	{
		std::lock_guard<std::mutex> lock(g_lock);
		if (!g_session.armed) return;
		const uint32_t generation = SteamMembership();
		if (g_session.membership != generation) {
			if (g_session.membership != generation + 1) g_session = {};
			return;
		}
		if (g_session.checked && now - g_session.checked < 100) return;
		g_session.checked = now;
	}
	const OnlineRoom room = SteamCurrentRoom();
	if (!room.id || room.info.playing) return;
	std::set<uint64_t> rejected;
	{
		std::lock_guard<std::mutex> lock(g_lock);
		if (!Current()) return;
		if (!room.owner || !room.info.leagueTag.empty()) {
			// A cancelled request followed by joining someone else's room or a league match.
			g_session = {};
			return;
		}
		if (!g_session.lobby) g_session.lobby = room.id;
		if (room.id != g_session.lobby) return;
		for (const OnlineMember &m : room.members) {
			if (m.me || !m.id || g_session.rules.Allows(m.id)) continue;
			DWORD &last = g_session.kicked[m.id];
			if (last && now - last < 1500) continue;
			last = now;
			rejected.insert(m.id);
		}
	}
	for (uint64_t id : rejected) {
		if (SteamCurrentRoom().id == room.id) SteamKick(id);
	}
}

bool WarRoomCanStart(const OnlineRoom &room, int humans)
{
	{
		std::lock_guard<std::mutex> lock(g_lock);
		if (!Current()) return !IsWarClans(room.info.mode);
	}
	const OnlineRoom live = SteamCurrentRoom();
	std::lock_guard<std::mutex> lock(g_lock);
	if (!Current() || !live.owner || !live.id || live.id != room.id || (g_session.lobby && live.id != g_session.lobby) ||
		live.info.mode != g_session.rules.Mode() || live.bannedPresent || !live.restarting.empty() || live.info.specLobby ||
		humans != static_cast<int>(live.members.size())) return false;
	std::set<int> numbers;
	std::set<uint64_t> seen;
	bool host = false;
	for (const OnlineMember &m : live.members) {
		if (!g_session.rules.Allows(m.id) || m.number <= 0 || !numbers.insert(m.number).second || !seen.insert(m.id).second) return false;
		if (m.me && m.owner && m.id == SteamOwnId()) host = true;
	}
	if (!host || !g_session.rules.HasLeaders(seen)) return false;
	g_session.lobby = live.id;
	return true;
}
