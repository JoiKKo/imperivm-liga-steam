// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 THIONG
// Part of Imperivm Resurrected. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#include <windows.h>

#include "net/patrons.h"
#include "core/guard.h"
#include "core/json.h"
#include "core/league.h"
#include "core/log.h"
#include "net/leagueclient.h"
#include "net/steamleague.h"

#include <map>
#include <mutex>
#include <thread>

namespace {
const size_t kMaxPerLookup = 16;
const DWORD kKeepMs = 15 * 60 * 1000;
const DWORD kRetryMs = 2 * 60 * 1000;

struct Entry {
	LeagueBadge badge;
	LeagueFrame frame;
	bool linked = false;
	DWORD at = 0;
};

std::mutex g_mx;
std::map<uint64_t, Entry> g_cache;
bool g_busy = false;
DWORD g_failedAt = 0;

void Lookup(std::vector<uint64_t> ids)
{
	std::string list;
	for (size_t i = 0; i < ids.size(); i++) list += (i ? "," : "") + std::to_string(ids[i]);
	std::map<uint64_t, LeagueLookupEntry> found;
	Json j;
	std::string err = LeagueGetJson("/v1/players/lookup?ids=" + list, j);
	if (err.empty() && !LeagueParsePlayersLookup(j, found)) err = "unexpected answer";
	if (!err.empty()) LogW("league", "could not read player badges (%s)", err.c_str());

	std::lock_guard<std::mutex> lock(g_mx);
	g_busy = false;
	const DWORD now = GetTickCount();
	if (!err.empty()) {
		g_failedAt = now;
		return;
	}
	for (uint64_t id : ids) {
		Entry &e = g_cache[id];
		e = Entry();
		e.at = now;
		const auto p = found.find(id);
		if (p == found.end()) continue;
		e.badge = p->second.badge;
		e.frame = p->second.frame;
		e.linked = p->second.linked;
	}
}
}

LeagueBadge PlayerBadgeOf(uint64_t id)
{
	std::lock_guard<std::mutex> lock(g_mx);
	auto it = g_cache.find(id);
	return it == g_cache.end() ? LeagueBadge() : it->second.badge;
}

LeagueFrame PlayerFrameOf(uint64_t id)
{
	std::lock_guard<std::mutex> lock(g_mx);
	auto it = g_cache.find(id);
	return it == g_cache.end() ? LeagueFrame() : it->second.frame;
}

bool PlayerLinkedOf(uint64_t id)
{
	std::lock_guard<std::mutex> lock(g_mx);
	const auto it = g_cache.find(id);
	return it != g_cache.end() && it->second.linked;
}

void PatronsWatch(const std::vector<uint64_t> &ids)
{
	if (SteamLeagueEnabled()) return;
	std::vector<uint64_t> wanted;
	{
		std::lock_guard<std::mutex> lock(g_mx);
		const DWORD now = GetTickCount();
		if (g_busy || (g_failedAt && now - g_failedAt < kRetryMs)) return;
		for (uint64_t id : ids) {
			auto it = g_cache.find(id);
			if (id && (it == g_cache.end() || now - it->second.at > kKeepMs)) wanted.push_back(id);
			if (wanted.size() == kMaxPerLookup) break;
		}
		if (wanted.empty()) return;
		g_busy = true;
		g_failedAt = 0;
	}
	SafeThread(Lookup, wanted).detach();
}

void PatronsForget(uint64_t id)
{
	std::lock_guard<std::mutex> lock(g_mx);
	g_cache.erase(id);
}
