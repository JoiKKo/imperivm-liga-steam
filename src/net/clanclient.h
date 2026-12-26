// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 THIONG
// Part of Imperivm Liga Steam. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#pragma once
#include <cstdint>
#include <set>
#include <string>

#include "core/clandirectory.h"
#include "core/warhistory.h"

enum class ClanOp { Directory, Tag, Role, War, Labels, History, Screenshot, Replay, Accept, Leave };

struct ClanQuery {
	ClanOp op = ClanOp::Directory;
	uint64_t actor = 0, target = 0;
	std::string tag;
	ClanRole role = ClanRole::None;
	std::set<uint64_t> ids;
	bool academy = false;
	int64_t before = 0;
	int64_t game = 0;
	WarFile file;
	int crest = -1;
};

struct ClanResponse {
	ClanDirectory directory;
	ClanRoster war;
	ClanNames names;
	WarHistory history;
	std::string ticket;
	std::string savedFile;
	std::string error;
};

// Disk and Steam waits are confined to workers. The account selects the private local archive.
ClanResponse ClanFetch(const ClanQuery &query);

enum class WarDelivery { Sent, Retry, Rejected };
WarDelivery ClanSendWar(uint64_t actor, bool start, const Json &body);
