// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Imperivm Liga Steam contributors
// Part of Imperivm Liga Steam. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.

#include "check.h"

#include <cstring>
#include <string>

#include "core/replayfile.h"

int main()
{
	using namespace replay;
	const uint32_t build = 0x12800;
	CHECK(Header(kMagic, build, 4, build) == Status::Ready);
	CHECK(Header(kMagic, build - 1, 4, build) == Status::WrongVersion);
	CHECK(Header(kMagic, build, 3, build) == Status::WrongType);
	CHECK(Header(0, build, 4, build) == Status::Damaged);

	std::string raw("gsxv");
	raw.resize(128);
	CHECK(Container(raw, raw.size()));
	CHECK(!Container(raw.substr(0, 11), 128));
	CHECK(!Container(raw.substr(0, 12), 127));
	CHECK(!Container("not a recording", 10000));
	CHECK(!BlockDirectory(raw, raw.size()));

	// Offsets and sizes from a three-block saved game. Only the directory is needed.
	std::string data(26, '\0');
	data.replace(0, 4, "LZIS");
	auto put = [&](size_t at, uint32_t value) { std::memcpy(&data[at], &value, sizeof(value)); };
	put(4, 289771);
	put(8, kBlockSize);
	data[12] = 2;
	put(14, 26);
	put(18, 35995);
	put(22, 72232);
	CHECK(Container(data, 79993));
	CHECK(!BlockDirectory(data, 79993, 25));
	for (size_t n = 0; n < data.size(); ++n) CHECK(!Container(data.substr(0, n), 79993));
	CHECK(!Container(data, 72233));
	put(22, 35995);
	CHECK(!Container(data, 79993));
	put(22, 35994);
	CHECK(!Container(data, 79993));
	put(22, 72232);
	put(14, 28);
	CHECK(!Container(data, 79993));
	put(14, 26);
	put(4, 0xffffffffu);
	CHECK(!Container(data, 79993));
	put(4, 289771);
	data[12] = 0;
	CHECK(!Container(data, 79993));
	return test::Summary("replayfile");
}
