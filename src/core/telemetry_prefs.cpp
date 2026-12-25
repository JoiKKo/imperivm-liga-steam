// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Imperivm Liga Steam contributors
// Part of Imperivm Liga Steam. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#include <windows.h>

#include "core/telemetry_prefs.h"
#include "core/telemetry_target.h"

namespace telemetry {
Sharing ReadSharing(const std::string &path, const char *project)
{
	char value[64] = {};
	GetPrivateProfileStringA("Telemetry", "ConsentFor", "?", value, sizeof(value), path.c_str());
	// Older builds wrote an empty value for off. Only an absent key gets the connected default.
	if (*project && std::string(value) == "?") {
		GetPrivateProfileStringA("Telemetry", "ConsentFor", "", value, sizeof(value), path.c_str());
		if (!*value) return Sharing::DefaultOn;
	}
	return std::string(value) == ConsentTarget(project) ? Sharing::On : Sharing::Off;
}

bool WriteSharing(const std::string &path, const char *project, bool share)
{
	return WritePrivateProfileStringA("Telemetry", "ConsentFor", share ? ConsentTarget(project) : "off", path.c_str()) != FALSE;
}
}
