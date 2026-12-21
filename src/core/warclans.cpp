// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 THIONG
// Part of Imperivm Resurrected. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#include "core/warclans.h"

#include <utility>
#include <vector>

namespace {

// Steam's "mode" contains the academy flag and the tags. A space is never valid in a clan tag.
constexpr char kPrefix[] = "WAR CLANS ";
constexpr size_t kFlag = sizeof(kPrefix) - 1;
constexpr size_t kFirstTag = kFlag + 2;
constexpr size_t kMaxModeBytes = kFirstTag + WarClans::kMaxClans * (10 * 4 + 1) - 1;

bool ReadMode(const std::string &mode, std::vector<std::string> *tags)
{
	if (mode.size() <= kFirstTag || mode.size() > kMaxModeBytes || mode.compare(0, kFlag, kPrefix) != 0 ||
		(mode[kFlag] != '0' && mode[kFlag] != '1') || mode[kFlag + 1] != ' ') return false;
	std::set<std::string> seen;
	for (size_t at = kFirstTag;;) {
		const size_t end = mode.find(' ', at);
		const std::string tag = mode.substr(at, end - at);
		if (seen.size() == WarClans::kMaxClans || !ClanTagValid(tag) || !seen.insert(tag).second) return false;
		if (tags) tags->push_back(tag);
		if (end == std::string::npos) return true;
		at = end + 1;
	}
}

}

bool WarClans::Configure(const ClanRoster &roster, uint64_t host, const std::set<uint64_t> &leaders, bool academy)
{
	*this = {};
	if (!host || leaders.empty() || leaders.size() > kMaxClans) return false;
	const Clan *own = roster.Find(host);
	if (!own || !leaders.count(own->leader)) return false;

	ClanRoster selected;
	auto accounts = std::make_shared<std::set<uint64_t>>();
	auto add = [&](uint64_t id) { return ClanParseSteamId(std::to_string(id)) && accounts->insert(id).second; };
	std::string others;
	for (const Clan &clan : roster.clans) {
		if (!leaders.count(clan.leader)) continue;
		if (!add(clan.leader) || selected.SetTag(clan.leader, clan.tag) != ClanResult::Ok) return false;
		for (uint64_t id : clan.members) {
			if (!add(id)) return false;
		}
		for (uint64_t id : clan.academy) {
			if (!add(id)) return false;
		}
		if (&clan != own) others += " " + clan.tag;
	}
	if (selected.clans.size() != leaders.size()) return false;
	// Check for duplicate identities across both roles before excluding academy players.
	if (!academy) {
		for (const Clan &clan : roster.clans) {
			if (leaders.count(clan.leader)) {
				for (uint64_t id : clan.academy) accounts->erase(id);
			}
		}
	}
	if (!accounts->count(host)) return false;
	allowed = std::move(accounts);
	if (leaders.size() == 2) required = leaders;
	mode = std::string(kPrefix) + (academy ? "1 " : "0 ") + own->tag + others;
	return true;
}

bool WarClans::Allows(uint64_t id) const
{
	return allowed && allowed->count(id);
}

bool WarClans::HasLeaders(const std::set<uint64_t> &players) const
{
	for (const auto id : required) {
		if (!players.count(id)) return false;
	}
	return true;
}

std::string WarClans::Mode() const
{
	return mode;
}

bool IsWarClans(const std::string &mode)
{
	return ReadMode(mode, nullptr);
}

std::vector<std::string> WarClanList(const std::string &mode)
{
	std::vector<std::string> tags;
	if (!ReadMode(mode, &tags)) tags.clear();
	return tags;
}

std::string WarClansTags(const std::string &mode)
{
	std::string tags;
	for (const auto &tag : WarClanList(mode)) {
		if (!tags.empty()) tags += " · ";
		tags += tag;
	}
	return tags;
}

bool WarClansAcademy(const std::string &mode)
{
	return IsWarClans(mode) && mode[kFlag] == '1';
}
