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
	StatsHealth health;
	int mvpHundredths = -1;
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
	std::string heroName;
	int heroLevel = 0;
	std::shared_ptr<const BattleImage> heroPortrait;

	// Keep all MVP badges on a tie, but show one player on the card. The tie-break must not depend on the local team.
	const Row *Featured() const
	{
		const Row *best = nullptr, *local = nullptr;
		for (const Row &r : rows) {
			if (r.player.local) local = &r;
			if (!r.mvp) continue;
			const int damage = r.sample.values[kStatDamageDealt];
			if (!best || damage > best->sample.values[kStatDamageDealt] ||
				(damage == best->sample.values[kStatDamageDealt] && r.player.index < best->player.index)) best = &r;
		}
		return best ? best : local;
	}

	void GroupTeams()
	{
		std::stable_sort(rows.begin(), rows.end(), [](const Row &a, const Row &b) { return a.player.team < b.player.team; });
	}

	bool TeamBreak(size_t i) const
	{
		return i > 0 && i < rows.size() && rows[i - 1].player.team != rows[i].player.team;
	}
};

inline std::string MvpNumber(const Row &r)
{
	return r.mvpHundredths < 0 ? "—" : std::to_string((r.mvpHundredths + 50) / 100);
}

// IRResumen 63 compares hundredths, then adjusted damage. Only the portrait rounds to whole points.
inline void MarkMvp(std::vector<Row> &rows)
{
	struct Entry {
		Row &row;
		double damage, kills, killedHealth, captures, losses, lostHealth;
	};
	bool hasNonWinner = false;
	for (auto &r : rows) {
		r.mvp = false;
		r.mvpHundredths = -1;
		if (r.recorded && r.result != Result::Victory) hasNonWinner = true;
	}
	std::vector<Entry> entries;
	entries.reserve(rows.size());
	for (auto &r : rows) {
		if (!r.recorded) continue;
		const auto &s = r.sample.values;
		// If a load lost the capture history, guessing zero would also change everyone else's score.
		if (r.settlements < 0 || r.health.killed < 0 || r.health.lost < 0 ||
			s[kStatDamageDealt] < 0 || s[kStatKilled] < 0 || s[kStatLost] < 0) return;
		const double f = hasNonWinner && r.result == Result::Victory ? 1.25 : 1.0;
		entries.push_back({r, s[kStatDamageDealt] * f, s[kStatKilled] * f, r.health.killed * f,
			r.settlements * f, s[kStatLost] / f, r.health.lost / f});
	}
	if (entries.size() < 2) {
		if (rows.size() == 1 && rows.front().recorded) rows.front().mvpHundredths = 0;
		return;
	}
	double damage = 0, kills = 0, killedHealth = 0, captures = 0;
	double losses = entries.front().losses, lostHealth = entries.front().lostHealth;
	for (const auto &e : entries) {
		damage = (std::max)(damage, e.damage);
		kills = (std::max)(kills, e.kills);
		killedHealth = (std::max)(killedHealth, e.killedHealth);
		captures = (std::max)(captures, e.captures);
		losses = (std::min)(losses, e.losses);
		lostHealth = (std::min)(lostHealth, e.lostHealth);
	}
	const auto percent = [](double value, double maximum) { return maximum > 0 ? value * 100.0 / maximum : 0.0; };
	int best = -1;
	double bestDamage = 0;
	for (auto &e : entries) {
		const double score = percent(e.damage, damage) * 0.20 + percent(e.kills, kills) * 0.10 +
			percent(e.killedHealth, killedHealth) * 0.10 + percent(e.captures, captures) * 0.30 +
			percent(losses + 10, e.losses + 10) * 0.20 + percent(lostHealth + 4000, e.lostHealth + 4000) * 0.10;
		e.row.mvpHundredths = static_cast<int>(score * 100.0 + 0.5);
		if (e.row.mvpHundredths > best || (e.row.mvpHundredths == best && e.damage > bestDamage)) {
			best = e.row.mvpHundredths;
			bestDamage = e.damage;
		}
	}
	for (auto &e : entries) e.row.mvp = e.row.mvpHundredths == best && e.damage == bestDamage;
}

inline std::string Ratio(int kills, int losses)
{
	if (losses <= 0) return kills > 0 ? "∞" : "—";
	const int64_t hundredths = (static_cast<int64_t>(kills) * 100 + losses / 2) / losses;
	return std::to_string(hundredths / 100) + "." + (hundredths % 100 < 10 ? "0" : "") + std::to_string(hundredths % 100);
}

inline std::string Grouped(int64_t value)
{
	if (value < 0) return "—";
	std::string text = std::to_string(value);
	for (int pos = static_cast<int>(text.size()) - 3; pos > 0; pos -= 3) text.insert(pos, ".");
	return text;
}

enum Column { Kills, Losses, KillRatio, Damage, Captures, Level, Gold, Food };

struct TeamTotal {
	int id = 0;
	bool local = false, won = false;
	int64_t damage = 0, captures = 0;
};

inline std::vector<TeamTotal> Teams(const Summary &summary)
{
	std::vector<TeamTotal> teams;
	for (const Row &r : summary.rows) {
		if (teams.empty() || teams.back().id != r.player.team) teams.push_back({r.player.team});
		auto &team = teams.back();
		team.local |= r.player.local;
		team.won |= r.result == Result::Victory;
		const int damage = r.sample.values[kStatDamageDealt];
		if (!r.recorded || damage < 0) team.damage = -1;
		else if (team.damage >= 0) team.damage += damage;
		if (r.settlements < 0) team.captures = -1;
		else if (team.captures >= 0) team.captures += r.settlements;
	}
	if (teams.size() == 2 && (teams.front().local || (!teams.back().local && teams.front().won))) std::swap(teams.front(), teams.back());
	return teams;
}

inline int ShareWidth(int width, int64_t left, int64_t right)
{
	if (left < 0 || right < 0 || left + right == 0) return width / 2;
	return static_cast<int>((width * left + (left + right) / 2) / (left + right));
}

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
		if (col == Losses ? rival < value : rival > value) return false;
		better = true;
	}
	return better;
}

}
