// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 THIONG
// Part of Imperivm Resurrected. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#include "core/clanroster.h"

#include <windows.h>

#include <algorithm>
#include <cstdint>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "core/winpath.h"

namespace {

constexpr char kAcademy[] = "ℭ.";
constexpr int kMaxTagLength = 10;

bool SteamAccount(uint64_t id)
{
	// Public universe, individual desktop account, nonzero 32-bit account number.
	constexpr uint64_t kBase = 76561197960265728ULL;
	return id > kBase && id <= kBase + UINT32_MAX;
}

bool VisibleTag(const std::wstring &tag)
{
	if (tag.empty() || tag.size() > 2 * kMaxTagLength) return false;
	WORD classes[2 * kMaxTagLength], marks[2 * kMaxTagLength];
	const int n = static_cast<int>(tag.size());
	if (!GetStringTypeW(CT_CTYPE1, tag.data(), n, classes) || !GetStringTypeW(CT_CTYPE3, tag.data(), n, marks)) return false;
	int length = 0;
	for (int i = 0; i < n; i++) {
		if (++length > kMaxTagLength) return false;
		const wchar_t c = tag[i];
		if (IS_HIGH_SURROGATE(c)) {
			// UTF-8 was validated on conversion. Windows classifies each half separately, even for invisible formatting codes.
			const unsigned cp = 0x10000 + ((c - 0xd800) << 10) + (tag[++i] - 0xdc00);
			if (cp >= 0x40000 || (cp >= 0x1bca0 && cp <= 0x1bca3) || (cp >= 0x1d173 && cp <= 0x1d17a)) return false;
			continue;
		}
		if (!(classes[i] & C1_DEFINED) || (classes[i] & (C1_SPACE | C1_CNTRL)) || (marks[i] & (C3_NONSPACING | C3_VOWELMARK))) return false;
		// Hangul fillers and the blank Braille cell are letters or symbols to Windows.
		if (c == 0x115f || c == 0x1160 || c == 0x2800 || c == 0x3164 || c == 0xffa0 || c == 0xfffd) return false;
	}
	return true;
}

bool SameTag(const std::wstring &a, const std::wstring &b)
{
	return CompareStringOrdinal(a.c_str(), -1, b.c_str(), -1, TRUE) == CSTR_EQUAL;
}

Json AccountList(const std::vector<uint64_t> &ids)
{
	Json list = Json::MakeArray();
	for (uint64_t id : ids) list.arr.push_back(Json::MakeString(std::to_string(id)));
	return list;
}

bool ReadAccounts(const Json *list, std::vector<uint64_t> &ids, std::set<uint64_t> &seen)
{
	if (!list || list->type != Json::Array) return false;
	for (const Json &entry : list->arr) {
		if (entry.type != Json::String) return false;
		const uint64_t id = ClanParseSteamId(entry.str);
		if (!id || !seen.insert(id).second) return false;
		ids.push_back(id);
	}
	return true;
}

}

bool ClanTagValid(const std::string &tag)
{
	return tag.size() <= 4 * kMaxTagLength && VisibleTag(winpath::Widen(tag, CP_UTF8));
}

uint64_t ClanParseSteamId(const std::string &text)
{
	if (text.size() != 17) return 0;
	uint64_t id = 0;
	for (char c : text) {
		if (c < '0' || c > '9') return 0;
		id = id * 10 + (c - '0');
	}
	return SteamAccount(id) ? id : 0;
}

ClanRole Clan::Role(uint64_t id) const
{
	if (!id) return ClanRole::None;
	if (id == leader) return ClanRole::Leader;
	if (std::find(members.begin(), members.end(), id) != members.end()) return ClanRole::Member;
	if (std::find(academy.begin(), academy.end(), id) != academy.end()) return ClanRole::Academy;
	return ClanRole::None;
}

const Clan *ClanRoster::Find(uint64_t id) const
{
	if (!id) return nullptr;
	for (const Clan &c : clans) {
		if (c.Role(id) != ClanRole::None) return &c;
	}
	return nullptr;
}

ClanResult ClanRoster::SetTag(uint64_t actor, const std::string &tag)
{
	if (!SteamAccount(actor)) return ClanResult::InvalidId;
	const std::wstring wide = tag.size() <= 4 * kMaxTagLength ? winpath::Widen(tag, CP_UTF8) : std::wstring();
	if (!VisibleTag(wide)) return ClanResult::InvalidTag;
	Clan *own = nullptr;
	for (Clan &c : clans) {
		if (c.leader == actor) own = &c;
		else if (c.Role(actor) != ClanRole::None) return ClanResult::NotLeader;
		else {
			const std::wstring other = winpath::Widen(c.tag, CP_UTF8);
			if (SameTag(wide, other) || SameTag(wide, L"ℭ." + other) || SameTag(L"ℭ." + wide, other)) return ClanResult::TagTaken;
		}
	}
	if (own) own->tag = tag;
	else clans.push_back({actor, tag});
	return ClanResult::Ok;
}

ClanResult ClanRoster::SetRole(uint64_t actor, uint64_t target, ClanRole role)
{
	if (!SteamAccount(actor) || !SteamAccount(target)) return ClanResult::InvalidId;
	auto leader = std::find_if(clans.begin(), clans.end(), [actor](const Clan &c) { return c.leader == actor; });
	if (leader == clans.end() || actor == target) return ClanResult::NotLeader;
	if (role != ClanRole::Member && role != ClanRole::Academy && role != ClanRole::None) return ClanResult::NotLeader;
	const Clan *current = Find(target);
	if (current && current != &*leader) return ClanResult::AlreadyInClan;
	if (!current && role == ClanRole::None) return ClanResult::NotMember;
	if (leader->Role(target) == role) return ClanResult::Ok;
	auto &members = leader->members;
	auto &academy = leader->academy;
	members.erase(std::remove(members.begin(), members.end(), target), members.end());
	academy.erase(std::remove(academy.begin(), academy.end(), target), academy.end());
	if (role == ClanRole::Member) members.push_back(target);
	if (role == ClanRole::Academy) academy.push_back(target);
	return ClanResult::Ok;
}

std::string ClanRoster::DisplayName(uint64_t id, const std::string &name) const
{
	const Clan *c = Find(id);
	return c ? ClanLabel(c->tag, c->Role(id), name) : name;
}

std::string ClanLabel(const std::string &tag, ClanRole role, const std::string &name)
{
	if (role == ClanRole::None || tag.empty() || name.empty()) return name;
	const std::string junior = kAcademy + tag;
	const std::string &prefix = role == ClanRole::Academy ? junior : tag;
	// A Steam nickname can already carry the tag, including the marker of a previous academy member.
	size_t start = 0;
	if (name.compare(0, junior.size(), junior) == 0) start = junior.size();
	else if (name.compare(0, tag.size(), tag) == 0 &&
		(name.size() == tag.size() || name[tag.size()] == ' ' || tag.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789") != std::string::npos))
		start = tag.size();
	if (start) start = name.find_first_not_of(' ', start);
	return start == std::string::npos ? prefix : prefix + " " + name.substr(start);
}

Json ClanRoster::ToJson() const
{
	Json list = Json::MakeArray();
	for (const Clan &c : clans) {
		Json item = Json::MakeObject();
		item.Set("leader", Json::MakeString(std::to_string(c.leader)));
		item.Set("tag", Json::MakeString(c.tag));
		item.Set("members", AccountList(c.members));
		item.Set("academy", AccountList(c.academy));
		list.arr.push_back(std::move(item));
	}
	Json root = Json::MakeObject();
	root.Set("version", Json::MakeNumber(1));
	root.Set("clans", list);
	return root;
}

bool ClanRoster::FromJson(const Json &value)
{
	if (value.type != Json::Object || value.obj.size() != 2 || value.GetNumber("version") != 1) return false;
	const Json *list = value.Get("clans");
	if (!list || list->type != Json::Array) return false;
	ClanRoster next;
	std::set<uint64_t> seen;
	for (const Json &item : list->arr) {
		if (item.type != Json::Object || item.obj.size() != 4) return false;
		const Json *leader = item.Get("leader"), *tag = item.Get("tag");
		if (!leader || leader->type != Json::String || !tag || tag->type != Json::String) return false;
		const uint64_t id = ClanParseSteamId(leader->str);
		if (!seen.insert(id).second || next.SetTag(id, tag->str) != ClanResult::Ok) return false;
		Clan &c = next.clans.back();
		if (!ReadAccounts(item.Get("members"), c.members, seen) || !ReadAccounts(item.Get("academy"), c.academy, seen)) return false;
	}
	clans.swap(next.clans);
	return true;
}
