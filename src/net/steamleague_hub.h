// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 JoiKKo
// Part of Imperivm Liga Steam. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#pragma once
#include <cstdint>
#include <map>
#include <string>
#include <utility>
#include <vector>
#include "core/winpath.h"

enum class SteamHubStatus { Offline, Connecting, Ready, Retry, Full };
enum class SteamHubChannel { League, Rooms };

struct SteamHubLine {
	uint64_t id = 0, sender = 0;
	std::string name, text;
	int minute = 0;
};

struct SteamHubView {
	SteamHubStatus status = SteamHubStatus::Offline;
	int online = 0, duels = 0, teams = 0;
	std::vector<SteamHubLine> lines;
	bool sendFailed = false;
	uint64_t session = 0;
};

// The foreground tabs control presence and sending. Keep both feeds live on other multiplayer pages with browsing.
void SteamHubWatch(bool league, bool rooms = false, bool browsing = false, bool sendAllowed = true);
SteamHubView SteamHubState(SteamHubChannel channel = SteamHubChannel::League);
int SteamHubUnreadAfter(SteamHubChannel channel, uint64_t readThrough);
bool SteamHubSend(const std::string &text, SteamHubChannel channel = SteamHubChannel::League);

namespace steamhub {

inline constexpr int kMessageBytes = 240;
inline constexpr uint64_t kSendIntervalMs = 1000;

inline std::string Clean(const std::string &text)
{
	if (text.empty() || text.size() > 4096 || text.find('\0') != std::string::npos) return {};
	const auto wide = winpath::Widen(text, CP_UTF8);
	std::wstring clean;
	bool space = false;
	for (wchar_t c : wide) {
		// Keep each message on one logical line and prevent direction overrides from obscuring who sent it.
		if (c <= 0x20 || (c >= 0x7f && c <= 0xa0) || (c >= 0x2028 && c <= 0x202e) || (c >= 0x2066 && c <= 0x2069)) {
			space = !clean.empty();
			continue;
		}
		if (space) clean += L' ';
		space = false;
		clean += c;
	}
	std::string out = winpath::Utf8(clean);
	if (out.size() > kMessageBytes) {
		size_t cut = kMessageBytes;
		while (cut && (static_cast<unsigned char>(out[cut]) & 0xc0) == 0x80) --cut;
		if (cut && out[cut - 1] == ' ') --cut;
		out.resize(cut);
	}
	return out;
}

inline bool Append(SteamHubView &view, SteamHubLine line, uint64_t now, std::map<uint64_t, uint64_t> &last)
{
	if (!line.sender || !line.id || (!view.lines.empty() && line.id <= view.lines.back().id)) return false;
	const auto prev = last.find(line.sender);
	if (prev != last.end() && now - prev->second < kSendIntervalMs) return false;
	line.text = Clean(line.text);
	line.name = Clean(line.name);
	if (line.text.empty() || line.name.empty()) return false;
	if (last.size() >= 250) {
		for (auto it = last.begin(); it != last.end();) {
			if (now - it->second >= kSendIntervalMs) it = last.erase(it);
			else ++it;
		}
	}
	last[line.sender] = now;
	if (view.lines.size() >= 60) view.lines.erase(view.lines.begin());
	view.lines.push_back(std::move(line));
	return true;
}

}
