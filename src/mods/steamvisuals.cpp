// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 THIONG
// Part of Imperivm Resurrected. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#include "mods/steamvisuals.h"

#define NOMINMAX
#include <windows.h>
#include <algorithm>
#include <cstdint>
#include <string>
#include <vector>

#include "core/sha256.h"
#include "core/zipfile.h"
#include "mods/steamupdate.h"

namespace steamvisuals {
namespace {

// Bound to the signed DLL, independent of any unsigned metadata on the release.
struct Pack {
	const char *archive;
	uint64_t bytes;
	const char *sha;
	std::vector<std::string> files;
};

const Pack kArt = {
	"liga-fondos.zip", 16460465, "9abc250c53f9740d290b3e5d591dcf34dc8bd6e437e0ba35bbc0fa25d71f87b1",
	{
		"brand\\scenes\\01-buscador.jpg", "brand\\scenes\\02-crear.jpg", "brand\\scenes\\02-opciones.jpg",
		"brand\\scenes\\03-publica.jpg", "brand\\scenes\\03-sala.jpg", "brand\\scenes\\04-batallas.jpg",
		"brand\\scenes\\04-contrasena.jpg", "brand\\scenes\\05-amigos.jpg", "brand\\scenes\\05-conquista.jpg",
		"brand\\scenes\\06-escaramuza.jpg", "brand\\scenes\\06-red-local.jpg", "brand\\scenes\\07-liga-1v1.jpg",
		"brand\\scenes\\07-partidas.jpg", "brand\\scenes\\08-liga-2v2.jpg", "brand\\scenes\\08-perfil.jpg",
		"brand\\scenes\\09-contenido.jpg", "brand\\scenes\\10-editor.jpg", "brand\\scenes\\11-tutorial.jpg",
		"brand\\scenes\\12-creditos.jpg", "brand\\scenes\\13-controles.jpg", "brand\\scenes\\14-ajustes-partida.jpg",
		"currentlang\\menubackground.bmp"
	}
};
bool Exists(const std::string &path)
{
	return GetFileAttributesA(path.c_str()) != INVALID_FILE_ATTRIBUTES;
}

bool Needed(const std::string &dir, const Pack &pack)
{
	return std::any_of(pack.files.begin(), pack.files.end(), [&](const std::string &file) {
		const DWORD attr = GetFileAttributesA((dir + "\\" + file).c_str());
		return attr == INVALID_FILE_ATTRIBUTES || (attr & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT));
	});
}

bool EnsureFolder(const std::string &path)
{
	if (!CreateDirectoryA(path.c_str(), nullptr) && GetLastError() != ERROR_ALREADY_EXISTS) return false;
	const DWORD attr = GetFileAttributesA(path.c_str());
	return attr != INVALID_FILE_ATTRIBUTES && (attr & FILE_ATTRIBUTE_DIRECTORY) && !(attr & FILE_ATTRIBUTE_REPARSE_POINT);
}

struct Stage {
	std::string dir;
	const Pack &pack;

	~Stage()
	{
		DeleteFileA((dir + "\\pack.zip").c_str());
		for (const auto &name : pack.files) DeleteFileA((dir + "\\" + name).c_str());
		for (const auto *sub : {"\\brand\\scenes", "\\brand", "\\currentlang", ""}) RemoveDirectoryA((dir + sub).c_str());
	}
};

bool Publish(const std::string &from, const std::string &to)
{
	for (int attempt = 0; ; ++attempt) {
		if (MoveFileExA(from.c_str(), to.c_str(), MOVEFILE_WRITE_THROUGH)) return true;
		const DWORD e = GetLastError();
		if (e == ERROR_FILE_EXISTS || e == ERROR_ALREADY_EXISTS) {
			const DWORD attr = GetFileAttributesA(to.c_str());
			return attr != INVALID_FILE_ATTRIBUTES && !(attr & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT));
		}
		if (attempt == 6 || (e != ERROR_SHARING_VIOLATION && e != ERROR_LOCK_VIOLATION)) return false;
		Sleep(40u << attempt);
	}
}

Result InstallPack(const std::string &dir, const Pack &pack, const Fetch &fetch)
{
	const std::string temp = dir + "\\.visuals-" + std::to_string(GetCurrentProcessId()) + "-" + std::to_string(GetTickCount64());
	if (!CreateDirectoryA(temp.c_str(), nullptr)) return Result::WriteFailed;
	Stage stage{temp, pack};
	const std::string url = std::string("https://github.com/JoiKKo/imperivm-liga-steam/releases/download/v") +
		steamupdate::kVersion + "/" + pack.archive;
	const std::string zip = temp + "\\pack.zip";
	if (!fetch(url, zip, pack.bytes)) return Result::DownloadFailed;
	if (HashFile(zip) != pack.sha || !ZipExtract(zip, temp, {pack.files.size(), 64ull << 20}).empty()) return Result::InvalidPack;
	for (const auto &name : pack.files) {
		if (!Exists(temp + "\\" + name)) return Result::InvalidPack;
	}
	if (!EnsureFolder(dir + "\\brand") || !EnsureFolder(dir + "\\brand\\scenes") ||
		!EnsureFolder(dir + "\\currentlang")) return Result::WriteFailed;
	if (!Needed(dir, pack)) return Result::Complete;
	for (const auto &name : pack.files) {
		const std::string dest = dir + "\\" + name;
		const DWORD attr = GetFileAttributesA(dest.c_str());
		if (attr != INVALID_FILE_ATTRIBUTES) {
			if (attr & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) return Result::WriteFailed;
			continue;
		}
		if (!Publish(temp + "\\" + name, dest)) return Result::WriteFailed;
	}
	return Result::Complete;
}

}

bool Missing(const std::string &game)
{
	const std::string dir = game + "\\imperivm-resurrected";
	return Needed(dir, kArt);
}

Result Restore(const std::string &game, const Fetch &fetch)
{
	const std::string dir = game + "\\imperivm-resurrected";
	if (!EnsureFolder(dir)) return Result::WriteFailed;
	if (!Needed(dir, kArt)) return Result::Complete;
	return InstallPack(dir, kArt, fetch);
}
}
