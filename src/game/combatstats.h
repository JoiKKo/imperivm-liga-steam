// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 THIONG
// Part of Imperivm Liga Steam. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#pragma once
#include <cstdio>
#include <string>

#include "game/gamelayout.h"

namespace combatstats {

enum class Mode { Unknown, Competitive, Other };

inline Mode Classify(std::string key)
{
	for (char &c : key) if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
	if (key.find_first_not_of(" 0123456789") == std::string::npos || key.find("invalid") != std::string::npos) return Mode::Unknown;
	return key.find("competitive") != std::string::npos ? Mode::Competitive : Mode::Other;
}

// IRResumen 63 addresses the script player by CVXPlayer id + 1, even if the table has been sorted by team.
template <class Read> bool ReadPair(const char *root, unsigned size, int id, Read read, int &kills, int &deaths)
{
	if (!root || !size || size > 200 || id < 0 || id >= layout::kPlayerCount) return false;
	for (unsigned i = 0; i < size; i++) if (static_cast<unsigned char>(root[i]) < 32) return false;
	char key[256];
	const auto get = [&](const char *name) {
		const int len = std::snprintf(key, sizeof(key), "/%.*s/Player%d/%s", static_cast<int>(size), root, id + 1, name);
		return len > 0 && len < static_cast<int>(sizeof(key)) ? read(key) : -1;
	};
	const int killed = get("EEE_TotUnitsKilled");
	const int lost = get("EEE_TotUnitsDeath");
	// EnvReadInt also returns zero for missing keys. IRResumen keeps both native totals on 0/0.
	if (killed < 0 || lost < 0 || (!killed && !lost)) return false;
	kills = killed;
	deaths = lost;
	return true;
}

}
