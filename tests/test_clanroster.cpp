// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 THIONG
// Part of Imperivm Resurrected. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#include "check.h"

#include <cstdint>
#include <string>
#include <vector>

#include "core/clanroster.h"

namespace {

constexpr uint64_t kLeader = 76561198000000001ULL, kMember = kLeader + 1, kJunior = kLeader + 2, kOther = kLeader + 3;
constexpr char kTag[] = "ж∑ΩŦж";

void AccountIds()
{
	CHECK_EQ(ClanParseSteamId("76561197960265729"), 76561197960265729ULL);
	CHECK_EQ(ClanParseSteamId("76561202255233023"), 76561202255233023ULL);
	for (const char *s : {"", "0", "76561197960265728", "76561202255233024", "7656119800000000X", "-7656119800000001", " 76561198000000001",
			 "76561198000000001 ", "076561198000000001", "18446744073709551616", "76561198000000001abc"}) {
		CHECK_EQ(ClanParseSteamId(s), 0ULL);
	}
	ClanRoster r;
	CHECK(r.SetTag(0, kTag) == ClanResult::InvalidId);
	CHECK(r.SetTag(kLeader, kTag) == ClanResult::Ok);
	CHECK(r.SetRole(kLeader, 123, ClanRole::Academy) == ClanResult::InvalidId);
	CHECK(r.SetRole(0, kMember, ClanRole::Member) == ClanResult::InvalidId);
	CHECK(!r.Find(kMember));
}

void Tags()
{
	ClanRoster r;
	const std::vector<std::string> bad = {"", "12345678901", "ж∑ΩŦжж∑ΩŦж!", " a", "a b", "a\tb", "a\nb", std::string("A\0B", 3), "\xff",
		"\xc0\xaf", "\xed\xa0\x80", "\u00a0", "a\u200b", "\u202e", "\u2066", "\u3164", "\u2800", "\ufeff", "\u0301", "\ufe0f", "\U000e0001"};
	for (const auto &s : bad) CHECK(r.SetTag(kLeader, s) == ClanResult::InvalidTag);
	CHECK(r.clans.empty());
	CHECK(r.SetTag(kLeader, "A") == ClanResult::Ok);
	CHECK(r.SetTag(kLeader, "ж∑ΩŦжж∑ΩŦж") == ClanResult::Ok);
	CHECK(r.SetTag(kLeader, "123456789\U0001d56c") == ClanResult::Ok);
	CHECK(r.SetTag(kLeader, "ROM") == ClanResult::Ok);
	CHECK(r.SetTag(kOther, "Rom") == ClanResult::TagTaken);
	CHECK(r.SetTag(kOther, "ℭ.ROM") == ClanResult::TagTaken);
	CHECK(r.SetTag(kOther, "SPQR") == ClanResult::Ok);
	CHECK(r.SetTag(kLeader, "SPQR") == ClanResult::TagTaken);
	CHECK(r.clans.size() == 2);
	CHECK_EQ(r.DisplayName(kLeader, "Ana"), "ROM Ana");
	CHECK_EQ(r.DisplayName(kLeader, "ROMANO"), "ROM ROMANO");
	CHECK_EQ(ClanLabel("A", ClanRole::Member, "Ana"), "A Ana");
}

void AccountsAndPermissions()
{
	ClanRoster r;
	CHECK(r.SetTag(kLeader, kTag) == ClanResult::Ok);
	CHECK(r.SetRole(kLeader, kMember, ClanRole::Member) == ClanResult::Ok);
	CHECK(r.SetRole(kLeader, kJunior, ClanRole::Academy) == ClanResult::Ok);
	CHECK(r.SetRole(kLeader, kJunior, ClanRole::Academy) == ClanResult::Ok);
	CHECK(r.clans.front().academy.size() == 1);
	CHECK(r.clans.front().Role(kLeader) == ClanRole::Leader);
	CHECK(r.clans.front().Role(kMember) == ClanRole::Member);
	CHECK(r.clans.front().Role(kJunior) == ClanRole::Academy);
	CHECK(r.clans.front().Role(kOther) == ClanRole::None);
	CHECK_EQ(r.DisplayName(kLeader, "Ana"), "ж∑ΩŦж Ana");
	CHECK_EQ(r.DisplayName(kMember, "Ana"), "ж∑ΩŦж Ana");
	CHECK_EQ(r.DisplayName(kJunior, "Ana"), "ℭ.ж∑ΩŦж Ana");
	CHECK_EQ(r.DisplayName(kJunior, "Gaia"), "ℭ.ж∑ΩŦж Gaia");
	CHECK_EQ(r.DisplayName(kOther, "Ana"), "Ana");
	CHECK_EQ(r.DisplayName(0, "Ana"), "Ana");
	CHECK_EQ(r.DisplayName(kLeader, ""), "");
	CHECK_EQ(r.DisplayName(kLeader, "ж∑ΩŦж Ana"), "ж∑ΩŦж Ana");
	CHECK_EQ(r.DisplayName(kJunior, "ж∑ΩŦжAna"), "ℭ.ж∑ΩŦж Ana");
	CHECK_EQ(r.DisplayName(kJunior, "ℭ.ж∑ΩŦж Ana"), "ℭ.ж∑ΩŦж Ana");

	CHECK(r.SetTag(kMember, "SPQR") == ClanResult::NotLeader);
	CHECK(r.SetRole(kMember, kJunior, ClanRole::None) == ClanResult::NotLeader);
	CHECK(r.SetRole(kJunior, kOther, ClanRole::Member) == ClanResult::NotLeader);
	CHECK(r.SetRole(kLeader, kLeader, ClanRole::None) == ClanResult::NotLeader);
	CHECK(r.SetRole(kLeader, kMember, ClanRole::Leader) == ClanResult::NotLeader);
	CHECK(r.SetRole(kLeader, kOther, ClanRole::None) == ClanResult::NotMember);
	CHECK(r.SetTag(kOther, "SPQR") == ClanResult::Ok);
	CHECK(r.SetRole(kOther, kJunior, ClanRole::Member) == ClanResult::AlreadyInClan);
	CHECK(r.SetRole(kLeader, kOther, ClanRole::Academy) == ClanResult::AlreadyInClan);
	CHECK(r.SetRole(kOther, kMember, ClanRole::None) == ClanResult::AlreadyInClan);
	CHECK(r.SetRole(kLeader, kJunior, ClanRole::Member) == ClanResult::Ok);
	CHECK(r.clans.front().academy.empty());
	CHECK_EQ(r.DisplayName(kJunior, "ℭ.ж∑ΩŦж Ana"), "ж∑ΩŦж Ana");
	CHECK(r.SetRole(kLeader, kMember, ClanRole::Academy) == ClanResult::Ok);
	CHECK(r.SetTag(kLeader, "GA") == ClanResult::Ok);
	CHECK_EQ(r.DisplayName(kMember, "Ana"), "ℭ.GA Ana");
	CHECK(r.SetRole(kLeader, kMember, ClanRole::None) == ClanResult::Ok);
	CHECK(!r.Find(kMember));
	CHECK(r.SetRole(kOther, kMember, ClanRole::Member) == ClanResult::Ok);
	CHECK_EQ(r.DisplayName(kMember, "Ana"), "SPQR Ana");
}

void Persistence()
{
	ClanRoster r, copy;
	CHECK(r.SetTag(kLeader, kTag) == ClanResult::Ok);
	CHECK(r.SetRole(kLeader, kMember, ClanRole::Member) == ClanResult::Ok);
	CHECK(r.SetRole(kLeader, kJunior, ClanRole::Academy) == ClanResult::Ok);
	CHECK(r.SetTag(kOther, "ROM") == ClanResult::Ok);
	const std::string original = r.ToJson().Dump();
	Json decoded;
	CHECK(Json::Parse(original, decoded));
	CHECK(copy.FromJson(decoded));
	CHECK_EQ(copy.ToJson().Dump(), original);
	CHECK_EQ(copy.DisplayName(kJunior, "Ana"), "ℭ.ж∑ΩŦж Ana");

	auto reject = [&](const Json &bad) {
		CHECK(!copy.FromJson(bad));
		CHECK_EQ(copy.ToJson().Dump(), original);
	};
	Json bad = r.ToJson();
	bad.Set("version", Json::MakeNumber(2));
	reject(bad);
	bad = r.ToJson();
	bad.Set("clans", Json::MakeString(""));
	reject(bad);
	auto replace = [&](const char *key, const Json &value) {
		Json root = r.ToJson();
		Json list = *root.Get("clans");
		list.arr.front().Set(key, value);
		root.Set("clans", list);
		reject(root);
	};
	replace("leader", Json::MakeNumber(static_cast<double>(kLeader)));
	replace("leader", Json::MakeString(std::to_string(kOther)));
	replace("tag", Json::MakeString("ROM"));
	replace("tag", Json::MakeString("bad tag"));
	replace("academy", Json::MakeString(std::to_string(kJunior)));
	Json list = Json::MakeArray();
	list.arr.push_back(Json::MakeString(std::to_string(kJunior)));
	replace("members", list);
	list.arr.push_back(list.arr.front());
	replace("academy", list);
	CHECK(copy.FromJson(ClanRoster().ToJson()));
	CHECK(copy.clans.empty());
}

}

int main()
{
	AccountIds();
	Tags();
	AccountsAndPermissions();
	Persistence();
	return test::Summary("clanroster");
}
