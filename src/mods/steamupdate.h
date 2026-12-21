// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 THIONG
// Part of Imperivm Resurrected. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#pragma once

#include <string>

#include "core/version_info.h"

namespace steamupdate {
inline constexpr char kReleaseTag[] = "imperivm-liga-steam/" IMPERIVM_VERSION_TEXT;
inline constexpr const char *kVersion = kReleaseTag + sizeof("imperivm-liga-steam/") - 1;
inline constexpr char kPublicKeyHex[] = "1a07954e319d97c941d4c940a769a0df2d7da78edde1d9e453cf2b6ba346f49f3c633730b6929c9428c193a9496d983bad3b3534b552cb0af28f95d578dedf02";
inline constexpr char kRelease[] = "https://github.com/JoiKKo/imperivm-liga-steam/releases/latest";
inline constexpr char kManifest[] = "https://github.com/JoiKKo/imperivm-liga-steam/releases/latest/download/version.json";

inline bool VersionValid(const std::string &v)
{
	size_t i = 0;
	for (int part = 0; part < 3; ++part) {
		if (part && (i == v.size() || v[i++] != '.')) return false;
		const size_t start = i;
		while (i < v.size() && v[i] >= '0' && v[i] <= '9') ++i;
		if (i == start || i - start > 4 || (i - start > 1 && v[start] == '0')) return false;
	}
	return i == v.size();
}

inline std::string PatchUrl(const std::string &version)
{
	return "https://github.com/JoiKKo/imperivm-liga-steam/releases/download/v" + version + "/imperivm-liga-steam-" + version + ".zip";
}

inline bool Valid(const std::string &version, const std::string &sha, double bytes, const std::string &url, const std::string &notes)
{
	return VersionValid(version) && url == PatchUrl(version) && sha.size() == 64 &&
		sha.find_first_not_of("0123456789abcdef") == std::string::npos && bytes > 0 && bytes < 128 * 1024 * 1024 &&
		bytes == static_cast<unsigned>(bytes) && notes.size() <= 8192 && notes.find_first_of("\r\0", 0, 2) == std::string::npos &&
		(notes.empty() || notes.back() != '\n');
}

inline std::string Message(const std::string &version, const std::string &sha, unsigned long long bytes, const std::string &url, const std::string &notes)
{
	return "imperivm-liga-steam\n" + version + "\n" + sha + "\n" + std::to_string(bytes) + "\n" + url + "\n" + notes;
}
}
