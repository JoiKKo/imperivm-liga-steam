// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 THIONG
// Part of Imperivm Liga Steam. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#include "check.h"

#include <cstdint>
#include <set>
#include <string>

#include "core/clandirectory.h"

namespace {

constexpr uint64_t kLeader = 76561198000000001ULL, kPlayer = kLeader + 1, kJunior = kLeader + 2, kRival = kLeader + 3, kOther = kLeader + 4;
constexpr char kTag[] = "ж∑ΩŦж";

Json Id(uint64_t id)
{
	return Json::MakeString(std::to_string(id));
}

Json Summary(uint64_t id, const std::string &tag, int members = 0, int academy = 0)
{
	Json item;
	item.Set("leader", Id(id));
	item.Set("tag", Json::MakeString(tag));
	item.Set("members", Json::MakeNumber(members));
	item.Set("academy", Json::MakeNumber(academy));
	return item;
}

Json Directory()
{
	ClanRoster roster{{{kLeader, kTag, {kPlayer}, {kJunior}}}};
	Json root;
	root.Set("version", Json::MakeNumber(1));
	root.Set("clans", Json::MakeArray()).arr = {Summary(kRival, "SPQR", 4, 3), Summary(kLeader, kTag, 1, 1)};
	root.Set("mine", roster.ToJson().Get("clans")->arr.front());
	return root;
}

void ReadDirectory()
{
	ClanDirectory d;
	const Json root = Directory();
	for (uint64_t id : {kLeader, kPlayer, kJunior}) {
		CHECK(d.Read(root, id));
		CHECK_EQ(d.clans.size(), 2u);
		CHECK_EQ(d.clans[0].tag, "SPQR");
		CHECK_EQ(d.clans[0].members, 4);
		CHECK_EQ(d.clans[1].tag, kTag);
		CHECK_EQ(d.clans[1].academy, 1);
		CHECK_EQ(d.mine.leader, kLeader);
		CHECK(d.mine.Role(kJunior) == ClanRole::Academy);
		CHECK(d.PublicRoster(kLeader) == &d.mine);
		CHECK(!d.PublicRoster(kRival));
		CHECK(!d.PublicRoster(kPlayer));
	}
	CHECK(!d.Read(root, kOther));
	CHECK(!d.Read(root, kRival));
	Json outside = root;
	outside.Set("mine", Json());
	CHECK(!d.Read(outside, 0));
	CHECK(!d.Read(outside, 123));
	CHECK(!d.Read(outside, kLeader));
	CHECK(d.Read(outside, kOther));
	CHECK_EQ(d.mine.leader, 0ULL);
	CHECK(d.mine.members.empty());
	CHECK(!d.PublicRoster(kLeader));
	CHECK(!d.PublicRoster(0));
	outside.Set("clans", Json::MakeArray());
	CHECK(d.Read(outside, kOther));
	CHECK(d.clans.empty());
}

void InvalidDirectory()
{
	const Json root = Directory();
	ClanDirectory d;
	CHECK(d.Read(root, kPlayer));
	auto reject = [&](const Json &bad) {
		CHECK(!d.Read(bad, kPlayer));
		CHECK_EQ(d.clans.size(), 2u);
		CHECK_EQ(d.mine.tag, kTag);
	};
	Json bad = root;
	bad.Set("version", Json::MakeString("1"));
	reject(bad);
	bad = root;
	bad.Set("unexpected", Json());
	reject(bad);
	bad = root;
	bad.Set("clans", Json::MakeObject());
	reject(bad);
	bad = root;
	bad.Set("mine", Json::MakeArray());
	reject(bad);
	auto change = [&](size_t index, const char *key, const Json &value) {
		Json entries = *root.Get("clans");
		entries.arr[index].Set(key, value);
		Json edited = root;
		edited.Set("clans", entries);
		reject(edited);
	};
	change(0, "leader", Id(kLeader));
	change(0, "leader", Id(kPlayer));
	change(0, "leader", Id(kJunior));
	change(0, "leader", Id(0));
	change(0, "leader", Json::MakeNumber(static_cast<double>(kRival)));
	change(0, "tag", Json::MakeNumber(1));
	for (const char *tag : {"", " ", "A B", "\xff", "Ж∑ΩŦЖ", "ℭ.ж∑ΩŦж"}) change(0, "tag", Json::MakeString(tag));
	change(0, "members", Json::MakeBool(true));
	change(0, "members", Json::MakeNumber(-1));
	change(0, "members", Json::MakeNumber(2.5));
	change(0, "academy", Json::MakeNumber(1e20));
	change(1, "tag", Json::MakeString("NEW"));
	change(1, "leader", Id(kOther));
	change(1, "members", Json::MakeNumber(2));
	change(1, "academy", Json::MakeNumber(0));
	auto privateList = [&](uint64_t id) {
		Json item = *root.Get("mine");
		item.Set("academy", Json::MakeArray()).arr.push_back(Id(id));
		Json edited = root;
		edited.Set("mine", item);
		reject(edited);
	};
	privateList(kPlayer);
	privateList(kLeader);
	privateList(kRival);
	privateList(0);
}

void MatchSelection()
{
	ClanDirectory d;
	CHECK(d.Read(Directory(), kPlayer));
	ClanRoster fresh{{{kLeader, kTag, {kPlayer, kJunior}, {}}, {kRival, "SPQR", {kOther}, {}}}};
	const std::set<uint64_t> selected{kLeader, kRival};
	CHECK(d.Matches(fresh, selected));
	CHECK(!d.Matches(fresh, {kLeader}));
	CHECK(!d.Matches(fresh, {kOther, kLeader}));
	fresh.clans.back().tag = "spqr";
	CHECK(!d.Matches(fresh, selected));
	fresh.clans.back() = fresh.clans.front();
	CHECK(!d.Matches(fresh, selected));
	fresh.clans.pop_back();
	CHECK(!d.Matches(fresh, selected));
	CHECK(d.Matches(fresh, {kLeader}));
	CHECK(!d.Matches({}, {}));
}

Json Label(uint64_t id, const std::string &tag, bool academy)
{
	Json item;
	item.Set("id", Id(id));
	item.Set("tag", Json::MakeString(tag));
	item.Set("academy", Json::MakeBool(academy));
	return item;
}

void Labels()
{
	const std::set<uint64_t> requested{kLeader, kPlayer, kJunior, kOther};
	Json batch;
	batch.Set("version", Json::MakeNumber(1));
	batch.Set("labels", Json::MakeArray()).arr = {Label(kJunior, kTag, true), Label(kPlayer, kTag, false)};
	ClanNames names;
	CHECK(ReadClanNames(batch, requested, names));
	CHECK_EQ(names.size(), 2u);
	CHECK_EQ(names.at(kPlayer).tag, kTag);
	CHECK(!names.at(kPlayer).academy);
	CHECK(names.at(kJunior).academy);
	auto reject = [&](const Json &entry) {
		Json bad = batch;
		bad.Set("labels", Json::MakeArray()).arr = {Label(kLeader, kTag, false), entry};
		CHECK(!ReadClanNames(bad, requested, names));
		CHECK_EQ(names.size(), 2u);
		CHECK(!names.count(kLeader));
	};
	reject(Label(kRival, "SPQR", false));
	reject(Label(kLeader, kTag, true));
	reject(Label(kPlayer, "\xed\xa0\x80", false));
	reject(Label(kPlayer, "ℭ.ж∑ΩŦж", false));
	Json bad = Label(kOther, "SPQR", false);
	bad.Set("academy", Json::MakeNumber(0));
	reject(bad);
	CHECK(!ReadClanNames(batch, {kPlayer}, names));
	batch.Set("labels", Json::MakeArray()).arr.push_back(Label(123, "SPQR", false));
	CHECK(!ReadClanNames(batch, {123}, names));
	batch.Set("labels", Json::MakeArray());
	CHECK(ReadClanNames(batch, requested, names));
	CHECK(names.empty());
	batch.Set("version", Json::MakeNumber(2));
	CHECK(!ReadClanNames(batch, requested, names));
}

void ManyClans()
{
	Json root;
	root.Set("version", Json::MakeNumber(1));
	root.Set("mine", Json());
	Json &list = root.Set("clans", Json::MakeArray());
	for (int i = 0; i < 2048; ++i) list.arr.push_back(Summary(kOther + i, "TEST" + std::to_string(i)));
	ClanDirectory directory;
	CHECK(directory.Read(root, kLeader));
	CHECK_EQ(directory.clans.size(), 2048u);
	CHECK_EQ(directory.clans.back().tag, "TEST2047");
}

}

int main()
{
	ReadDirectory();
	InvalidDirectory();
	MatchSelection();
	Labels();
	ManyClans();
	return test::Summary("clandirectory");
}
