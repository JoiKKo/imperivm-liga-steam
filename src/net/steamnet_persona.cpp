// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Imperivm Liga Steam contributors
// Part of Imperivm Liga Steam. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#include "net/steamnet_internal.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

namespace {
using namespace steamnet_impl;

struct Persona {
	std::string name;
	std::shared_ptr<const OnlineAvatar> avatar;
	int image = 0;
	int64_t seen = 0, next = 0;
	size_t attempt = 0;
	bool queued = false;
};

// A fast scroll through all clans must neither keep every 184 px image nor fill the networking queue.
constexpr size_t kCapacity = 128, kBurst = 8;
constexpr std::array<int, 6> kPollMs = {250, 500, 1000, 2000, 4000, 8000};
std::mutex g_personaLock;
std::map<uint64_t, Persona> g_people;
size_t g_pending = 0;

std::shared_ptr<const OnlineAvatar> DecodeAvatar(int image, bool large)
{
	ISteamUtils *utils = S.SteamAPI_SteamUtils_v011();
	uint32 w = 0, h = 0;
	if (!utils || !S.SteamAPI_ISteamUtils_GetImageSize(utils, image, &w, &h) || !w || !h || w > 256 || h > 256) return {};
	std::vector<uint8_t> rgba(w * h * 4);
	if (!S.SteamAPI_ISteamUtils_GetImageRGBA(utils, image, rgba.data(), static_cast<int>(rgba.size()))) return {};
	auto a = std::make_shared<OnlineAvatar>();
	a->large = large;
	a->width = static_cast<int>(w);
	a->height = static_cast<int>(h);
	a->bgra.resize(w * h);
	for (size_t i = 0; i < a->bgra.size(); ++i) {
		const uint8_t *p = &rgba[i * 4];
		a->bgra[i] = (static_cast<uint32_t>(p[3]) << 24) | (p[0] << 16) | (p[1] << 8) | p[2];
	}
	return a;
}

void ReadPersona(uint64_t id, int previousImage, bool first)
{
	auto name = Name(id);
	if (name == "[unknown]" || name == std::to_string(id)) name.clear();
	const auto largeAvatar = S.SteamAPI_ISteamFriends_GetLargeFriendAvatar;
	const int large = largeAvatar ? largeAvatar(g_steam.friends, id) : 0;
	const int image = large > 0 ? large : S.SteamAPI_ISteamFriends_GetMediumFriendAvatar(g_steam.friends, id);
	if (first && (name.empty() || !image)) S.SteamAPI_ISteamFriends_RequestUserInformation(g_steam.friends, id, false);
	// Steam returns -1 while the large avatar is pending. Reuse the medium image until its handle changes.
	const auto picture = image > 0 && image != previousImage ? DecodeAvatar(image, large > 0 || !largeAvatar) : nullptr;

	std::lock_guard<std::mutex> lock(g_personaLock);
	auto &entry = g_people.at(id);
	--g_pending;
	entry.queued = false;
	if (picture) {
		entry.avatar = picture;
		entry.image = image;
	}
	entry.name = std::move(name);
	const bool ready = !entry.name.empty() && entry.avatar && (large > 0 || !largeAvatar) && entry.image == image;
	const int64_t now = SteamTickMs();
	if (!ready && entry.attempt < kPollMs.size()) entry.next = now + kPollMs[entry.attempt++];
	else {
		if (!image) {
			entry.avatar.reset();
			entry.image = 0;
		}
		entry.next = now + (ready ? 120000 : 30000);
		entry.attempt = 0;
	}
}

std::shared_ptr<const OnlineAvatar> Lookup(uint64_t id, std::string *name)
{
	constexpr uint64_t kIndividual = 76561197960265728ull;
	if (id <= kIndividual || id > kIndividual + UINT32_MAX || !SteamOnlineReady() || !g_steam.friends) return {};
	const int64_t now = SteamTickMs();
	std::unique_lock<std::mutex> lock(g_personaLock);
	auto it = g_people.find(id);
	if (it == g_people.end()) {
		if (g_pending >= kBurst) return {};
		if (g_people.size() >= kCapacity) {
			auto oldest = std::min_element(g_people.begin(), g_people.end(), [](const auto &a, const auto &b) {
				if (a.second.queued != b.second.queued) return !a.second.queued;
				return a.second.seen < b.second.seen;
			});
			g_people.erase(oldest);
		}
		it = g_people.try_emplace(id).first;
	}
	auto &entry = it->second;
	entry.seen = now;
	if (name) *name = entry.name;
	auto avatar = entry.avatar;
	if (!entry.queued && now >= entry.next && g_pending < kBurst) {
		entry.queued = true;
		++g_pending;
		const int image = entry.image;
		const bool first = !entry.attempt;
		lock.unlock();
		Post([id, image, first] { ReadPersona(id, image, first); });
	}
	return avatar;
}

}

std::string SteamPersonaName(uint64_t id)
{
	std::string name;
	Lookup(id, &name);
	return name;
}

std::shared_ptr<const OnlineAvatar> SteamAvatar(uint64_t id)
{
	return Lookup(id, nullptr);
}
