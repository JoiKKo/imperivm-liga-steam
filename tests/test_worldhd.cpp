// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 THIONG
// Part of Imperivm Liga Steam. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#include "game/worldhd.h"
#include "game/worldsprites.h"
#include "check.h"
#include "miniz.h"

#include <cstring>

namespace {
void Write(const char *file, const std::vector<uint8_t> &data)
{
	std::ofstream out(file, std::ios::binary);
	CHECK(out.write(reinterpret_cast<const char *>(data.data()), data.size()).good());
}

void TestFile(const char *file)
{
	const std::vector<uint8_t> packed = {'a'};
	const uint64_t hash = WorldHd::Fingerprint(packed);
	CHECK(hash == 0xaf63dc4c8601ec8cull);
	std::vector<uint8_t> data(44 + 32, 0), pixels;
	std::memcpy(data.data(), "IRHD0001", 8);
	data[8] = 1;
	std::memcpy(data.data() + 12, &hash, 8);
	data[20] = data[24] = data[28] = data[32] = 1;
	data[36] = 44;
	data[45] = 255;
	const uint32_t crc = mz_crc32(MZ_CRC32_INIT, data.data() + 44, 32);
	std::memcpy(data.data() + 40, &crc, 4);
	Write(file, data);
	{
		WorldHd art(file);
		CHECK(art.Count() == 1);
		const uint32_t offset = art.Match(1, 1, 1, packed);
		CHECK(offset == 44);
		CHECK(!art.Match(1, 1, 7, packed));
		CHECK(!art.Match(2, 1, 1, packed));
		CHECK(!art.Match(1, 1, 1, {'b'}));
		CHECK(!art.Read(1, 1, 1, packed, pixels, offset + 1));
		CHECK(pixels.empty());
		CHECK(!art.Read(1, 1, 7, packed, pixels));
		CHECK(!art.Read(2, 1, 1, packed, pixels));
		CHECK(!art.Read(1, 1, 1, {'b'}, pixels));
		CHECK(art.Read(1, 1, 1, packed, pixels, offset));
		CHECK(pixels.size() == 32 && pixels[0] == 0 && pixels[1] == 255);
	}
	data.back()++;
	Write(file, data);
	{
		WorldHd art(file);
		CHECK(art.Match(1, 1, 1, packed) == 44);
		CHECK(!art.Read(1, 1, 1, packed, pixels, 44));
	}
	data[36] = 12;
	Write(file, data);
	CHECK(WorldHd(file).Count() == 0);
	data[36] = 44;
	data.pop_back();
	Write(file, data);
	CHECK(WorldHd(file).Count() == 0);
	data.resize(10);
	Write(file, data);
	CHECK(WorldHd(file).Count() == 0);
}

void TestUpgrade()
{
	WorldAtlasCell native;
	native.w = 33;
	native.h = 52;
	native.page = 3;
	WorldSpriteBlob b;
	b.cell = native;
	b.cell.hd = true;
	b.cell.page = 6;
	b.generation = 1;
	b.result = 0;
	CHECK(!b.Upgrade(native, 1));
	b.result = -1;
	CHECK(!b.Upgrade(native, 1));
	b.result = 1;
	CHECK(!b.Upgrade(native, 2));
	b.cell.texels = kWorldTexelsMask;
	CHECK(!b.Upgrade(native, 1));
	CHECK(!native.hd && native.page == 3 && native.Stride() == 33);
	b.cell.texels = kWorldTexelsIndexed;
	CHECK(b.Upgrade(native, 1));
	CHECK(native.hd && native.page == 6 && native.Stride() == 297);
	CHECK(!b.Upgrade(native, 1));
}
}

int main()
{
	CHECK(WorldPreloadPages(0, true) == 0 && WorldHdPages(0) == 0);
	CHECK(WorldPreloadPages(96, false) == 48 && WorldPreloadPages(96, true) == 60);
	CHECK(WorldHdPages(96) == 84);
	for (int room = kWorldAtlasArrayPages; room <= kWorldAtlasPages; room += kWorldAtlasArrayPages) {
		CHECK(WorldPreloadPages(room, false) <= WorldPreloadPages(room, true));
		CHECK(WorldPreloadPages(room, true) < WorldHdPages(room));
		CHECK(WorldHdPages(room) < room);
	}
	TestUpgrade();
	WorldAtlasCell c;
	c.w = 33;
	c.h = 52;
	CHECK(c.Stride() == 33 && c.Rows() == 52);
	c.hd = true;
	CHECK(c.Stride() == 297 && c.Rows() == 208);
	c.texels = kWorldTexelsMask;
	CHECK(c.Stride() == 137 && c.NativeStride() == 5 && c.Rows() == 208);
	c.hd = false;
	CHECK(c.Stride() == 5 && c.Rows() == 52);
	char dir[MAX_PATH] = {}, file[MAX_PATH] = {};
	if (!GetTempPathA(MAX_PATH, dir) || !GetTempFileNameA(dir, "ihd", 0, file)) return 1;
	TestFile(file);
	CHECK(DeleteFileA(file));
	CHECK(WorldHd(file).Count() == 0);
	return test::Summary("worldhd");
}
