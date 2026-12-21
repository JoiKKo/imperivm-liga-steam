// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 THIONG
// Part of Imperivm Resurrected. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#include "check.h"
#include "mods/steamvisuals.h"

int main(int argc, char **argv)
{
	using namespace steamvisuals;
	const std::string game = test::TempDir("steamvisuals");
	const std::string dir = game + "\\imperivm-resurrected";
	const std::string first = dir + "\\brand\\scenes\\01-buscador.jpg";
	const std::string menu = dir + "\\currentlang\\menubackground.bmp";
	const std::string unit = dir + "\\RHastatus-x4.irhd";
	test::WriteFile(first, "custom background");
	test::WriteFile(game + "\\imperivm-mod.ini", "custom settings");
	CHECK(Missing(game));
	int calls = 0;
	auto stub = [&](const std::string &, const std::string &path, uint64_t) {
		++calls;
		test::WriteFile(path, "incomplete");
		return calls == 2;
	};
	CHECK(Restore(game, stub) == Result::DownloadFailed);
	CHECK(Restore(game, stub) == Result::InvalidPack);
	CHECK(calls == 2 && !test::Exists(menu) && !test::Exists(unit));
	CHECK(test::ReadFile(first) == "custom background");

	// Opt-in release check using the exact ZIPs, also usable on a machine without Steam.
	if (argc == 2) {
		auto fetch = [&](const std::string &url, const std::string &path, uint64_t bytes) {
			++calls;
			CHECK(url.find("https://github.com/JoiKKo/imperivm-liga-steam/releases/download/") == 0);
			CHECK(bytes == 16460465);
			const std::string file = std::string(argv[1]) + "\\" + url.substr(url.rfind('/') + 1);
			return CopyFileA(file.c_str(), path.c_str(), TRUE) != 0;
		};
		calls = 0;
		CHECK(Restore(game, fetch) == Result::Complete && calls == 1);
		CHECK(!Missing(game) && test::Exists(menu) && !test::Exists(unit));
		CHECK(test::ReadFile(first) == "custom background");
		CHECK(Restore(game, fetch) == Result::Complete && calls == 1);
		test::WriteFile(unit, "existing user file");
		CHECK(DeleteFileA(menu.c_str()));
		CHECK(Restore(game, fetch) == Result::Complete && calls == 2);
		CHECK(!Missing(game) && test::Exists(menu));
		CHECK(test::ReadFile(unit) == "existing user file");
	}
	CHECK(test::ReadFile(game + "\\imperivm-mod.ini") == "custom settings");
	CHECK(!test::Exists(game + "\\winmm.dll") && !test::Exists(game + "\\steam_api.dll"));
	test::RemoveTree(game);
	return test::Summary("steamvisuals");
}
