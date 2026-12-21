// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 THIONG
// Part of Imperivm Resurrected. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

#include "core/json.h"

enum class ClanRole { None, Leader, Member, Academy };
enum class ClanResult { Ok, InvalidId, InvalidTag, TagTaken, NotLeader, AlreadyInClan, NotMember };

struct Clan {
	uint64_t leader = 0;
	std::string tag;
	std::vector<uint64_t> members, academy;

	ClanRole Role(uint64_t id) const;
};

struct ClanRoster {
	std::vector<Clan> clans;

	const Clan *Find(uint64_t id) const;
	ClanResult SetTag(uint64_t actor, const std::string &tag);
	ClanResult SetRole(uint64_t actor, uint64_t target, ClanRole role);
	std::string DisplayName(uint64_t id, const std::string &name) const;
	Json ToJson() const;
	bool FromJson(const Json &value);
};

uint64_t ClanParseSteamId(const std::string &text);
bool ClanTagValid(const std::string &tag);
std::string ClanLabel(const std::string &tag, ClanRole role, const std::string &name);
