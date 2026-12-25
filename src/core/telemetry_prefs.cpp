// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Imperivm Liga Steam contributors
// Part of Imperivm Liga Steam. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#include <windows.h>

#include "core/sha256.h"
#include "core/telemetry_prefs.h"
#include "core/telemetry_target.h"

namespace telemetry {
namespace {
std::string ScopeOf(const std::string &value, const char *project)
{
	const std::string prefix = std::string(project) + "+name.";
	if (!*project || value.size() != prefix.size() + 32 || value.compare(0, prefix.size(), prefix)) return {};
	const auto scope = value.substr(prefix.size());
	return scope.find_first_not_of("0123456789abcdef") == std::string::npos ? scope : "";
}
}

// Local only. A second Steam account on the same PC must opt in separately.
std::string NameScope(uint64_t account)
{
	if (!account) return {};
	Sha256 sha;
	sha.Add("liga/diagnostics/name/" + std::to_string(account));
	const auto scope = sha.Hex().substr(0, 32);
	return scope == std::string(32, '0') ? "" : scope;
}

bool NameAllowed(const std::string &scope, uint64_t account)
{
	return !scope.empty() && scope == NameScope(account);
}

Sharing ReadSharing(const std::string &path, const char *project)
{
	char value[64] = {};
	GetPrivateProfileStringA("Telemetry", "ConsentFor", "?", value, sizeof(value), path.c_str());
	// Older builds wrote an empty value for off. Only an absent key gets the connected default.
	if (*project && std::string(value) == "?") {
		GetPrivateProfileStringA("Telemetry", "ConsentFor", "", value, sizeof(value), path.c_str());
		if (!*value) return Sharing::DefaultOn;
	}
	return std::string(value) == ConsentTarget(project) || !ScopeOf(value, project).empty()
		? Sharing::On : Sharing::Off;
}

std::string ReadNameScope(const std::string &path, const char *project)
{
	char value[64] = {};
	GetPrivateProfileStringA("Telemetry", "ConsentFor", "", value, sizeof(value), path.c_str());
	return ScopeOf(value, project);
}

bool WriteSharing(const std::string &path, const char *project, bool share, const std::string &scope)
{
	std::string value = share ? ConsentTarget(project) : "off";
	if (share && !scope.empty() && *project) value += "+name." + scope;
	return WritePrivateProfileStringA("Telemetry", "ConsentFor", value.c_str(), path.c_str()) != FALSE;
}
}
