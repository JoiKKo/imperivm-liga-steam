// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Imperivm Liga Steam contributors
// Part of Imperivm Liga Steam. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#include "core/telemetry.h"

#define NOMINMAX
#include <windows.h>

#include "core/sha256.h"

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

namespace telemetry {
namespace {
std::string DisplayName(const char *text)
{
	const int bytes = static_cast<int>(std::strlen(text));
	wchar_t wide[97] = {};
	const int n = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text, bytes, wide, 96);
	if (!n) return {};
	for (int i = 0; i < n; ++i) {
		const auto c = wide[i];
		if (c < 32 || (c >= 127 && c <= 159) || (c >= 0x2028 && c <= 0x202e) || (c >= 0x2066 && c <= 0x2069)) return {};
	}
	std::string out;
	for (; *text; ++text) {
		if (*text == '"' || *text == '\\') out += '\\';
		out += *text;
	}
	return out;
}
}

// The ticket survives a restart. Its local start time is not the host's shared room clock.
std::string MatchRef(uint64_t room, uint64_t started, int64_t rankedId)
{
	if (!enabled.load() || !room || (!started && rankedId <= 0)) return {};
	Sha256 sha;
	sha.Add((rankedId > 0 ? "ranked/" : "match/") + std::to_string(room) + "/" +
		(rankedId > 0 ? std::to_string(rankedId) : std::to_string(started)));
	const auto ref = sha.Hex().substr(0, 32);
	return ref == std::string(32, '0') ? "" : ref;
}

bool ValidKey(const char *text, size_t length) noexcept
{
	if (!text || std::strlen(text) != length) return false;
	for (size_t i = 0; i < length; ++i) {
		const char c = text[i];
		if ((c < '0' || c > '9') && (c < 'a' || c > 'f')) return false;
	}
	return true;
}

void Report::Freeze(unsigned turn, unsigned reload, const std::vector<SyncSnapshot> &history) noexcept
{
	if (flags & (Desync | Isolated)) return;
	tick = turn;
	generation = reload;
	for (auto i = history.rbegin(); i != history.rend() && samples < trail.size(); ++i) {
		if (i->tick < 0 || static_cast<unsigned>(i->tick) > tick) continue;
		if (samples && i->tick >= trail[samples - 1].tick) continue;
		trail[samples++] = *i;
	}
}

std::string Report::Encode(const std::string &id, const std::string &version, const std::string &build) const
{
	if (!ValidKey(id.c_str(), 32) || !ValidKey(build.c_str(), 12) || version.empty() || version.size() > 16 ||
		version.find_first_not_of("0123456789.") != std::string::npos) return {};
	const bool linked = ValidKey(attempt, 32);
	std::string out = "{\"schema\":2,\"id\":\"" + id + "\",\"attempt\":\"" + (linked ? std::string(attempt) : id) +
		"\",\"version\":\"" + version + "\",\"build\":\"" + build + "\"";
	auto field = [&](const char *name, unsigned value) {
		out += ",\"";
		out += name;
		out += "\":" + std::to_string(value);
	};
	out += ",\"started\":" + std::to_string(started);
	out += ",\"player\":\"" + (seat && shareName.load() ? DisplayName(player) : std::string()) + "\"";
	field("seat", seat);
	field("refusal", refusal);
	field("target", target);
	field("state", state);
	field("retries", retries);
	field("clock", clock);
	field("mode", static_cast<unsigned>(mode));
	field("role", static_cast<unsigned>(role));
	field("flags", flags);
	field("load", (std::min)(load, 600000u));
	field("gap", (std::min)(gap, 600000u));
	field("ping", (std::min)(ping, 60000u));
	field("fps", (std::min)(fps, 2000u));
	field("pauses", (std::min)(pauses, 255u));
	field("tick", tick);
	field("generation", generation);
	field("difference", difference);
	field("code", code);
	field("module", module);
	field("offset", offset);
	out += ",\"trail\":[";
	for (unsigned j = samples; j; --j) {
		const auto &s = trail[j - 1];
		if (j < samples) out += ',';
		out += "[" + std::to_string(s.tick);
		for (auto counter : s.counters) out += "," + std::to_string(counter);
		for (auto n : {s.turn, s.mask, s.speed, s.clock}) out += "," + std::to_string(n);
		out += "]";
	}
	return out + "]}";
}
}
