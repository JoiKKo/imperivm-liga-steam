// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 THIONG
// Part of Imperivm Resurrected. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#include "check.h"
#include "core/version.h"
#include "mods/steamupdate.h"

int main()
{
	using namespace steamupdate;
	const std::string version = "1.0.2", sha(64, 'b'), notes = "Nueva versión\nSegunda línea";
	const std::string url = PatchUrl(version);
	CHECK(VersionValid(kVersion));
	CHECK(std::string(kVersion) == ModVersionText());
	CHECK(std::string(kReleaseTag) == std::string("imperivm-liga-steam/") + ModVersionText());
	constexpr unsigned resource[] = {IMPERIVM_VERSION_NUMBER};
	CHECK(std::to_string(resource[0]) + "." + std::to_string(resource[1]) + "." + std::to_string(resource[2]) == ModVersionText());
	CHECK(resource[3] == 0);
	CHECK(!VersionValid("01.0.2"));
	CHECK(!VersionValid("1.0.2-beta"));
	CHECK(!VersionValid("1.0"));
	CHECK(!VersionValid("1.0.10000"));
	CHECK(Valid(version, sha, 120, url, notes));
	CHECK(!Valid(version, sha, 120.5, url, notes));
	CHECK(!Valid(version, sha, -1, url, notes));
	CHECK(!Valid(version, sha, 128 * 1024 * 1024, url, notes));
	CHECK(!Valid(version, std::string(64, 'g'), 120, url, notes));
	CHECK(!Valid(version, sha, 120, PatchUrl("1.0.1"), notes));
	CHECK(!Valid(version, sha, 120, "https://example.com/file.zip", notes));
	CHECK(!Valid(version, sha, 120, url, notes + '\0'));
	CHECK(!Valid(version, sha, 120, url, notes + '\r'));
	CHECK(!Valid(version, sha, 120, url, notes + '\n'));
	CHECK(!Valid(version, sha, 120, url, std::string(8193, 'a')));
	CHECK(Message(version, sha, 120, url, notes) == "imperivm-liga-steam\n1.0.2\n" + sha + "\n120\n" + url + "\n" + notes);
	return test::Summary("steamupdate");
}
