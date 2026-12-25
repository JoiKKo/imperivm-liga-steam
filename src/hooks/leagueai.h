// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Imperivm Liga Steam contributors
// Part of Imperivm Liga Steam. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#pragma once
#include <string_view>

namespace leagueai {
// CM12 Conquest and Tempo otherwise stop a substitute AI and immediately call
// EndGame(player, true). EnvReadInt(player, key) expands the 1-based player id.
inline bool EditorKey(std::string_view key)
{
	constexpr std::string_view prefix = "/Player", suffix = "/MP_AI_Editor";
	constexpr auto tail = prefix.size() + 1 + suffix.size();
	if (key.size() <= tail || key.front() != '/' || key.substr(key.size() - suffix.size()) != suffix) return false;
	const auto pos = key.size() - tail;
	const char seat = key[pos + prefix.size()];
	return seat >= '1' && seat <= '8' && key.substr(pos, prefix.size()) == prefix;
}
}
