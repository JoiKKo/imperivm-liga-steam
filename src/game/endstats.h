// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 THIONG
// Part of Imperivm Liga Steam. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#pragma once

#include <algorithm>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "game/gamestats.h"

struct BattleImage;

namespace endstats {

enum class Result { Unknown, Victory, Defeat };

inline Result Outcome(int state)
{
	if (state == 3) return Result::Victory;
	if (state == 2) return Result::Defeat;
	return Result::Unknown;
}

inline Result LocalResult(const std::vector<StatsLivePlayer> &players, bool watching)
{
	if (watching) return Result::Unknown;
	for (const auto &p : players) {
		if (p.playable && p.info.local) return Outcome(p.state);
	}
	return Result::Unknown;
}

struct Row {
	StatsPlayerInfo player;
	Result result = Result::Unknown;
	StatSample sample;
	std::string civilization;
	std::string mostUsedUnit;
	unsigned mostUsedCount = 0;
	std::shared_ptr<const BattleImage> portrait;
	int settlements = -1;
	bool recorded = false, mvp = false;
};

struct Summary {
	uint32_t clockMs = 0;
	std::string title;
	std::vector<Row> rows;

	void GroupTeams()
	{
		std::stable_sort(rows.begin(), rows.end(), [](const Row &a, const Row &b) { return a.player.team < b.player.team; });
	}

	bool TeamBreak(size_t i) const
	{
		return i > 0 && i < rows.size() && rows[i - 1].player.team != rows[i].player.team;
	}
};

// The bonus only ranks the end screen. It does not change the score in the game or on Steam.
inline void MarkMvp(std::vector<Row> &rows)
{
	auto points = [](const Row &r) {
		return r.recorded ? static_cast<int64_t>(r.sample.values[kStatScore]) * (r.result == Result::Victory ? 5 : 4) : 0;
	};
	int64_t best = 0;
	bool finished = false;
	for (const auto &r : rows) {
		if (r.result == Result::Victory) finished = true;
		if (points(r) > best) best = points(r);
	}
	for (auto &r : rows) r.mvp = finished && best > 0 && points(r) == best;
}

inline std::string Ratio(int kills, int losses)
{
	if (losses <= 0) return kills > 0 ? "∞" : "—";
	const int64_t hundredths = (static_cast<int64_t>(kills) * 100 + losses / 2) / losses;
	return std::to_string(hundredths / 100) + "." + (hundredths % 100 < 10 ? "0" : "") + std::to_string(hundredths % 100);
}

inline std::string Grouped(int value)
{
	if (value < 0) return "—";
	std::string text = std::to_string(value);
	for (int pos = static_cast<int>(text.size()) - 3; pos > 0; pos -= 3) text.insert(pos, ".");
	return text;
}

enum Column { Kills, Losses, KillRatio, Damage, Captures, Level, Gold, Food };

inline double Value(const Row &r, Column col)
{
	if (col == Captures) return r.settlements;
	if (!r.recorded) return -1;
	const auto &s = r.sample.values;
	switch (col) {
	case Kills: return s[kStatKilled];
	case Losses: return s[kStatLost];
	case KillRatio:
		if (!s[kStatLost]) return s[kStatKilled] > 0 ? 1e10 : -1;
		return static_cast<double>(s[kStatKilled]) / s[kStatLost];
	case Damage: return s[kStatDamageDealt];
	case Level: return s[kStatLevelMax];
	case Gold: return s[kStatGoldSpent];
	case Food: return s[kStatFoodSpent];
	default: return -1;
	}
}

inline bool Leads(const std::vector<Row> &rows, const Row &row, Column col)
{
	const double value = Value(row, col);
	if (value < 0) return false;
	bool better = false;
	for (const Row &other : rows) {
		const double rival = Value(other, col);
		if (rival < 0 || rival == value) continue;
		if (rival > value) return false;
		better = true;
	}
	return better;
}

}
