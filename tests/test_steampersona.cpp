// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Imperivm Liga Steam contributors
// Part of Imperivm Liga Steam. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#include "net/steamnet_internal.h"
#include "check.h"

#include <cstdint>
#include <deque>
#include <functional>
#include <string>
#include <utility>

namespace {
constexpr uint64_t kMember = 76561198000000005ull;
std::deque<std::function<void()>> jobs;
int64_t now = 0;
bool online = false;
std::string memberName = "[unknown]";
int large = 0, medium = 0, requests = 0, lookups = 0, decodes = 0;
}

namespace steamnet_impl {
SteamFns S;
SteamHandles g_steam;
int64_t SteamTickMs() { return now; }
void Post(std::function<void()> fn) { jobs.push_back(std::move(fn)); }
std::string Name(uint64 id)
{
	++lookups;
	return id == kMember ? memberName : "Player " + std::to_string(id);
}
}
bool SteamOnlineReady() { return online; }

namespace {
using namespace steamnet_impl;

void Run()
{
	while (!jobs.empty()) {
		auto fn = std::move(jobs.front());
		jobs.pop_front();
		fn();
	}
}

void FakeSteam()
{
	g_steam.friends = reinterpret_cast<ISteamFriends *>(&g_steam);
	S.SteamAPI_ISteamFriends_RequestUserInformation = [](ISteamFriends *, uint64, bool nameOnly) {
		CHECK(!nameOnly);
		++requests;
		return true;
	};
	S.SteamAPI_ISteamFriends_GetLargeFriendAvatar = [](ISteamFriends *, uint64) { return large; };
	S.SteamAPI_ISteamFriends_GetMediumFriendAvatar = [](ISteamFriends *, uint64) { return medium; };
	S.SteamAPI_SteamUtils_v011 = [] { return reinterpret_cast<ISteamUtils *>(&g_steam); };
	S.SteamAPI_ISteamUtils_GetImageSize = [](ISteamUtils *, int image, uint32 *w, uint32 *h) {
		*w = image == 3 ? 257 : 1;
		*h = 1;
		return true;
	};
	S.SteamAPI_ISteamUtils_GetImageRGBA = [](ISteamUtils *, int image, uint8 *p, int size) {
		if (size != 4) return false;
		++decodes;
		p[0] = 0x11;
		p[1] = 0x22;
		p[2] = static_cast<uint8>(image);
		p[3] = 0xff;
		return true;
	};
}

void LoadNonFriend()
{
	CHECK(SteamPersonaName(kMember).empty() && !SteamAvatar(kMember));
	online = true;
	CHECK(SteamPersonaName(0).empty() && !SteamAvatar(45) && jobs.empty());
	for (int i = 0; i < 200; ++i) {
		SteamAvatar(kMember);
		SteamPersonaName(kMember);
	}
	CHECK(jobs.size() == 1 && !requests && !lookups);
	Run();
	CHECK(requests == 1 && lookups == 1 && !decodes);
	CHECK(SteamPersonaName(kMember).empty() && !SteamAvatar(kMember) && jobs.empty());
	memberName = "Beñat";
	medium = 1;
	large = -1;
	now += 250;
	SteamPersonaName(kMember);
	Run();
	const auto photo = SteamAvatar(kMember);
	CHECK(SteamPersonaName(kMember) == memberName);
	CHECK(photo && !photo->large && photo->bgra[0] == 0xff112201u);
	now += 500;
	SteamAvatar(kMember);
	Run();
	CHECK(SteamAvatar(kMember) == photo && decodes == 1 && requests == 1);
	large = 2;
	now += 1000;
	SteamPersonaName(kMember);
	Run();
	auto full = SteamAvatar(kMember);
	CHECK(full && full->large && full->bgra[0] == 0xff112202u && decodes == 2);
	memberName = "New name";
	now += 120000;
	SteamPersonaName(kMember);
	Run();
	CHECK(SteamPersonaName(kMember) == memberName && SteamAvatar(kMember) == full && decodes == 2);
}

void BadOrMissingAvatar()
{
	large = 3;
	SteamAvatar(kMember + 1);
	Run();
	CHECK(!SteamAvatar(kMember + 1) && decodes == 2);
	large = medium = 0;
	for (int i = 0; i < 600; ++i) {
		SteamAvatar(kMember + 2);
		Run();
		now += 16;
	}
	CHECK(!SteamPersonaName(kMember + 2).empty() && !SteamAvatar(kMember + 2));
	CHECK(requests == 2);
}

void ScrollDirectory()
{
	large = 2;
	for (int i = 0; i < 1000; ++i) SteamPersonaName(kMember + 100 + i);
	CHECK(jobs.size() == 8);
	Run();
	const auto retained = SteamAvatar(kMember);
	for (int i = 0; i < 160; ++i) {
		now += 10;
		SteamAvatar(kMember + 2000 + i);
		Run();
	}
	CHECK(retained && retained->bgra[0] == 0xff112202u);
	CHECK(!SteamAvatar(kMember) && jobs.size() == 1);
	Run();
	CHECK(SteamAvatar(kMember) && SteamPersonaName(kMember) == memberName);
}

void MediumOnlyAndRemovedAvatar()
{
	S.SteamAPI_ISteamFriends_GetLargeFriendAvatar = nullptr;
	medium = 1;
	SteamAvatar(kMember);
	now += 120000;
	SteamAvatar(kMember);
	Run();
	const auto avatar = SteamAvatar(kMember);
	CHECK(avatar && avatar->large && avatar->bgra[0] == 0xff112201u);
	medium = 0;
	now += 120000;
	for (int i = 0; i < 7; ++i) {
		SteamAvatar(kMember);
		Run();
		now += 8000;
	}
	CHECK(!SteamAvatar(kMember) && SteamPersonaName(kMember) == memberName && jobs.empty());
}
}

int main()
{
	FakeSteam();
	LoadNonFriend();
	BadOrMissingAvatar();
	ScrollDirectory();
	MediumOnlyAndRemovedAvatar();
	return test::Summary("steampersona");
}
