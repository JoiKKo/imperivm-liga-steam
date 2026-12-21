// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 THIONG
// Part of Imperivm Resurrected. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#include "ui/clans.h"

#include <windows.h>
#include <map>
#include <mutex>
#include <set>
#include <utility>

#include "core/guard.h"
#include "net/clanclient.h"
#include "net/steamnet.h"

namespace {
struct Entry {
	ClanName name;
	DWORD since = 0;
};
std::mutex g_lock;
std::map<uint64_t, Entry> g_known;
std::set<uint64_t> g_wanted;
uint64_t g_player = 0;
unsigned g_version = 0;
bool g_busy = false;
DWORD g_next = 0;

void FetchNames(ClanQuery q, unsigned version)
{
	ClanResponse result;
	const bool ok = Guard("clan labels", [&] { result = ClanFetch(q); }) && result.error.empty();
	const DWORD now = GetTickCount();
	std::lock_guard<std::mutex> lock(g_lock);
	g_busy = false;
	if (g_version != version || q.actor != g_player) return;
	g_next = now + (ok ? 500 : 10000);
	if (!ok) return;
	if (g_known.size() > 4096) g_known.clear();
	for (uint64_t id : q.ids) g_known[id] = {result.names[id], now};
}
}

std::string ClanDisplayName(uint64_t id, const std::string &name)
{
	if (!id || name.empty()) return name;
	std::lock_guard<std::mutex> lock(g_lock);
	const auto it = g_known.find(id);
	const DWORD age = it == g_known.end() ? MAXDWORD : GetTickCount() - it->second.since;
	if (age >= 30000 && g_wanted.size() < 512) g_wanted.insert(id);
	if (age >= 120000 || it == g_known.end()) return name;
	const ClanName &n = it->second.name;
	return ClanLabel(n.tag, n.academy ? ClanRole::Academy : ClanRole::Member, name);
}

void ClanCacheRoster(const Clan &clan, bool reset)
{
	std::lock_guard<std::mutex> lock(g_lock);
	++g_version;
	if (reset) g_known.clear();
	if (!clan.leader) return;
	const DWORD now = GetTickCount();
	g_known[clan.leader] = {{clan.tag, false}, now};
	for (uint64_t id : clan.members) g_known[id] = {{clan.tag, false}, now};
	for (uint64_t id : clan.academy) g_known[id] = {{clan.tag, true}, now};
}

void ClanNamesTick()
{
	const uint64_t me = SteamOwnId();
	std::lock_guard<std::mutex> lock(g_lock);
	if (me != g_player) {
		g_player = me;
		++g_version;
		g_known.clear();
		g_wanted.clear();
		g_next = 0;
	}
	if (!me || g_busy || g_wanted.empty() || (g_next && static_cast<int32_t>(GetTickCount() - g_next) < 0)) return;
	ClanQuery query;
	query.actor = me;
	query.op = ClanOp::Labels;
	while (!g_wanted.empty() && query.ids.size() < 64) {
		query.ids.insert(*g_wanted.begin());
		g_wanted.erase(g_wanted.begin());
	}
	g_busy = true;
	SafeThread(FetchNames, query, g_version).detach();
}
