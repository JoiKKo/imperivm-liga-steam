// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Imperivm Resurrected contributors
// Part of Imperivm Resurrected. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#include "net/warlocal.h"

#define NOMINMAX
#include <windows.h>
#include <algorithm>
#include <charconv>
#include <cstdint>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "net/warmedia.h"

namespace {
constexpr int64_t kFirst = 100000000000000LL, kLast = 999999999999999LL;

int64_t MatchTime(const std::string &key)
{
	const size_t split = key.find(':');
	if (split < 17 || split > 20 || key.size() != split + 14 || key[0] == '0' || key[split + 1] == '0') return 0;
	uint64_t lobby = 0;
	int64_t at = 0;
	const char *first = key.data(), *last = first + key.size();
	const auto room = std::from_chars(first, first + split, lobby);
	const auto time = std::from_chars(first + split + 1, last, at);
	return room.ec == std::errc() && room.ptr == first + split && time.ec == std::errc() && time.ptr == last &&
		at >= kFirst / 100 ? at : 0;
}

std::string Path(const std::string &dir, int64_t id)
{
	return dir + "\\war-" + std::to_string(id) + ".json";
}

bool Files(const std::string &dir, int64_t at, std::vector<int64_t> &ids)
{
	WIN32_FIND_DATAA fd{};
	const std::string pattern = dir + "\\war-" + (at ? std::to_string(at) + "??" : "*") + ".json";
	HANDLE h = FindFirstFileA(pattern.c_str(), &fd);
	if (h == INVALID_HANDLE_VALUE) return GetLastError() == ERROR_FILE_NOT_FOUND;
	do {
		const std::string name = fd.cFileName;
		if (name.size() != 24 || name.compare(0, 4, "war-") || name.compare(19, 5, ".json")) continue;
		int64_t id = 0;
		const auto read = std::from_chars(name.data() + 4, name.data() + 19, id);
		if (read.ec == std::errc() && read.ptr == name.data() + 19 && id >= kFirst && (!at || id / 100 == at)) ids.push_back(id);
	} while (FindNextFileA(h, &fd));
	const bool done = GetLastError() == ERROR_NO_MORE_FILES;
	FindClose(h);
	std::sort(ids.rbegin(), ids.rend());
	return done;
}

bool Load(const std::string &dir, int64_t id, uint64_t actor, Json &record)
{
	const auto path = Path(dir, id);
	WIN32_FILE_ATTRIBUTE_DATA attrs{};
	return GetFileAttributesExA(path.c_str(), GetFileExInfoStandard, &attrs) &&
		!(attrs.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) &&
		!attrs.nFileSizeHigh && attrs.nFileSizeLow <= 128 * 1024 && ReadJsonFile(path, record) &&
		record.GetNumber("version") == 1 && record.GetString("actor") == std::to_string(actor) &&
		MatchTime(record.GetString("key")) == id / 100;
}

Json Page()
{
	Json page = Json::MakeObject();
	page.Set("version", Json::MakeNumber(1));
	page.Set("more", Json::MakeBool(false));
	page.Set("games", Json::MakeArray());
	return page;
}

bool Participants(const Json &body, bool start, uint64_t actor, std::set<std::string> &ids)
{
	const Json *list = body.Get(start ? "ids" : "players");
	if (!list || list->type != Json::Array || list->arr.empty() || list->arr.size() > 8) return false;
	for (const Json &p : list->arr) {
		const auto id = start ? p.str : p.GetString("steamId");
		if (!ClanParseSteamId(id) || !ids.insert(id).second) return false;
	}
	return ids.count(std::to_string(actor)) != 0;
}

bool SameSeats(const Json &record, const std::set<std::string> &ids)
{
	const Json *seats = record.Get("seats");
	return seats && seats->type == Json::Object && seats->obj.size() == ids.size() &&
		std::all_of(ids.begin(), ids.end(), [&](const std::string &id) { return seats->Get(id) != nullptr; });
}

// Keep only the actual participants. A later transfer, promotion or tag change cannot affect the two sides.
bool CaptureSides(Json &record, const ClanRoster &roster, const std::string &mode, const std::set<std::string> &ids)
{
	if (roster.clans.empty() || roster.clans.size() > 2) return false;
	ClanRoster frozen;
	for (const Clan &c : roster.clans) {
		if (!ids.count(std::to_string(c.leader)) || frozen.SetTag(c.leader, c.tag) != ClanResult::Ok) return false;
	}
	for (const auto &id : ids) {
		const uint64_t player = ClanParseSteamId(id);
		const Clan *c = roster.Find(player);
		if (!c || (player != c->leader && frozen.SetRole(c->leader, player, c->Role(player)) != ClanResult::Ok)) return false;
	}
	record.Set("steamWar", Json::MakeString(mode));
	record.Set("roster", frozen.ToJson());
	return true;
}

bool Snapshot(Json &record, const ClanRoster &roster, uint64_t actor, const Json &body, const std::set<std::string> &ids, bool start)
{
	const std::string mode = body.GetString("steamWar");
	if (body.Get("steamWar") && (mode.empty() || (start && body.GetString("ticket") != mode))) return false;
	if (record.type != Json::Null) return record.GetString("steamWar") == mode && SameSeats(record, ids);
	const Clan *mine = roster.Find(actor);
	if (!mine || !ClanTagValid(mine->tag)) return false;
	record = Json::MakeObject();
	if (!mode.empty() && (!start || !CaptureSides(record, roster, mode, ids))) return false;
	record.Set("version", Json::MakeNumber(1));
	record.Set("key", Json::MakeString(body.GetString("key")));
	record.Set("actor", Json::MakeString(std::to_string(actor)));
	record.Set("leader", Json::MakeString(std::to_string(mine->leader)));
	record.Set("tag", Json::MakeString(mine->tag));
	Json seats = Json::MakeObject();
	for (const auto &id : ids) {
		const auto role = mine->Role(ClanParseSteamId(id));
		seats.Set(id, Json::MakeString(role == ClanRole::None ? "other" : role == ClanRole::Academy ? "academy" : "own"));
	}
	record.Set("seats", seats);
	return true;
}

bool Report(Json &record, int64_t id, const Json &body)
{
	const auto tag = record.GetString("tag"), ended = body.GetString("endedBy");
	ClanRoster frozen;
	const bool shared = !record.GetString("steamWar").empty();
	if (shared && (!record.Get("roster") || !frozen.FromJson(*record.Get("roster")))) return false;
	Json game = Json::MakeObject(), players = Json::MakeArray();
	game.Set("id", Json::MakeNumber(static_cast<double>(id)));
	game.Set("at", Json::MakeNumber(static_cast<double>(id / 100)));
	game.Set("tag", Json::MakeString(tag));
	for (const auto *field : {"map", "durationMs", "endedBy"}) {
		if (!body.Get(field)) return false;
		game.Set(field, *body.Get(field));
	}
	int ownCount = 0, won = 0, lost = 0;
	std::set<int> winning, losing;
	for (const auto &p : body.Get("players")->arr) {
		const auto role = record.Get("seats")->GetString(p.GetString("steamId"));
		const bool own = role == "own" || role == "academy";
		const double team = p.GetNumber("team");
		if (!(team >= 1 && team <= 8) || p.obj.size() != 5) return false;
		const auto result = p.GetString("result");
		if (result == "win") winning.insert(static_cast<int>(team));
		if (result == "loss") losing.insert(static_cast<int>(team));
		ownCount += own;
		won += own && result == "win";
		lost += own && result == "loss";
		Json row = Json::MakeObject();
		for (const auto *field : {"name", "team", "civ", "result"}) {
			if (!p.Get(field)) return false;
			row.Set(field, *p.Get(field));
		}
		const uint64_t player = ClanParseSteamId(p.GetString("steamId"));
		const Clan *clan = frozen.Find(player);
		if (shared && !clan) return false;
		const std::string label = own ? tag : tag == "Rival" ? "Rival2" : "Rival";
		row.Set("tag", Json::MakeString(clan ? clan->tag : label));
		row.Set("own", Json::MakeBool(own));
		row.Set("academy", Json::MakeBool(clan ? clan->Role(player) == ClanRole::Academy : role == "academy"));
		players.arr.push_back(std::move(row));
	}
	const bool practiceLoss = ended == "victory" && static_cast<size_t>(lost) == players.arr.size();
	const bool final = (ended == "victory" || ended == "surrender") && (!winning.empty() || practiceLoss);
	const bool disputed = winning.size() > 1 || (!winning.empty() && losing.count(*winning.begin()));
	const char *result = !final ? "void" : disputed ? "disputed" : !won ? "loss" : won == ownCount ? "win" : "mixed";
	game.Set("result", Json::MakeString(result));
	game.Set("players", players);
	Json page = Page();
	page.Set("games", Json::MakeArray()).arr.push_back(game);
	WarHistory validated;
	if (!validated.Read(page, 0)) return false;
	record.Set("game", game);
	return true;
}

WarDelivery Attach(Json &record, const Json &body)
{
	const auto kind = body.GetString("media");
	const bool replay = kind == "replay";
	const auto *flag = body.Get("freeUnitAttachment");
	if ((!replay && kind != "screenshot") || !flag || flag->type != Json::Bool || (!replay && flag->b) ||
		body.GetString("path").empty() || body.obj.size() != 5) return WarDelivery::Rejected;
	const auto *game = record.Get("game");
	if (!game) return WarDelivery::Retry;
	const bool final = game->GetString("endedBy") != "disconnect";
	const auto *previous = record.Get(kind);
	if (previous && (!final || previous->GetBool("final"))) return WarDelivery::Sent;
	int bytes = 0;
	std::string relative;
	if (LocalWarMedia(record.GetString("key"), replay, body, relative, bytes).empty()) return WarDelivery::Rejected;
	Json file = Json::MakeObject();
	file.Set("relative", Json::MakeString(relative));
	file.Set("sha256", Json::MakeString(body.GetString("sha256")));
	file.Set("bytes", Json::MakeNumber(bytes));
	file.Set("freeUnitAttachment", *flag);
	file.Set("final", Json::MakeBool(final));
	record.Set(kind, file);
	return WarDelivery::Sent;
}

ClanResponse Failure(const char *error)
{
	ClanResponse response;
	response.error = error;
	return response;
}

ClanResponse Open(const std::string &dir, const ClanQuery &q)
{
	const char *missing = "File unavailable. Refresh the War history.";
	const bool replay = q.op == ClanOp::Replay;
	Json record;
	if (q.game < kFirst || q.game > kLast || !Load(dir, q.game, q.actor, record) || !record.Get("game")) return Failure(missing);
	const auto *file = record.Get(replay ? "replay" : "screenshot");
	if (!file || file->Get("path") || q.file.bytes <= 0 || q.file.bytes > (replay ? kWarReplayLimit : kWarPngLimit) ||
		file->GetNumber("bytes") != q.file.bytes || file->GetString("sha256") != q.file.sha256 ||
		file->GetBool("freeUnitAttachment") != q.file.freeUnitAttachment) return Failure(missing);
	std::string relative;
	int length = 0;
	ClanResponse response;
	response.savedFile = LocalWarMedia(record.GetString("key"), replay, *file, relative, length);
	if (response.savedFile.empty() || length != q.file.bytes) return Failure(missing);
	return response;
}
}

WarDelivery LocalWarSend(const std::string &dir, uint64_t actor, const ClanRoster &roster, bool start, const Json &body)
{
	const auto key = body.GetString("key");
	const int64_t at = MatchTime(key);
	if (!at || !ClanParseSteamId(std::to_string(actor))) return WarDelivery::Rejected;
	std::vector<int64_t> ids;
	if (!Files(dir, at, ids)) return WarDelivery::Retry;
	// JSON preserves 15 significant digits. Reserve two digits for games with the same millisecond.
	int64_t id = at * 100;
	Json record;
	for (const auto candidate : ids) {
		Json other;
		if (!Load(dir, candidate, actor, other)) return WarDelivery::Retry;
		if (other.GetString("key") == key) {
			id = candidate;
			record = std::move(other);
			break;
		}
		id = (std::max)(id, candidate + 1);
	}
	if (id / 100 != at) return WarDelivery::Rejected;
	if (body.Get("media")) {
		if (start) return WarDelivery::Rejected;
		const auto status = Attach(record, body);
		if (status != WarDelivery::Sent) return status;
	} else {
		std::set<std::string> seats;
		if (start && body.GetString("ticket").empty()) return WarDelivery::Rejected;
		const bool existing = record.type != Json::Null;
		if (!Participants(body, start, actor, seats) || !Snapshot(record, roster, actor, body, seats, start)) return WarDelivery::Rejected;
		if (start && existing) return WarDelivery::Sent;
		if (!start) {
			const auto *old = record.Get("game");
			if (old && (old->GetString("endedBy") != "disconnect" || body.GetString("endedBy") == "disconnect")) return WarDelivery::Sent;
			if (!Report(record, id, body)) return WarDelivery::Rejected;
		}
	}
	const auto path = Path(dir, id);
	const DWORD temp = GetFileAttributesA((path + ".tmp").c_str());
	if (temp != INVALID_FILE_ATTRIBUTES && (temp & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT))) return WarDelivery::Retry;
	return WriteJsonFile(path, record) ? WarDelivery::Sent : WarDelivery::Retry;
}

bool LocalWarSnapshot(const std::string &dir, uint64_t actor, const Json &body, ClanRoster &roster)
{
	roster = {};
	const auto key = body.GetString("key"), mode = body.GetString("steamWar");
	const int64_t at = MatchTime(key);
	std::vector<int64_t> ids;
	std::set<std::string> seats;
	if (!at || mode.empty() || !Participants(body, false, actor, seats) || !Files(dir, at, ids)) return false;
	for (const int64_t id : ids) {
		Json record;
		if (!Load(dir, id, actor, record) || record.GetString("key") != key) continue;
		const auto *saved = record.Get("roster");
		ClanRoster frozen;
		if (record.GetString("steamWar") != mode || !SameSeats(record, seats) || !saved || !frozen.FromJson(*saved) ||
			frozen.clans.empty() || frozen.clans.size() > 2) return false;
		for (const auto &seat : seats) {
			if (!frozen.Find(ClanParseSteamId(seat))) return false;
		}
		roster = std::move(frozen);
		return true;
	}
	return false;
}

ClanResponse LocalWarHistory(const std::string &dir, const ClanQuery &q)
{
	const char *error = "Could not load your local clan.";
	if (!ClanParseSteamId(std::to_string(q.actor))) return Failure(error);
	if (q.op == ClanOp::Replay || q.op == ClanOp::Screenshot) return Open(dir, q);
	if (q.op != ClanOp::History || !ClanParseSteamId(std::to_string(q.target)) || q.before < 0) return Failure(error);
	std::vector<int64_t> ids;
	if (!Files(dir, 0, ids)) return Failure(error);
	Json page = Page(), games = Json::MakeArray();
	for (const int64_t id : ids) {
		if (q.before && id >= q.before) continue;
		Json record;
		if (!Load(dir, id, q.actor, record) || record.GetString("leader") != std::to_string(q.target)) continue;
		const auto *saved = record.Get("game");
		if (!saved) continue;
		if (games.arr.size() == 10) {
			page.Set("more", Json::MakeBool(true));
			break;
		}
		Json game = *saved;
		if (game.GetNumber("id") != static_cast<double>(id)) return Failure(error);
		for (const auto *kind : {"screenshot", "replay"}) {
			if (const auto *file = record.Get(kind)) game.Set(kind, *file);
		}
		games.arr.push_back(std::move(game));
	}
	page.Set("games", games);
	ClanResponse response;
	if (!response.history.Read(page, q.before)) return Failure(error);
	return response;
}
