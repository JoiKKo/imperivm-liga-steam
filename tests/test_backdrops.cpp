// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 THIONG
// Part of Imperivm Resurrected. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#define NOMINMAX
#include "check.h"

#include <cstdint>
#include <set>
#include <string>
#include <vector>

#include "ui/backdrops.h"
#include "ui/brandart.h"

namespace {
std::wstring missing;
std::wstring last;
int reads = 0;
bool mapMissing = false;
}

namespace ui {
std::wstring BrandFile(const wchar_t *name)
{
	return name;
}

bool LoadPicture(const std::wstring &file, Picture &out)
{
	reads++;
	last = file;
	const bool map = file == L"backdrop-map.jpg";
	if (file == missing || (map && mapMissing)) return false;
	out.w = 8;
	out.h = 4;
	out.px.assign(32, map ? 0xff123456 : 0xffffffff);
	return true;
}
}

int main()
{
	using namespace ui;
	std::vector<uint32_t> out(64, 0);
	CHECK(!PaintMenuBackdrop(nullptr, 8, 8, BackdropId::Options));
	CHECK(!PaintMenuBackdrop(out.data(), 0, 8, BackdropId::Options));
	CHECK(!PaintMenuBackdrop(out.data(), 8, 8, BackdropId::Count));
	CHECK_EQ(reads, 0);
	std::set<std::wstring> files;
	for (int i = 1; i < static_cast<int>(BackdropId::Count); i++) {
		const auto id = static_cast<BackdropId>(i);
		CHECK(PaintMenuBackdrop(out.data(), 8, 8, id));
		CHECK(last.find(L"scenes\\") == 0);
		CHECK(files.insert(last).second);
		CHECK(PaintMenuBackdrop(out.data(), 8, 8, id));
		CHECK_EQ(reads, i);
		if (id == BackdropId::Editor || id == BackdropId::Tutorial) {
			CHECK(out[0] < out[7]);
			CHECK_EQ(out[0] >> 24, 255u);
		} else {
			CHECK(out[0] < out[32]);
			CHECK_EQ(out[0], out[56]);
		}
	}
	CHECK_EQ(static_cast<int>(files.size()), 21);
	CHECK(PaintMenuBackdrop(out.data(), 4, 2, BackdropId::Rooms));
	CHECK(last == L"scenes\\01-buscador.jpg");
	CHECK(PaintMenuBackdrop(out.data(), 8, 8, BackdropId::Teams));
	CHECK(last == L"scenes\\08-liga-2v2.jpg");

	missing = L"scenes\\02-opciones.jpg";
	CHECK(PaintMenuBackdrop(out.data(), 8, 8, BackdropId::Options));
	CHECK_EQ(out[0], 0x123456u);
	const int count = reads;
	CHECK(PaintMenuBackdrop(out.data(), 8, 8, BackdropId::Options));
	CHECK_EQ(reads, count);
	missing = L"scenes\\10-editor.jpg";
	out[0] = 42;
	CHECK(!PaintMenuBackdrop(out.data(), 8, 8, BackdropId::Editor));
	CHECK_EQ(out[0], 42u);
	CHECK(PaintMenuBackdrop(out.data(), 8, 8, BackdropId::Controls));
	mapMissing = true;
	out[0] = 17;
	CHECK(!PaintMenuBackdrop(out.data(), 8, 8, BackdropId::Options));
	CHECK_EQ(out[0], 17u);
	return test::Summary("backdrops");
}
