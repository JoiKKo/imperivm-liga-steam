// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 THIONG
// Part of Imperivm Resurrected. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#pragma once
#include <cstddef>
#include <cstdint>
#include <memory>
#include <set>
#include <string>
#include <vector>

#include "core/clanroster.h"

// A snapshot for one room. Only the host has the list of admitted accounts.
struct WarClans {
	static constexpr size_t kMaxClans = 8;

	bool Configure(const ClanRoster &roster, uint64_t host, const std::set<uint64_t> &leaders, bool academy);
	bool Allows(uint64_t id) const;
	bool HasLeaders(const std::set<uint64_t> &players) const;
	std::string Mode() const;

private:
	std::shared_ptr<const std::set<uint64_t>> allowed;
	std::set<uint64_t> required;
	std::string mode;
};

bool IsWarClans(const std::string &mode);
std::vector<std::string> WarClanList(const std::string &mode);
std::string WarClansTags(const std::string &mode);
bool WarClansAcademy(const std::string &mode);
