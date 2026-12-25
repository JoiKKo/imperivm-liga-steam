// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 THIONG
// Part of Imperivm Liga Steam. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#include "game/gamestats.h"

#include <windows.h>

#include <algorithm>
#include <cstddef>
#include <cstdio>
#include <ctime>

#include "addr/engine.h"
#include "addr/state.h"
#include "addr/world.h"
#include "core/log.h"
#include "game/allycolors.h"
#include "game/combatstats.h"
#include "game/enddetails.h"
#include "game/endstats.h"
#include "game/gamehook.h"
#include "game/gamelayout.h"
#include "game/heropeaks.h"
#include "game/loadcurtain.h"
#include "game/unitproduction.h"
#include "hooks/gameload.h"
#include "core/winpath.h"
#include "mods/modvars.h"

namespace {
const size_t kGameStats = 0x258, kStatsRecordSize = 0xd0;
const size_t kRecordProduced = 0x40;
const char kFileSuffix[] = ".stats";

#ifdef IMPERIVM_STEAM_LEAGUE
typedef int(__fastcall *UnitSetPlayer_t)(void *unit, void *edx, int player);
UnitSetPlayer_t g_origUnitSetPlayer = nullptr;
UnitProduction g_production[kStatMaxPlayers];
HeroPeaks g_heroes;

void ClearProduction()
{
	for (auto &player : g_production) player.Clear();
	g_heroes.Clear();
}

bool ObserveHeroes(const char *game, uint32_t clock, bool final)
{
	__try {
		const char *map = *reinterpret_cast<const char *const *>(addr::kMap);
		if (!map) return false;
		g_heroes.Observe(game, map, clock, final);
		return true;
	}
	__except (EXCEPTION_EXECUTE_HANDLER) {
		return false;
	}
}

// CVXUnit::SetPlayer increments produced only for military units that change owner, including the first owner.
// The first units can arrive before GameStatsTick ever sees the map.
int __fastcall HookUnitSetPlayer(void *unit, void *edx, int player)
{
	const char *game = *reinterpret_cast<const char *const *>(addr::kGame);
	if (!game || !unit || player < 0 || player >= kStatMaxPlayers) return g_origUnitSetPlayer(unit, edx, player);
	const char *record = game + kGameStats + (player + 1) * kStatsRecordSize;
	const unsigned before = Field<unsigned>(record, kRecordProduced);
	const char *type = Field<const char *>(unit, 0x3c);
	const int result = g_origUnitSetPlayer(unit, edx, player);
	if (game == *reinterpret_cast<const char *const *>(addr::kGame)) {
		g_production[player].Observe(game, type, before, Field<unsigned>(record, kRecordProduced));
	}
	return result;
}

// CVXScriptClass: the help uses the class id, while SetPlayer records the localized display name for the highest level.
const size_t kClassId = 4, kClassHelp = 0x6e8, kClassDisplayName = 0x8d4;

bool ReadClassText(const char *type, size_t offset, char *out, size_t capacity)
{
	__try {
		const char *name = type + offset;
		const unsigned size = layout::StringSize(name);
		const char *text = layout::StringChars(name);
		if (!text || !size || size >= capacity || size > Field<unsigned>(name, layout::kStringCapacity)) return false;
		for (unsigned i = 0; i < size; ++i) {
			if (!text[i]) return false;
			out[i] = text[i];
		}
		out[size] = 0;
		return true;
	}
	__except (EXCEPTION_EXECUTE_HANDLER) {
		return false;
	}
}

void ReadClassFacts(const char *type, std::string &name, std::string &id, std::string &help)
{
	char text[128] = {};
	if (ReadClassText(type, kClassDisplayName, text, sizeof(text))) name = text;
	if (ReadClassText(type, kClassId, text, sizeof(text))) id = text;
	// A variant can share another class's help page, even when it has its own icon.
	if (ReadClassText(type, kClassHelp, text, sizeof(text))) {
		const std::string path = text;
		const size_t slash = path.find_last_of("/\\");
		const std::string topic = slash == std::string::npos ? path : path.substr(slash + 1);
		if (topic != "**Invalid**" && topic != id) help = topic;
	}
}
#endif

// The totals function adds up into this: mask at 0, gold 1, food 2, units on the map 3, units in buildings 4, city points 5, mask again at 6.
struct Totals {
	unsigned mask;
	int gold, food, unitsOutside, unitsInside, cityPoints;
	unsigned maskAgain;
};

typedef void(__fastcall *ComputeTotals_t)(Totals *totals);

StatsHistory g_history;
StatsPlayerInfo g_info[kStatMaxPlayers];
bool g_seen[kStatMaxPlayers] = {};
char *g_game = nullptr;
uint32_t g_lastClock = 0, g_lastSample = 0;
bool g_sampled = false;
std::shared_ptr<const StatsSnapshot> g_snapshot;
bool g_dirty = true;
bool g_loadPending = false;
std::string g_loadData;
// The note of the game for the profile (MatchNote): when it started on this computer's clock, whether the local player was seen
// playing, and whether it was taken already.
int64_t g_startSec = 0;
bool g_sawPlaying = false, g_noted = false;
const size_t kNotesKept = 500;
typedef int(__cdecl *IsDemo_t)();

bool ReadClock(const char *game, uint32_t &clock)
{
	__try {
		clock = Field<uint32_t>(game, layout::kGameClock);
		return true;
	}
	__except (EXCEPTION_EXECUTE_HANDLER) {
		return false;
	}
}

bool ReadTotals(int player, Totals &totals)
{
	totals = {};
	totals.mask = totals.maskAgain = 1u << player;
	__try {
		reinterpret_cast<ComputeTotals_t>(addr::kComputePlayerTotals)(&totals);
		return true;
	}
	__except (EXCEPTION_EXECUTE_HANDLER) {
		return false;
	}
}

struct RawPlayer {
	StatsHealth health;
	bool active = false, playing = false, human = false, local = false, ally = false;
	int state = 0, control = 0;
	char name[64] = {};
	uint32_t rgb = 0;
};

bool ReadPlayer(const char *game, int index, RawPlayer &out)
{
	__try {
		const char *player = layout::PlayerAt(game, index);
		const int state = Field<int>(player, layout::kPlayerState);
		out.active = Field<int>(player, layout::kPlayerActive) != 0 || state != 0;
		if (!out.active) return true;
		out.state = state;
		out.control = Field<int>(player, layout::kPlayerControl);
		out.playing = state == layout::kStatePlaying;
		// A player that lost has no AI object any more, so the game's settings say it better.
		const char *settings = *reinterpret_cast<const char *const *>(addr::kGameSettings);
		if (settings && index < layout::kSettingsEntryCount) out.human = Field<int>(layout::SettingsEntry(settings, index), layout::kEntryType) != layout::kEntryTypeAi;
		else out.human = Field<void *>(player, layout::kPlayerAi) == nullptr;
		const char *local = layout::LocalPlayer(game);
		out.local = local == player;
		if (local && !out.local) {
			const int ours = Field<int>(local, layout::kPlayerId), theirs = Field<int>(player, layout::kPlayerId);
			// An id outside the 16 would read past the diplomacy table: that player counts as no ally.
			const bool known = ours >= 0 && ours < layout::kPlayerCount && theirs >= 0 && theirs < layout::kPlayerCount;
			const bool weAlly = known && (Field<unsigned char>(local, layout::kPlayerDiplomacy + theirs * 4) & 1) != 0;
			const bool theyAlly = known && (Field<unsigned char>(player, layout::kPlayerDiplomacy + ours * 4) & 1) != 0;
			out.ally = weAlly && theyAlly;
		}
		const char *name = layout::PlayerName(player);
		for (size_t i = 0; name && i + 1 < sizeof(out.name) && name[i]; i++) out.name[i] = name[i];
		// The player's own colour, not the ally or enemy one this PC may draw them in.
		out.rgb = Rgb555ToRgb(AllyColorsRealColor(index, Field<unsigned>(player, layout::kPlayerColor)));
		return true;
	}
	__except (EXCEPTION_EXECUTE_HANDLER) {
		return false;
	}
}

bool ReadAllied(const char *game, int a, int b)
{
	__try {
		const char *first = layout::PlayerAt(game, a), *second = layout::PlayerAt(game, b);
		const int firstId = Field<int>(first, layout::kPlayerId), secondId = Field<int>(second, layout::kPlayerId);
		if (firstId < 0 || firstId >= layout::kPlayerCount || secondId < 0 || secondId >= layout::kPlayerCount) return false;
		return (Field<unsigned char>(first, layout::kPlayerDiplomacy + secondId * 4) & 1) != 0 &&
			(Field<unsigned char>(second, layout::kPlayerDiplomacy + firstId * 4) & 1) != 0;
	}
	__except (EXCEPTION_EXECUTE_HANDLER) {
		return false;
	}
}

bool ReadRecord(const char *game, int index, StatSample &s, StatsHealth &health, int &killRatio, int &storedStrength)
{
	__try {
		const char *record = game + kGameStats + (index + 1) * kStatsRecordSize;
		const int goldSpent = Field<int>(record, 0x38), built = Field<int>(record, kRecordProduced), lost = Field<int>(record, 0x48);
		s.values[kStatGoldSpent] = goldSpent;
		s.values[kStatFoodSpent] = Field<int>(record, 0x3c);
		s.values[kStatUnitsBuilt] = built;
		s.values[kStatKilled] = Field<int>(record, 0x44);
		s.values[kStatLost] = lost;
		s.values[kStatUnitsMax] = Field<int>(record, 0x4c);
		s.values[kStatLevelMax] = Field<int>(record, 0x50);
		s.values[kStatUnitsAlive] = built > lost ? built - lost : 0;
		s.values[kStatDamageTaken] = Field<int>(record, 0xa0);
		s.values[kStatDamageDealt] = Field<int>(record, 0xa4);
		s.values[kStatGoldCaptured] = Field<int>(record, 0xac);
		s.values[kStatGoldTaxes] = Field<int>(record, 0xb0);
		s.values[kStatGoldOther] = Field<int>(record, 0xb4);
		s.values[kStatGoldTotal] = s.values[kStatGoldCaptured] + s.values[kStatGoldTaxes] + s.values[kStatGoldOther];
		s.values[kStatDevelopment] = static_cast<int>(static_cast<unsigned>(goldSpent) / 500);
		health.killed = Field<int>(record, 0xbc);
		health.lost = Field<int>(record, 0xc0);
		const unsigned killed = static_cast<unsigned>(health.killed) >> 1, died = static_cast<unsigned>(health.lost) >> 1;
		// As CPlayerStats::GetKillRatioPercent.
		killRatio = static_cast<int>((killed + 1000 + Field<int>(record, 0xa4)) * 100 / (died + 10000 + Field<int>(record, 0xa0)));
		s.values[kStatMilitary] = killRatio;
		storedStrength = Field<int>(record, 0xb8);
		return true;
	}
	__except (EXCEPTION_EXECUTE_HANDLER) {
		return false;
	}
}

// CPlayerStats +0x54: the game's std::string with the name of the unit that reached the highest level (+0x50).
const size_t kRecordBestUnit = 0x54;

bool ReadFacts(const char *game, int index, GameRecordFacts &out, char *unit, size_t unitSize)
{
	__try {
		const char *record = game + kGameStats + (index + 1) * kStatsRecordSize;
		out.killed = Field<uint32_t>(record, 0x44);
		out.lost = Field<uint32_t>(record, 0x48);
		out.armyMax = Field<uint32_t>(record, 0x4c);
		out.bestLevel = Field<uint32_t>(record, 0x50);
		out.produced = Field<uint32_t>(record, kRecordProduced);
		out.gold = Field<uint32_t>(record, 0xac) + Field<uint32_t>(record, 0xb0) + Field<uint32_t>(record, 0xb4);
		const char *s = record + kRecordBestUnit;
		const unsigned size = layout::StringSize(s);
		const char *text = layout::StringChars(s);
		size_t n = 0;
		for (; text && n + 1 < unitSize && n < size && text[n]; n++) unit[n] = text[n];
		unit[n] = 0;
		return true;
	}
	__except (EXCEPTION_EXECUTE_HANDLER) {
		return false;
	}
}

// One player's values now; false for a seat nobody plays, or a record that cannot be read.
bool ReadSample(const char *game, int index, uint32_t clock, RawPlayer &raw, StatSample &s)
{
	if (!ReadPlayer(game, index, raw) || !raw.active) return false;
	s = StatSample();
	s.ms = clock;
	s.values[kStatInGame] = raw.playing ? 1 : 0;
	int killRatio = 100, strength = 0;
	if (!ReadRecord(game, index, s, raw.health, killRatio, strength)) return false;
	// A player out of the game keeps the strength the game stored when they lost; the totals would find nothing.
	Totals totals;
	if (raw.playing && ReadTotals(index, totals)) {
		s.values[kStatGoldHeld] = totals.gold;
		s.values[kStatFoodHeld] = totals.food;
		strength = totals.cityPoints + static_cast<int>((static_cast<unsigned>(totals.food) >> 1) + totals.unitsInside + totals.unitsOutside + totals.gold) / 100;
	}
	s.values[kStatArmyStrength] = strength;
	// As CPlayerStats::CalcPowerScore.
	s.values[kStatScore] = strength * killRatio / 100 + s.values[kStatDevelopment];
	return true;
}

bool ReadCommunityCombat(const char *game, int index, int &kills, int &deaths)
{
	using EnvGetInt = long(__fastcall *)(void *, void *, const char *);
	__try {
		void *env = *reinterpret_cast<void **>(addr::kScriptEnvironment);
		if (!env) return false;
		// CVXGame's namespace for absolute EnvReadInt keys.
		const char *root = game + 0x60;
		const unsigned size = layout::StringSize(root);
		if (size > Field<unsigned>(root, layout::kStringCapacity)) return false;
		const int id = Field<int>(layout::PlayerAt(game, index), layout::kPlayerId);
		return combatstats::ReadPair(layout::StringChars(root), size, id, [env](const char *key) {
			return static_cast<int>(reinterpret_cast<EnvGetInt>(addr::kEnvGetInt)(env, nullptr, key));
		}, kills, deaths);
	}
	__except (EXCEPTION_EXECUTE_HANDLER) {
		return false;
	}
}

bool ReadCombat(const char *game, int index, combatstats::Mode mode, int &kills, int &deaths)
{
	if (mode != combatstats::Mode::Other && ReadCommunityCombat(game, index, kills, deaths)) return true;
	if (mode == combatstats::Mode::Competitive) return false;
	// Other mods may explicitly publish their own pair through the SDK.
	const std::string n = std::to_string(index + 1);
	if (!ModVarsHas("EEE_kills" + n) || !ModVarsHas("EEE_deaths" + n)) return false;
	kills = (std::max)(0, ModVarsGet("EEE_kills" + n));
	deaths = (std::max)(0, ModVarsGet("EEE_deaths" + n));
	return true;
}

void Sample(const char *game, uint32_t clock)
{
	const auto mode = combatstats::Classify(EndGameModeKey());
	bool active[kStatMaxPlayers] = {};
	for (int index = 0; index < kStatMaxPlayers; index++) {
		RawPlayer raw;
		StatSample s;
		if (!ReadPlayer(game, index, raw) || !raw.active) continue;
		active[index] = true;
		if (!ReadSample(game, index, clock, raw, s)) continue;
		if (raw.control != 3 && raw.control != 4) ReadCombat(game, index, mode, s.values[kStatKilled], s.values[kStatLost]);
		// Victory ends play too, but the history must not record it as an elimination.
		if (endstats::Outcome(raw.state) == endstats::Result::Victory) s.values[kStatInGame] = 1;
		g_history.Add(index, s);
		StatsPlayerInfo &info = g_info[index];
		info.index = index;
		info.name = raw.name;
		info.rgb = raw.rgb;
		info.human = raw.human;
		info.local = raw.local;
		info.ally = raw.ally;
		g_seen[index] = true;
	}
	bool allied[kStatMaxPlayers][kStatMaxPlayers] = {};
	for (int a = 0; a < kStatMaxPlayers; a++) {
		for (int b = a + 1; active[a] && b < kStatMaxPlayers; b++) {
			if (active[b]) allied[a][b] = ReadAllied(game, a, b);
		}
	}
	int teams[kStatMaxPlayers];
	StatsGroupTeams(active, allied, teams);
	for (int index = 0; index < kStatMaxPlayers; index++) {
		if (active[index]) g_info[index].team = teams[index];
	}
	g_lastSample = clock;
	g_sampled = true;
	g_dirty = true;
}

std::string ReadWholeFile(const std::string &path)
{
	std::string data;
	FILE *f = nullptr;
	if (fopen_s(&f, path.c_str(), "rb") != 0 || !f) return data;
	char buffer[16384];
	for (size_t got = fread(buffer, 1, sizeof(buffer), f); got; got = fread(buffer, 1, sizeof(buffer), f)) data.append(buffer, got);
	fclose(f);
	return data;
}

std::string DiskPath(const std::string &gamePath)
{
	std::string file = winpath::GameDir() + "\\" + gamePath;
	for (char &c : file) {
		if (c == '/') c = '\\';
	}
	return file;
}

std::string NotesPath()
{
	return winpath::GameDir() + "\\imperivm-liga-steam\\stats\\games.txt";
}

std::vector<MatchNote> ReadNotes()
{
	std::vector<MatchNote> out;
	const std::string text = ReadWholeFile(NotesPath());
	for (size_t a = 0; a < text.size();) {
		size_t b = text.find('\n', a);
		if (b == std::string::npos) b = text.size();
		MatchNote n;
		if (MatchNoteParse(text.substr(a, b - a), n)) out.push_back(n);
		a = b + 1;
	}
	return out;
}

// The local player's state, and once it has won or lost its seat and the gold it spent. False when it cannot be read.
bool ReadLocalEnd(const char *game, int &state, int &index, int &goldSpent)
{
	__try {
		const char *local = layout::LocalPlayer(game);
		if (!local) return false;
		state = Field<int>(local, layout::kPlayerState);
		if (state != 2 && state != 3) return true;
		index = -1;
		for (int i = 0; i < layout::kPlayerCount && i < kStatMaxPlayers; i++) {
			if (layout::PlayerAt(game, i) == local) index = i;
		}
		if (index < 0) return false;
		goldSpent = Field<int>(game + kGameStats + (index + 1) * kStatsRecordSize, 0x38);
		return true;
	}
	__except (EXCEPTION_EXECUTE_HANDLER) {
		return false;
	}
}

void WriteNote(const MatchNote &note)
{
	std::vector<MatchNote> notes = ReadNotes();
	notes.push_back(note);
	if (notes.size() > kNotesKept) notes.erase(notes.begin(), notes.end() - kNotesKept);
	const std::string path = NotesPath();
	CreateDirectoryA(path.substr(0, path.find_last_of('\\')).c_str(), nullptr);
	FILE *f = nullptr;
	if (fopen_s(&f, path.c_str(), "wb") != 0 || !f) {
		LogW("profile", "could not note the game in %s", path.c_str());
		return;
	}
	for (const MatchNote &n : notes) fprintf(f, "%s\n", MatchNoteLine(n).c_str());
	fclose(f);
}

// The first time the local player has won or lost, keep what the game omits from the profile.
void NoteEnd(const char *game)
{
	if (g_noted) return;
	int state = 0, index = -1, goldSpent = 0;
	if (!ReadLocalEnd(game, state, index, goldSpent)) return;
	if (state == layout::kStatePlaying) {
		g_sawPlaying = true;
		return;
	}
	if (!g_sawPlaying || index < 0) return;
	g_noted = true;
	if (reinterpret_cast<IsDemo_t>(addr::kIsDemoPlayback)()) return;
	MatchNote note;
	note.endSec = static_cast<int64_t>(time(nullptr));
	note.startSec = g_startSec && g_startSec < note.endSec ? g_startSec : note.endSec;
	note.goldSpent = goldSpent >= 0 ? goldSpent : -1;
	int kills = 0, deaths = 0;
	if (ReadCombat(game, index, combatstats::Classify(EndGameModeKey()), kills, deaths)) {
		note.scriptKills = kills;
		note.scriptDeaths = deaths;
	}
	WriteNote(note);
	LogI("profile", "game noted for the profile (%s)", state == 3 ? "won" : "lost");
}

void AfterGameLoad(const char *path, int result)
{
	if (result != 0 || !path) return;
#ifdef IMPERIVM_STEAM_LEAGUE
	ClearProduction();
#endif
	g_loadPending = true;
	g_loadData = ReadWholeFile(DiskPath(path) + kFileSuffix);
}

void Reset(char *game)
{
#ifdef IMPERIVM_STEAM_LEAGUE
	g_heroes.Clear();
#endif
	g_history.Clear();
	for (bool &seen : g_seen) seen = false;
	g_game = game;
	g_lastClock = 0;
	g_lastSample = 0;
	g_sampled = false;
	g_dirty = true;
	g_startSec = 0;
	g_sawPlaying = false;
	g_noted = false;
}
}

void GameStatsTick()
{
	char *game = *reinterpret_cast<char **>(addr::kGame);
	if (!game || !*reinterpret_cast<void **>(addr::kMap)) {
		if (g_game) Reset(nullptr);
		return;
	}
	uint32_t clock = 0;
	if (!ReadClock(game, clock)) return;
	if (g_loadPending) {
		g_loadPending = false;
		Reset(game);
		std::vector<StatsPlayerInfo> players;
		if (!g_loadData.empty() && StatsDecode(g_loadData, g_history, players)) {
			g_history.TrimAfter(clock);
			for (const StatsPlayerInfo &info : players) {
				g_info[info.index] = info;
				g_seen[info.index] = true;
			}
			g_sampled = !g_history.Empty();
			g_lastSample = g_history.LastMs();
			LogD("saves", "history restored up to %u ms of the game", g_lastSample);
		}
		else if (!g_loadData.empty()) LogW("saves", "the history of the loaded game could not be read");
		g_loadData.clear();
		g_lastClock = clock;
		return;
	}
	if (game != g_game || clock < g_lastClock) Reset(game);
	// Only a game that advances is sure to be fully there: loading one also shows frames.
	const bool advanced = clock != g_lastClock;
	const bool firstTick = g_lastClock == 0;
	g_lastClock = clock;
	if (advanced && !firstTick && !g_startSec) g_startSec = static_cast<int64_t>(time(nullptr));
	// The clock may stop once the game is won: the end is looked for at every tick of a game that ran.
	if (g_startSec) NoteEnd(game);
	if (!advanced || firstTick) return;
#ifdef IMPERIVM_STEAM_LEAGUE
	ObserveHeroes(game, clock, false);
#endif
	if (g_sampled && clock - g_lastSample < g_history.IntervalMs()) return;
	Sample(game, clock);
}

static int ReadCurrentStats(StatSample out[kStatMaxPlayers], bool active[kStatMaxPlayers], StatsHealth *health)
{
	int n = 0;
	for (int index = 0; index < kStatMaxPlayers; index++) active[index] = false;
	char *game = *reinterpret_cast<char **>(addr::kGame);
	if (!game || !*reinterpret_cast<void **>(addr::kMap)) return 0;
	uint32_t clock = 0;
	if (!ReadClock(game, clock)) return 0;
	const auto mode = health ? combatstats::Classify(EndGameModeKey()) : combatstats::Mode::Unknown;
	for (int index = 0; index < kStatMaxPlayers; index++) {
		RawPlayer raw;
		if (!ReadSample(game, index, clock, raw, out[index])) continue;
		if (health) {
			health[index] = raw.health;
			if (raw.control != 3 && raw.control != 4) ReadCombat(game, index, mode, out[index].values[kStatKilled], out[index].values[kStatLost]);
		}
		active[index] = true;
		n++;
	}
	return n;
}

int GameStatsReadAll(StatSample out[kStatMaxPlayers], bool active[kStatMaxPlayers])
{
	return ReadCurrentStats(out, active, nullptr);
}

int GameStatsReadSummary(StatSample out[kStatMaxPlayers], bool active[kStatMaxPlayers], StatsHealth health[kStatMaxPlayers])
{
	return ReadCurrentStats(out, active, health);
}

void GameStatsSampleNow()
{
	char *game = *reinterpret_cast<char **>(addr::kGame);
	if (!game || !*reinterpret_cast<void **>(addr::kMap)) return;
	uint32_t clock = 0;
	if (!ReadClock(game, clock)) return;
	if (game != g_game || clock < g_lastClock) Reset(game);
	g_lastClock = clock;
	Sample(game, clock);
}

void InstallGameStats(bool knownExe)
{
	if (!InstallGameLoadHook(knownExe)) return;
	OnGameLoadedFrom(&AfterGameLoad);
#ifdef IMPERIVM_STEAM_LEAGUE
	LoadCurtainOnMatchEnd(&ClearProduction);
	if (!HookFunction(addr::kUnitSetPlayer, &HookUnitSetPlayer, &g_origUnitSetPlayer)) {
		LogW("game", "the match summary cannot show the most used military unit");
	}
#endif
}

std::vector<MatchNote> GameStatsNotes()
{
	return ReadNotes();
}

bool GameStatsIsReplay()
{
	return reinterpret_cast<IsDemo_t>(addr::kIsDemoPlayback)() != 0;
}

void GameStatsWriteFile(const std::string &saveFile)
{
	const std::string file = saveFile + kFileSuffix;
	GameStatsSampleNow();
	if (g_history.Empty()) {
		DeleteFileA(file.c_str());
		return;
	}
	const std::shared_ptr<const StatsSnapshot> data = GameStatsSnapshot();
	const std::string bytes = StatsEncode(data->history, data->players);
	FILE *f = nullptr;
	if (fopen_s(&f, file.c_str(), "wb") != 0 || !f) {
		LogW("saves", "could not write the history of the save");
		return;
	}
	fwrite(bytes.data(), 1, bytes.size(), f);
	fclose(f);
}

std::shared_ptr<const StatsSnapshot> GameStatsSnapshot()
{
	if (g_dirty || !g_snapshot) {
		auto fresh = std::make_shared<StatsSnapshot>();
		fresh->history = g_history;
		for (int index = 0; index < kStatMaxPlayers; index++) {
			if (g_seen[index]) fresh->players.push_back(g_info[index]);
		}
		g_snapshot = fresh;
		g_dirty = false;
	}
	return g_snapshot;
}

bool GameStatsLive(std::vector<StatsLivePlayer> &players, uint32_t &clockMs)
{
	players.clear();
	const char *game = *reinterpret_cast<char **>(addr::kGame);
	if (!game || !*reinterpret_cast<void **>(addr::kMap) || !ReadClock(game, clockMs)) return false;
	bool active[kStatMaxPlayers] = {};
	for (int index = 0; index < kStatMaxPlayers; index++) {
		RawPlayer raw;
		if (!ReadPlayer(game, index, raw) || !raw.active) continue;
		StatsLivePlayer p;
		p.info.index = index;
		p.info.name = raw.name;
		p.info.rgb = raw.rgb;
		p.info.human = raw.human;
		p.info.local = raw.local;
		p.info.ally = raw.ally;
		p.state = raw.state;
		// 3 is the map's neutral player and 4 an unused slot: neither plays, nor joins two teams into one through its alliances.
		p.playable = raw.control != 3 && raw.control != 4;
		active[index] = p.playable;
		players.push_back(p);
	}
	bool allied[kStatMaxPlayers][kStatMaxPlayers] = {};
	for (int a = 0; a < kStatMaxPlayers; a++) {
		for (int b = a + 1; active[a] && b < kStatMaxPlayers; b++) {
			if (active[b]) allied[a][b] = ReadAllied(game, a, b);
		}
	}
	int teams[kStatMaxPlayers];
	StatsGroupTeams(active, allied, teams);
	for (StatsLivePlayer &p : players) p.info.team = teams[p.info.index];
	return true;
}

bool GameStatsRecordOf(int player, GameRecordFacts &out, bool includeMostUsed)
{
	out = GameRecordFacts();
	const char *game = *reinterpret_cast<char **>(addr::kGame);
	if (!game || !*reinterpret_cast<void **>(addr::kMap) || player < 0 || player >= kStatMaxPlayers) return false;
	char unit[128] = {};
	if (!ReadFacts(game, player, out, unit, sizeof(unit))) return false;
	out.bestUnit = unit;
#ifdef IMPERIVM_STEAM_LEAGUE
	if (includeMostUsed) {
		const auto most = g_production[player].MostUsed(game, out.produced);
		if (most.type) ReadClassFacts(most.type, out.mostUsedUnit, out.mostUsedId, out.mostUsedHelp);
		if (!out.mostUsedUnit.empty()) out.mostUsedCount = most.count;
	}
#endif
	return true;
}

bool GameStatsStrongestHero(int player, GameHeroFacts &out)
{
	out = GameHeroFacts();
#ifdef IMPERIVM_STEAM_LEAGUE
	const char *game = *reinterpret_cast<const char *const *>(addr::kGame);
	uint32_t clock = 0;
	if (!game || player < 0 || player >= kStatMaxPlayers || !ReadClock(game, clock) || !ObserveHeroes(game, clock, true)) return false;
	const auto best = g_heroes.Best(player);
	if (!best.type) return false;
	ReadClassFacts(best.type, out.name, out.id, out.help);
	if (out.name.empty() && out.id.empty() && out.help.empty()) return false;
	out.level = best.level;
	return true;
#else
	(void)player;
	return false;
#endif
}
