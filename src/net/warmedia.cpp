// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 THIONG
// Part of Imperivm Resurrected. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#include "net/warmedia.h"

#define NOMINMAX
#include <windows.h>

#include <cstdint>
#include <string>

#include "core/json.h"
#include "core/league.h"
#include "core/log.h"
#include "core/sha256.h"
#include "core/warfiles.h"
#include "core/warhistory.h"
#include "core/winpath.h"
#include "mods/savelib.h"
#include "net/warreports.h"

namespace {

std::string Folder()
{
	const std::string mod = winpath::GameDir() + "\\imperivm-resurrected";
	CreateDirectoryA(mod.c_str(), nullptr);
	const std::string dir = mod + "\\Wars";
	CreateDirectoryA(dir.c_str(), nullptr);
	return dir + "\\";
}

bool Store(const std::string &path, const std::string &bytes)
{
	if (path.size() + 5 >= MAX_PATH) return false;
	if (GetFileAttributesA(path.c_str()) != INVALID_FILE_ATTRIBUTES) return HashFile(path) == HashString(bytes);
	const std::string tmp = path + ".tmp";
	HANDLE out = CreateFileA(tmp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
	if (out == INVALID_HANDLE_VALUE) return false;
	DWORD n = 0;
	const bool ok = WriteFile(out, bytes.data(), static_cast<DWORD>(bytes.size()), &n, nullptr) && n == bytes.size();
	CloseHandle(out);
	if (ok && MoveFileExA(tmp.c_str(), path.c_str(), MOVEFILE_WRITE_THROUGH)) return true;
	DeleteFileA(tmp.c_str());
	return false;
}

void Enqueue(const WarCaptureContext &ctx, const std::string &path, const std::string &digest, bool replay, bool freeAttachment)
{
	if (!ctx.actor || !ctx.lobby || ctx.startedAt <= 0 || digest.size() != 64 || digest == std::string(64, '0')) return;
	Json job = Json::MakeObject();
	job.Set("key", Json::MakeString(LeagueMatchKey(ctx.lobby, ctx.startedAt)));
	job.Set("media", Json::MakeString(replay ? "replay" : "screenshot"));
	job.Set("path", Json::MakeString(winpath::Utf8(winpath::Widen(path, CP_ACP))));
	job.Set("sha256", Json::MakeString(digest));
	job.Set("freeUnitAttachment", Json::MakeBool(freeAttachment));
	QueueWarReport(ctx.actor, job);
}
}

void SaveWarScreenshot(const WarCaptureContext &ctx, const std::string &png)
{
	if (!ctx.actor || !ctx.lobby || ctx.startedAt <= 0 || !WarMediaValid(png, false)) return;
	const std::string hash = HashString(png);
	const std::string file = Folder() + "WAR-" + std::to_string(ctx.startedAt) + "-" + hash.substr(0, 12) + ".png";
	if (!Store(file, png)) {
		LogW("match", "could not save the WAR CLANS result screen");
		return;
	}
	Enqueue(ctx, file, hash, false, false);
}

void SaveWarReplay(const WarCaptureContext &ctx, const std::string &path, bool freeAttachment)
{
	WIN32_FILE_ATTRIBUTE_DATA info = {};
	if (!GetFileAttributesExA(path.c_str(), GetFileExInfoStandard, &info) || info.nFileSizeHigh || !info.nFileSizeLow ||
			info.nFileSizeLow > kWarReplayLimit) {
		LogW("match", "the WAR CLANS replay is unavailable or too large for local history");
		return;
	}
	Enqueue(ctx, path, HashFile(path), true, freeAttachment);
}

namespace {
bool ReadRegular(const std::wstring &path, DWORD limit, std::string &bytes)
{
	HANDLE file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
		FILE_FLAG_SEQUENTIAL_SCAN | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
	if (file == INVALID_HANDLE_VALUE) return false;
	BY_HANDLE_FILE_INFORMATION info{};
	DWORD n = 0;
	if (GetFileInformationByHandle(file, &info) && !(info.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) &&
		info.nNumberOfLinks == 1 && !info.nFileSizeHigh && info.nFileSizeLow && info.nFileSizeLow <= limit) {
		bytes.resize(info.nFileSizeLow);
		if (!ReadFile(file, bytes.data(), static_cast<DWORD>(bytes.size()), &n, nullptr) || n != bytes.size()) bytes.clear();
	}
	CloseHandle(file);
	return !bytes.empty();
}
}

std::string LocalWarMedia(const std::string &key, bool replay, const Json &file, std::string &relative, int &length)
{
	const std::string root = winpath::GameDir() + (replay ? "\\Profiles\\" : "\\imperivm-resurrected\\Wars\\");
	const std::string prefix = winpath::Utf8(winpath::Widen(root, CP_ACP));
	const std::string pending = file.GetString("path"), sha = file.GetString("sha256");
	if (sha.size() != 64 || sha.find_first_not_of("0123456789abcdef") != std::string::npos || sha == std::string(64, '0')) return {};
	if (file.Get("path") && pending.compare(0, prefix.size(), prefix) != 0) return {};
	relative = file.Get("path") ? pending.substr(prefix.size()) : file.GetString("relative");
	const size_t colon = key.find(':');
	if (colon == std::string::npos || key.find_first_not_of("0123456789:") != std::string::npos ||
		relative.empty() || relative.size() >= MAX_PATH * 4 || relative.find('\0') != std::string::npos) return {};
	const std::string at = key.substr(colon + 1);
	// Match exactly the names produced by SpectatorSaveWarReplay and SaveWarScreenshot, including the collision suffix.
	if (replay) {
		const size_t slash = relative.find('\\');
		if (!slash || slash == std::string::npos || relative.find_first_of("/:*?\"<>|") != std::string::npos ||
			relative[slash - 1] == '.' || relative[slash - 1] == ' ') return {};
		const std::string stem = "WAR " + at + "-" + key.substr(0, colon);
		const std::string name = relative.substr(slash + 1);
		bool matches = name == stem + ".dmo";
		for (int i = 1; !matches && i < 100; ++i) matches = name == stem + "-" + std::to_string(i) + ".dmo";
		if (!matches) return {};
	} else if (relative != "WAR-" + at + "-" + sha.substr(0, 12) + ".png") return {};
	const std::wstring wide = winpath::Widen(relative, CP_UTF8);
	char local[MAX_PATH]{};
	if (wide.empty() || !WideCharToMultiByte(CP_ACP, 0, wide.c_str(), -1, local, MAX_PATH, nullptr, nullptr) ||
		winpath::Widen(local, CP_ACP) != wide) return {};
	const std::string suffix = local, path = root + suffix;
	if (path.size() >= MAX_PATH || (replay && !SaveLibValidName(suffix.substr(0, suffix.find('\\'))))) return {};
	const std::wstring full = winpath::Widen(path, CP_ACP);
	for (size_t pos = full.find(L'\\', winpath::Widen(winpath::GameDir(), CP_ACP).size() + 1);
		pos != std::wstring::npos; pos = full.find(L'\\', pos + 1)) {
		const DWORD attrs = GetFileAttributesW(full.substr(0, pos).c_str());
		if (attrs == INVALID_FILE_ATTRIBUTES || !(attrs & FILE_ATTRIBUTE_DIRECTORY) || (attrs & FILE_ATTRIBUTE_REPARSE_POINT)) return {};
	}
	if (replay) {
		// SpectatorSaveWarReplay already moves the original game-generated metadata with the recording.
		std::string text;
		Json side;
		if (!ReadRegular(full + L".mods.json", 16u << 20, text) || !Json::Parse(text, side) || !side.GetBool("online") ||
			side.GetFlag("freeUnitAttachment") != file.GetFlag("freeUnitAttachment") || file.GetFlag("freeUnitAttachment") < 0) return {};
	}
	std::string bytes;
	if (!ReadRegular(full, replay ? kWarReplayLimit : kWarPngLimit, bytes) || !WarMediaValid(bytes, replay) || HashString(bytes) != sha) return {};
	length = static_cast<int>(bytes.size());
	return path;
}
