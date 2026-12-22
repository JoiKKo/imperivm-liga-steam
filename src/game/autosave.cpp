// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 THIONG
// Part of Imperivm Liga Steam. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#define NOMINMAX
#include <windows.h>
#include <cstdint>
#include <cstring>
#include <string>

#include "game/autosave.h"
#include "game/gamelayout.h"
#include "game/gameroom.h"
#include "core/log.h"
#include "mods/savelib.h"
#include "game/netlink.h"
#include "game/gamehook.h"
#include "hooks/gameload.h"
#include "i18n/tr.h"
#include "addr/engine.h"
#include "addr/state.h"
#include "addr/net.h"
#include "addr/world.h"
#include "core/winpath.h"

namespace {
typedef void *(__cdecl *ProcessRequests_t)();
typedef void *(__cdecl *BuildPath_t)(void *out);
typedef void *(__fastcall *Assign_t)(void *self, void *edx, const char *text, unsigned len);
typedef void(__cdecl *Free_t)(void *);
typedef int(__cdecl *IsDemo_t)();

ProcessRequests_t g_origProcess = nullptr;
BuildPath_t g_origBuildPath = nullptr;
FinalSave *g_finalSave = nullptr;

void AfterGameLoad(int result)
{
	if (result != 0 || !g_finalSave) return;
	CancelPendingFinalSave();
	*g_finalSave = FinalSave();
}

void *__cdecl HookProcessRequests()
{
	FinalSave session;
	FinalSave *previous = g_finalSave;
	g_finalSave = &session;
	SaveSessionBegin();
	GameRulesOnGameStart();
	void *r = g_origProcess();
	CancelPendingFinalSave();
	g_finalSave = previous;
	GameRulesOnGameEnd();
	return r;
}

std::string ReadGameString(const char *s)
{
	return layout::StringValue(s, 4096);
}

using winpath::GameDir;

void *__cdecl HookBuildQuickSavePath(void *out)
{
	void *r = g_origBuildPath(out);
	int *game = *reinterpret_cast<int **>(addr::kGame);
	if (!out || !game || *reinterpret_cast<uintptr_t *>(game) != addr::kMultiplayerVtable) return r;
	const std::string path = ReadGameString(static_cast<const char *>(out));
	const size_t slash = path.find_last_of("/\\");
	if (slash == std::string::npos || path.size() < 4 || _stricmp(path.c_str() + path.size() - 4, ".snr") != 0) return r;
	std::string dir = GameDir() + "\\" + path.substr(0, slash) + "\\" + kSaveOnlineFolder;
	for (char &c : dir) {
		if (c == '/') c = '\\';
	}
	CreateDirectoryA(dir.c_str(), nullptr);
	const std::string online = path.substr(0, slash + 1) + kSaveOnlineFolder + "/" + path.substr(slash + 1);
	reinterpret_cast<Assign_t>(addr::kStringAssign)(out, nullptr, online.c_str(), static_cast<unsigned>(online.size()));
	return r;
}

bool QuickSaveDir(std::string &dir, std::string &suffix)
{
	alignas(4) char s[0x1c] = {};
	reinterpret_cast<BuildPath_t>(addr::kBuildQuickSavePath)(s);
	const std::string quick = ReadGameString(s);
	if (*reinterpret_cast<unsigned *>(s + 0x18) >= 0x10) {
		reinterpret_cast<Free_t>(addr::kGameFree)(*reinterpret_cast<void **>(s + 4));
	}
	const size_t slash = quick.find_last_of("/\\");
	if (quick.empty() || slash == std::string::npos) return false;
	dir = quick.substr(0, slash + 1);
	const std::string file = quick.substr(slash + 1);
	suffix.clear();
	const size_t dash = file.find('-');
	if (file.size() > 4 && file.compare(file.size() - 4, 4, ".snr") == 0) suffix = ".snr";
	else if (dash != std::string::npos) suffix = file.substr(dash);
	return true;
}

void RequestSave(const std::string &path)
{
	reinterpret_cast<Assign_t>(addr::kStringAssign)(reinterpret_cast<void *>(addr::kSaveName), nullptr, path.c_str(),
		static_cast<unsigned>(path.size()));
	*reinterpret_cast<int *>(addr::kSaveRequest) = 1;
}

std::string FinalSavePath()
{
	std::string dir, suffix;
	if (!QuickSaveDir(dir, suffix)) {
		LogW("autosave", "could not find the folder for the final save");
		return {};
	}
	SYSTEMTIME now;
	GetLocalTime(&now);
	char stamp[96];
	sprintf_s(stamp, Tr("Autosave %02dh%02dm%02d").c_str(), now.wHour, now.wMinute, now.wSecond);
	const std::string base = dir + stamp;
	const std::string root = GameDir() + "\\";
	for (int n = 1; n <= 100; ++n) {
		const std::string path = base + (n == 1 ? "" : " (" + std::to_string(n) + ")") + suffix;
		const std::string disk = root + path;
		if (GetFileAttributesA(disk.c_str()) != INVALID_FILE_ATTRIBUTES) continue;
		if (GetLastError() != ERROR_FILE_NOT_FOUND) break;
		return path;
	}
	LogW("autosave", "could not find a free name for the final save");
	return {};
}

}

void CancelPendingFinalSave()
{
	// A return to the menu can precede the next pass of the native save queue.
	if (g_finalSave && AutosavePending() && g_finalSave->Owns(ReadGameString(reinterpret_cast<const char *>(addr::kSaveName)))) {
		*reinterpret_cast<int *>(addr::kSaveRequest) = 0;
		LogW("autosave", "discarded an unprocessed final save before leaving the match");
	}
}

std::string AutosaveRequestNamed(const std::string &name)
{
	std::string dir, suffix;
	if (!QuickSaveDir(dir, suffix)) return "";
	const std::string path = dir + name + suffix;
	RequestSave(path);
	LogI("saves", "quick save requested: %s", path.c_str());
	return path;
}

bool AutosavePending()
{
	return *reinterpret_cast<int *>(addr::kSaveRequest) != 0;
}

void AutosaveTick()
{
	if (!g_finalSave) return;
	const char *game = *reinterpret_cast<const char **>(addr::kGame);
	if (!game || !*reinterpret_cast<void **>(addr::kMap) || *reinterpret_cast<int *>(addr::kEditorMode) ||
		*reinterpret_cast<int *>(addr::kLoadingSavedGame) || *reinterpret_cast<int *>(addr::kLoadRequest) ||
		*reinterpret_cast<int *>(addr::kReplayRequest) || reinterpret_cast<IsDemo_t>(addr::kIsDemoPlayback)()) return;
	const uint32_t endTurn = *reinterpret_cast<uint32_t *>(addr::kGameEndTick);
	if (!g_finalSave->Due(Field<uint32_t>(game, layout::kGameTurn), endTurn, AutosavePending())) return;
	if (Field<uintptr_t>(game, 0) == addr::kMultiplayerVtable &&
		(!*reinterpret_cast<void **>(addr::kTransport) || !NetCanSaveFinishedMatch())) return;
	const std::string path = FinalSavePath();
	g_finalSave->Attempted(path);
	if (path.empty()) return;
	RequestSave(path);
	LogI("autosave", "match finished, requested final save to %s", path.c_str());
}

void InstallAutosave(bool knownExe)
{
	if (!knownExe) return;
	if (HookFunction(addr::kProcessPendingGameRequests, &HookProcessRequests, &g_origProcess)) {
		if (InstallGameLoadHook(true)) OnGameLoaded(&AfterGameLoad);
		LogI("autosave", "ready, saving only after the last turn");
	}
	else {
		g_origProcess = nullptr;
		LogE("autosave", "could not hook the game loop");
	}
	if (HookFunction(addr::kBuildQuickSavePath, &HookBuildQuickSavePath, &g_origBuildPath)) {
		LogI("autosave", "online games are saved in the %s folder of the profile", kSaveOnlineFolder);
	}
}
