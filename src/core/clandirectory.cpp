// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 THIONG
// Part of Imperivm Resurrected. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#include "core/clandirectory.h"

#include <windows.h>

#include <climits>
#include <cstdint>
#include <map>
#include <set>
#include <string>
#include <utility>

#include "core/winpath.h"

namespace {

struct TagLess {
	bool operator()(const std::wstring &a, const std::wstring &b) const
	{
		return CompareStringOrdinal(a.c_str(), -1, b.c_str(), -1, TRUE) == CSTR_LESS_THAN;
	}
};

// Both spellings are reserved, as in ClanRoster::SetTag. Index them once for the entire directory.
struct Tags {
	std::set<std::wstring, TagLess> used;

	bool Add(const std::string &tag)
	{
		if (!ClanTagValid(tag)) return false;
		const std::wstring wide = winpath::Widen(tag, CP_UTF8);
		return used.insert(wide).second && used.insert(L"ℭ." + wide).second;
	}
};

uint64_t Account(const Json *id)
{
	return id && id->type == Json::String ? ClanParseSteamId(id->str) : 0;
}

bool Count(const Json *value, int &out)
{
	if (!value || value->type != Json::Number || !(value->num >= 0 && value->num < INT_MAX)) return false;
	out = static_cast<int>(value->num);
	return out == value->num;
}

bool ReadOwn(const Json &item, const std::set<uint64_t> &leaders, uint64_t me, Clan &out)
{
	if (item.type == Json::Null) return !leaders.count(me);
	if (item.type != Json::Object) return false;
	// The private entry uses the same shape and account checks as the WAR roster.
	Json root;
	root.Set("version", Json::MakeNumber(1));
	root.Set("clans", Json::MakeArray()).arr.push_back(item);
	ClanRoster roster;
	if (!roster.FromJson(root)) return false;
	out = std::move(roster.clans.front());
	if (out.Role(me) == ClanRole::None) return false;
	for (uint64_t id : out.members) {
		if (leaders.count(id)) return false;
	}
	for (uint64_t id : out.academy) {
		if (leaders.count(id)) return false;
	}
	return true;
}

}

bool ClanDirectory::Read(const Json &value, uint64_t me)
{
	if (!ClanParseSteamId(std::to_string(me)) || value.type != Json::Object || value.obj.size() != 3 || value.GetNumber("version") != 1) return false;
	const Json *list = value.Get("clans"), *own = value.Get("mine");
	if (!list || list->type != Json::Array || !own) return false;
	ClanDirectory next;
	next.clans.reserve(list->arr.size());
	std::set<uint64_t> leaders;
	Tags tags;
	for (const Json &item : list->arr) {
		if (item.type != Json::Object || item.obj.size() != 4) return false;
		ClanSummary c;
		c.leader = Account(item.Get("leader"));
		const Json *tag = item.Get("tag");
		if (!c.leader || !leaders.insert(c.leader).second || !tag || tag->type != Json::String || !tags.Add(tag->str)) return false;
		if (!Count(item.Get("members"), c.members) || !Count(item.Get("academy"), c.academy)) return false;
		c.tag = tag->str;
		next.clans.push_back(std::move(c));
	}
	if (!ReadOwn(*own, leaders, me, next.mine)) return false;
	if (next.mine.leader) {
		if (!leaders.count(next.mine.leader)) return false;
		for (const ClanSummary &c : next.clans) {
			if (c.leader != next.mine.leader) continue;
			if (c.tag != next.mine.tag || static_cast<size_t>(c.members) != next.mine.members.size() ||
				static_cast<size_t>(c.academy) != next.mine.academy.size()) return false;
			break;
		}
	}
	*this = std::move(next);
	return true;
}

bool ClanDirectory::Matches(const ClanRoster &roster, const std::set<uint64_t> &leaders) const
{
	if (leaders.empty() || roster.clans.size() != leaders.size()) return false;
	// A member can join or leave between the selector and creation. Only the chosen clans must be the same.
	std::map<uint64_t, std::string> selected;
	for (const ClanSummary &c : clans) {
		if (leaders.count(c.leader)) selected.emplace(c.leader, c.tag);
	}
	for (const Clan &c : roster.clans) {
		const auto it = selected.find(c.leader);
		if (it == selected.end() || it->second != c.tag) return false;
		selected.erase(it);
	}
	return true;
}

bool ReadClanNames(const Json &value, const std::set<uint64_t> &requested, ClanNames &names)
{
	if (value.type != Json::Object || value.obj.size() != 2 || value.GetNumber("version") != 1) return false;
	const Json *labels = value.Get("labels");
	if (!labels || labels->type != Json::Array || labels->arr.size() > requested.size()) return false;
	ClanNames next;
	Tags tags;
	std::set<std::string> known;
	for (const Json &item : labels->arr) {
		if (item.type != Json::Object || item.obj.size() != 3) return false;
		const uint64_t id = Account(item.Get("id"));
		const Json *tag = item.Get("tag"), *academy = item.Get("academy");
		if (!id || !requested.count(id) || !tag || tag->type != Json::String || !academy || academy->type != Json::Bool) return false;
		if (known.insert(tag->str).second && !tags.Add(tag->str)) return false;
		if (!next.emplace(id, ClanName{tag->str, academy->b}).second) return false;
	}
	names.swap(next);
	return true;
}
