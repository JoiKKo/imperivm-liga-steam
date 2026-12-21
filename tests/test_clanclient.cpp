// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Imperivm Resurrected contributors
// Part of Imperivm Resurrected. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#define NOMINMAX
#include "check.h"

#include <cstdint>
#include <string>

#include "core/winpath.h"
#include "net/steamnet.h"
#include "net/steamclans.h"
#include "net/warlocal.h"

namespace {
constexpr uint64_t kMe = 76561198000000001ULL, kOther = kMe + 1;
uint64_t current = kMe;
}

uint64_t SteamOwnId() { return current; }
bool steamclans::Enabled() { return false; }
bool steamclans::Read(uint64_t, std::vector<steamclans::Row> &) { return false; }
bool steamclans::Write(const steamclans::Row &) { return false; }
bool LocalWarSnapshot(const std::string &, uint64_t, const Json &, ClanRoster &) { return false; }
WarDelivery LocalWarSend(const std::string &, uint64_t, const ClanRoster &, bool, const Json &) { return WarDelivery::Sent; }
ClanResponse LocalWarHistory(const std::string &, const ClanQuery &) { return {}; }

int main()
{
	const std::string mod = winpath::GameDir() + "\\imperivm-resurrected";
	const std::string base = mod + "\\Clans";
	const std::string mine = base + "\\" + std::to_string(kMe), other = base + "\\" + std::to_string(kOther);
	// Never reuse a player's folder when the test was run from a game installation.
	if (GetFileAttributesA((winpath::GameDir() + "\\gbr.exe").c_str()) != INVALID_FILE_ATTRIBUTES ||
		GetFileAttributesA(base.c_str()) != INVALID_FILE_ATTRIBUTES) return 1;
	const bool created = CreateDirectoryA(mod.c_str(), nullptr) != FALSE;
	ClanQuery tag{ClanOp::Tag, kMe};
	tag.tag = "Roma";
	CHECK(!ClanFetch({ClanOp::Directory, kOther}).error.empty());
	CHECK(ClanFetch({ClanOp::Directory, kMe}).directory.clans.empty());
	CHECK(ClanFetch(tag).directory.mine.leader == kMe);
	ClanQuery edit{ClanOp::Role, kMe, kOther};
	edit.role = ClanRole::Academy;
	CHECK(ClanFetch(edit).directory.mine.Role(kOther) == ClanRole::Academy);
	ClanQuery names{ClanOp::Labels, kMe};
	names.ids = {kMe, kOther};
	const auto labels = ClanFetch(names);
	CHECK(labels.names.size() == 2 && labels.names.at(kOther).academy);
	ClanQuery war{ClanOp::War, kMe};
	war.ids = {kOther};
	CHECK(!ClanFetch(war).error.empty());
	war.ids = {kMe};
	CHECK(!ClanFetch(war).ticket.empty());
	CHECK(!ClanFetch({ClanOp::History, kMe, kOther}).error.empty());

	current = kOther;
	CHECK(ClanFetch({ClanOp::Directory, kOther}).directory.clans.empty());
	CHECK(!ClanFetch(edit).error.empty());
	CHECK(ClanSendWar(kMe, false, {}) == WarDelivery::Retry);
	tag.actor = kOther;
	tag.tag = "GA";
	CHECK(ClanFetch(tag).directory.mine.tag == "GA");
	current = kMe;
	CHECK(ClanFetch({ClanOp::Directory, kMe}).directory.mine.tag == "Roma");
	edit.role = ClanRole::None;
	CHECK(ClanFetch(edit).directory.mine.Role(kOther) == ClanRole::None);
	const std::string file = mine + "\\roster.json";
	test::WriteFile(file, "{broken");
	tag.actor = kMe;
	CHECK(!ClanFetch(tag).error.empty());
	CHECK_EQ(test::ReadFile(file), "{broken");
	for (const auto &folder : {mine, other}) {
		CHECK(DeleteFileA((folder + "\\roster.json").c_str()));
		CHECK(RemoveDirectoryA(folder.c_str()));
	}
	CHECK(RemoveDirectoryA(base.c_str()));
	if (created) RemoveDirectoryA(mod.c_str());
	return test::Summary("clanclient");
}
