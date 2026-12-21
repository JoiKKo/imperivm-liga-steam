// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 THIONG
// Part of Imperivm Resurrected. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#include "net/warreports.h"

#include <windows.h>
#include <wincrypt.h>

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <mutex>
#include <string>
#include <vector>

#include "core/guard.h"
#include "core/warreport.h"
#include "core/winpath.h"
#include "net/clanclient.h"
#include "net/steamnet.h"

namespace {

int64_t NowMs()
{
	return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count();
}

struct Outbox {
	std::vector<LeagueQueuedReport> items;
	std::string path;
	bool readable = true, sending = false;
};

Outbox g_out;
std::mutex g_lock;

// Keep this outbox separate from the previous test launcher's pending uploads.
std::string RegistryPath()
{
	return winpath::GameDir() + "\\imperivm-resurrected\\war-pending.dat";
}

bool ReadQueue()
{
	FILE *f = nullptr;
	if (fopen_s(&f, g_out.path.c_str(), "rb") != 0 || !f) return GetFileAttributesA(g_out.path.c_str()) == INVALID_FILE_ATTRIBUTES;
	std::string encrypted;
	char buf[8192];
	while (encrypted.size() <= 2 * 1024 * 1024) {
		const size_t n = fread(buf, 1, sizeof(buf), f);
		if (!n) break;
		encrypted.append(buf, n);
	}
	const bool all = feof(f) != 0;
	fclose(f);
	if (!all || encrypted.empty()) return false;
	DATA_BLOB in = {static_cast<DWORD>(encrypted.size()), reinterpret_cast<BYTE *>(encrypted.data())}, out = {};
	if (!CryptUnprotectData(&in, nullptr, nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &out)) return false;
	g_out.items = LeagueQueueDecode(std::string(reinterpret_cast<char *>(out.pbData), out.cbData));
	SecureZeroMemory(out.pbData, out.cbData);
	LocalFree(out.pbData);
	return true;
}

bool WriteQueue()
{
	if (!g_out.readable) return false;
	if (g_out.items.empty()) return DeleteFileA(g_out.path.c_str()) || GetLastError() == ERROR_FILE_NOT_FOUND;
	std::string text = LeagueQueueEncode(g_out.items);
	DATA_BLOB in = {static_cast<DWORD>(text.size()), reinterpret_cast<BYTE *>(text.data())}, out = {};
	if (!CryptProtectData(&in, L"Imperivm WAR CLANS", nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &out)) return false;
	CreateDirectoryA(g_out.path.substr(0, g_out.path.find_last_of('\\')).c_str(), nullptr);
	const std::string tmp = g_out.path + ".tmp";
	FILE *f = nullptr;
	bool ok = fopen_s(&f, tmp.c_str(), "wb") == 0 && f;
	if (ok) {
		ok = fwrite(out.pbData, 1, out.cbData, f) == out.cbData;
		ok = fclose(f) == 0 && ok;
	}
	LocalFree(out.pbData);
	if (ok && MoveFileExA(tmp.c_str(), g_out.path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) return true;
	DeleteFileA(tmp.c_str());
	return false;
}

void Save()
{
	if (!WriteQueue()) LogW("match", "could not persist the WAR CLANS queue");
}

void Send(uint64_t actor)
{
	std::unique_lock<std::mutex> lock(g_lock);
	for (;;) {
		const int i = WarQueueDue(g_out.items, actor, NowMs());
		if (i < 0 || actor != SteamOwnId() || RegistryPath() != g_out.path) break;
		const LeagueQueuedReport item = g_out.items[i];
		lock.unlock();
		const bool start = item.body.Get("ticket") != nullptr;
		const WarDelivery result = ClanSendWar(actor, start, item.body);
		lock.lock();
		// A final result can replace a disconnect while the worker is saving it.
		const auto it = std::find_if(g_out.items.begin(), g_out.items.end(), [&](const LeagueQueuedReport &q) {
			return q.steamId == item.steamId && q.createdAt == item.createdAt && q.body.Dump() == item.body.Dump();
		});
		if (it == g_out.items.end()) continue;
		if (result == WarDelivery::Retry) {
			it->nextAt = NowMs() + LeagueRetryDelayMs(++it->tries);
		}
		else {
			if (result == WarDelivery::Rejected) LogW("match", "the WAR CLANS %s could not be stored",
				start ? "start" : item.body.Get("media") ? "file" : "report");
			g_out.items.erase(it);
		}
		Save();
	}
	g_out.sending = false;
}

void Process(uint64_t actor, const Json *body)
{
	if (!actor) return;
	std::lock_guard<std::mutex> lock(g_lock);
	if (g_out.path.empty()) {
		g_out.path = RegistryPath();
		g_out.readable = ReadQueue();
		if (!g_out.readable) LogW("match", "could not open the protected WAR CLANS queue");
	}
	const int64_t now = NowMs();
	const bool pruned = LeagueQueuePrune(g_out.items, now) != 0;
	if (body) {
		// Persist the file reference immediately, but let the normal end-of-match report go first.
		WarQueueAdd(g_out.items, {std::to_string(actor), *body, 0, now, body->Get("media") ? now + 2500 : 0});
	}
	if (body || pruned) Save();
	if (g_out.sending || WarQueueDue(g_out.items, actor, now) < 0) return;
	g_out.sending = true;
	SafeThread([actor] {
		if (!Guard("WAR CLANS delivery", [&] { Send(actor); })) {
			std::lock_guard<std::mutex> reset(g_lock);
			g_out.sending = false;
		}
	}).detach();
}

}

void QueueWarReport(uint64_t actor, const Json &body)
{
	if (body.type == Json::Object) Process(actor, &body);
}

void WarReportsTick()
{
	static DWORD last = 0;
	const DWORD now = GetTickCount();
	if (now - last < 5000) return;
	last = now;
	Process(SteamOwnId(), nullptr);
}
