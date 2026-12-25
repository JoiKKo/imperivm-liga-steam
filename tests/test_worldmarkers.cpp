// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 THIONG
// Part of Imperivm Liga Steam. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#define NOMINMAX
#include "check.h"

#include <cstring>

#include "game/classicfog.h"
#include "game/supplyroutes.h"
#include "game/unitroutes.h"
#include "game/worldcontour.h"
#include "game/worldfog.h"
#include "game/worldmarkers.h"
#include "game/worldobjects.h"
#include "game/worldterrain.h"
#include "game/worldwildlife.h"
#include "game/worldzoom.h"

static void CheckTerrainCoverage()
{
	WorldNearCoverage coverage;
	WorldNearPiece piece;
	piece.build = 7;
	constexpr uint16_t unwritten = 0xffff;
	std::vector<uint16_t> pixels(kWorldNearW * kWorldNearH, 0x1234);
	piece.SetPixels(pixels, unwritten);
	CHECK(piece.opaque && piece.texels[0] == 0x9234);
	std::vector<WorldLandStrip> strips;
	for (int y = -1; y < 1; y++) {
		for (int x = -2; x < 2; x++) {
			piece.slot = static_cast<int>(strips.size());
			piece.x = x * kWorldNearW;
			piece.y = y * kWorldNearH;
			strips.push_back({static_cast<float>(piece.x), static_cast<float>(piece.y), kWorldNearW, kWorldNearH, static_cast<float>(piece.slot)});
			coverage.Uploaded(piece);
		}
	}
	const float cam[] = {0.512f, 128, 512, 0.512f};
	const auto covers = [&] { return coverage.Covers(cam, 0, 0, 256, 1024); };
	CHECK(!covers());
	coverage.SetFrame(7, strips, strips.size());
	CHECK(covers());
	// Live pan, a changed zoom and the two pixels reserved for projection and snapping.
	const float moved[] = {0.512f, 132, 512, 0.512f}, zoomed[] = {0.512f, 128, 512, 0.5f};
	CHECK(!coverage.Covers(moved, 0, 0, 256, 1024));
	CHECK(!coverage.Covers(zoomed, 0, 0, 256, 1024));
	CHECK(!coverage.Covers(cam, 0, 0, 258, 1024));
	CHECK(!coverage.Covers(cam, 0, 0, 256, 1035));
	CHECK(!coverage.Covers(cam, 0, 0, 0, 0));
	const float snapped[] = {1, 0, 0, 1};
	CHECK(coverage.Covers(snapped, 0, 0, 254, 1022));
	CHECK(!coverage.Covers(snapped, 0, 0, 255, 1022));

	for (size_t i = 0; i < strips.size(); i++) {
		auto partial = strips;
		partial.erase(partial.begin() + i);
		coverage.SetFrame(7, partial, partial.size());
		CHECK(!covers());
	}
	auto duplicate = strips;
	duplicate[2] = duplicate[1];
	coverage.SetFrame(7, duplicate, duplicate.size());
	CHECK(!covers());
	coverage.SetFrame(7, strips, 0);
	CHECK(!covers());
	coverage.SetFrame(7, strips, strips.size() - 1);
	CHECK(!covers());
	coverage.SetFrame(8, strips, strips.size());
	CHECK(!covers());
	coverage.SetFrame(7, strips, strips.size());
	CHECK(covers());

	// The same slot can be reused for another tile, or have even a single transparent texel.
	piece.x += kWorldNearW;
	coverage.Uploaded(piece);
	CHECK(!covers());
	coverage.SetFrame(7, strips, strips.size());
	CHECK(!covers());
	piece.x -= kWorldNearW;
	pixels.back() = unwritten;
	piece.SetPixels(pixels, unwritten);
	CHECK(!piece.opaque && !piece.texels.back());
	coverage.Uploaded(piece);
	coverage.SetFrame(7, strips, strips.size());
	CHECK(!covers());
	pixels.back() = 0;
	piece.SetPixels(pixels, unwritten);
	CHECK(piece.opaque && piece.texels.back() == 0x8000);
	coverage.Uploaded(piece);
	coverage.SetFrame(7, strips, strips.size());
	CHECK(covers());
	coverage = {};
	coverage.SetFrame(7, strips, strips.size());
	CHECK(!covers());
}

static void CheckWildlife()
{
	const auto species = [](const char *base, const char *child = "") {
		return WorldWildlifeKind([&](const char *name) { return !strcmp(base, name) || !strcmp(child, name); });
	};
	CHECK(species("Animal", "Deer") == Wildlife::Deer);
	CHECK(species("WolfUnit", "Wolf") == Wildlife::Wolf);
	CHECK(species("WolfUnit", "WolfSummoned") == Wildlife::None);
	CHECK(species("BearUnit", "Bear") == Wildlife::Bear);
	for (const char *lion : {"LionM", "LionF", "LionMUnit", "LionFUnit"}) CHECK(species(lion) == Wildlife::Lion);
	CHECK(species("TTeutonWolf") == Wildlife::None);
	CHECK(species("BaseAnimal") == Wildlife::None);
	CHECK(WorldWildlifeStrength(0.108f) == 1 && WorldWildlifeStrength(0.2f) == 1);
	CHECK(std::abs(WorldWildlifeStrength(0.35f) - 0.5f) < 0.0001f);
	CHECK(WorldWildlifeStrength(0.5f) == 0 && WorldWildlifeStrength(1.0f) == 0 && WorldWildlifeStrength(2.0f) == 0);

	WorldSprite layers[3];
	layers[0].kind = kSpriteShadow;
	layers[0].x = 980;
	layers[0].y = 798;
	layers[1].kind = kSpriteIndexed;
	layers[1].x = 960;
	layers[1].y = 746;
	layers[1].detail = 1;
	layers[2].kind = kSpriteRing;
	CHECK(!WorldWildlifeLayers(layers, 1, 1000, 800, Wildlife::Wolf));
	CHECK(!WorldWildlifeLayers(layers, 3, 1000, 800, Wildlife::None));
	CHECK(!WorldWildlifeLayers(layers, 3, 1100, 800, Wildlife::Deer));
	layers[1].alpha = 0;
	CHECK(!WorldWildlifeLayers(layers, 3, 1000, 800, Wildlife::Deer));
	CHECK(layers[0].detail == 0 && layers[1].detail == 1);
	layers[1].alpha = 1;
	CHECK(WorldWildlifeLayers(layers, 3, 1000, 800, Wildlife::Deer));
	CHECK(layers[0].detail == 120 && layers[1].detail == 121);
	CHECK(layers[2].detail == 0 && layers[2].color == 0xffffffffu);
	for (int i = 0; i < 2; ++i) {
		const WorldSprite &s = layers[i];
		CHECK(s.x - static_cast<int>(s.color & 255) + 128 == 1000);
		CHECK(s.y - static_cast<int>((s.color >> 8) & 255) + 128 == 800);
	}
}

static void CheckMapWildlife()
{
	const auto onMap = [](const char *base, const char *child = "") {
		const auto isA = [&](const char *name) { return !strcmp(base, name) || !strcmp(child, name); };
		return WorldMapAnimal(WorldWildlifeKind(isA), isA);
	};
	for (const char *name : {"Deer", "WolfUnit", "BearUnit", "LionM", "LionF", "LionMUnit", "LionFUnit",
		"BoarUnit", "WildHorse", "Crow", "Eagle"}) CHECK(onMap(name));
	CHECK(onMap("WolfUnit", "Wolf"));
	CHECK(onMap("BearUnit", "Bear"));
	CHECK(onMap("BoarUnit", "Boar"));
	CHECK(!onMap("WolfUnit", "WolfSummoned"));
	CHECK(!onMap("Eagle", "EagleSummoned"));
	for (const char *name : {"Fish", "Hen", "GGhost", "TTeutonWolf", "Military", "BaseAnimal"}) CHECK(!onMap(name));
}

static void CheckWildlifeFog()
{
	for (const char *name : {"Deer", "WolfUnit", "BearUnit", "LionM", "LionF", "LionMUnit", "LionFUnit", "BoarUnit"}) {
		const auto isA = [&](const char *type) { return !strcmp(type, name); };
		const WorldAnimalSight animal{WorldMapAnimal(WorldWildlifeKind(isA), isA), isA("Deer")};
		for (bool overview : {false, true}) {
			for (bool hidden : {false, true}) {
				const bool wildlife = animal.InFog(overview, hidden);
				CHECK(WorldUnitVisible(true, false, false, wildlife, true, hidden));
				CHECK(!WorldUnitVisible(true, false, false, wildlife, false, hidden));
				CHECK(WorldUnitVisible(true, false, true, wildlife, true, hidden));
				CHECK(WorldUnitVisible(true, false, true, wildlife, false, hidden) == !hidden);
				CHECK(!WorldUnitVisible(true, false, false, false, true, hidden));
			}
		}
	}
	const WorldAnimalSight ambient{false, true};
	CHECK(ambient.InFog(false, false));
	CHECK(!ambient.InFog(false, true));
	CHECK(!ambient.InFog(true, false));
	CHECK(!WorldAnimalSight{}.InFog(false, false));
}

static void CheckArmyColors()
{
	CHECK(WorldMuleColor(0xff008000u, true, false, false) == 0xff00ab00u);
	CHECK(WorldMuleColor(0xff0000ffu, true, false, false) == 0xff0000ffu);
	CHECK(WorldMuleColor(0, true, false, false) == 0);
	CHECK(WorldMuleColor(0xff0000ffu, false, false, false) == 0);
	CHECK(WorldMuleColor(0xff0000ffu, true, true, false) == 0);
	CHECK(WorldMuleColor(0xff0000ffu, true, false, true) == 0);
	CHECK(WorldArmyColor(0, 0) == 0);
	CHECK(WorldArmyColor(0xff008000u, 0) == 0xff00ab00u);
	CHECK(WorldArmyColor(0xff804020u, 0) == 0xffab552au);
	CHECK(WorldArmyColor(0xff00e000u, 0) == 0xff00ff00u);
	CHECK(WorldArmyColor(0xff00ff00u, 0) == 0xff00ff00u);
	CHECK(WorldArmyColor(0xff008000u, 0xffffffffu) == 0xffffffffu);
	CHECK(WorldArmyColor(0xff008000u, 0xff7bff5au) == 0xff7bff5au);
}

static void CheckArmyBounds()
{
	WorldSprite a, b;
	a.x = 850;
	a.y = 760;
	a.w = 17;
	a.h = 42;
	a.backX = -16;
	a.backY = 13;
	b.x = 1200;
	b.y = 530;
	b.w = 48;
	b.h = 29;
	b.backX = 12;
	b.backY = -7;
	WorldArmyBounds bounds;
	bounds.Include(a);
	bounds.Include(b);
	CHECK(bounds.left == 834 && bounds.top == 523 && bounds.right == 1260 && bounds.bottom == 815);
	for (float scale : {0.5f, 1.0f, 1.75f, 3.0f}) {
		const float radius = 1.1f * std::max(scale, 0.75f);
		const float cam[] = {0.125f * scale, -106.25f, 22.75f, 0.1f * scale};
		const auto clip = bounds.OnScreen(cam, radius);
		CHECK(clip.right - clip.left < 200 && clip.bottom - clip.top < 120);
		for (const auto &s : {a, b}) {
			for (float back : {0.0f, 0.25f, 0.5f, 1.0f}) {
				for (bool crisp : {false, true}) {
					const auto axis = [&](float x, float w, int shift, float zoom, float offset, int first, int end) {
						const float moved = shift * back;
						const float origin = x + (crisp ? std::floor(moved + 0.5f) : moved);
						const float lo = origin * zoom + offset, hi = (origin + w) * zoom + offset;
						const float reach = 1.9f * radius + 1;
						CHECK(first <= (crisp ? std::floor(lo + 0.5f) : lo - 0.5f) - reach);
						CHECK(end >= (crisp ? std::floor(hi + 0.5f) : hi + 0.5f) + reach);
					};
					axis(s.x, s.w, s.backX, cam[0], cam[1], clip.left, clip.right);
					axis(s.y, s.h, s.backY, cam[3], cam[2], clip.top, clip.bottom);
				}
			}
		}
	}
}

static void CheckTradeRoutes()
{
	TradeRouteToggle routes;
	const auto press = [&] { CHECK(!routes.Input(WM_SYSKEYDOWN, VK_MENU, 0, true)); };
	const auto release = [&] { return routes.Input(WM_KEYUP, VK_MENU, 0, true); };
	CHECK(routes.visible && !release());
	press();
	CHECK(!routes.Input(WM_SYSKEYDOWN, VK_MENU, 1L << 30, true));
	CHECK(!routes.Input(WM_MOUSEMOVE, 0, 0, true));
	CHECK(routes.visible && release());
	CHECK(!routes.visible && !release());
	CHECK(!routes.Input(WM_KEYDOWN, VK_LMENU, 0, true));
	CHECK(routes.Input(WM_SYSKEYUP, VK_LMENU, 0, true));
	CHECK(routes.visible);
	for (int key : {static_cast<int>('G'), VK_TAB, VK_RETURN, VK_CONTROL, VK_SHIFT, VK_SPACE}) {
		press();
		CHECK(!routes.Input(WM_SYSKEYDOWN, key, 0, true));
		CHECK(!routes.Input(WM_SYSKEYDOWN, VK_MENU, 1L << 30, true));
		CHECK(!release() && routes.visible);
	}
	for (UINT msg : {WM_LBUTTONDOWN, WM_RBUTTONDOWN, WM_MOUSEWHEEL, WM_MBUTTONDOWN, WM_XBUTTONDOWN}) {
		press();
		CHECK(!routes.Input(msg, 0, 0, false));
		CHECK(!release() && routes.visible);
	}
	press();
	routes.Cancel();
	CHECK(!release() && routes.visible);
	CHECK(!routes.Input(WM_SYSKEYDOWN, VK_RMENU, 0, false));
	CHECK(!release());
	press();
	CHECK(!routes.Input(WM_SYSKEYUP, VK_MENU, 0, false));
	CHECK(!release() && routes.visible);
	press();
	CHECK(release() && !routes.visible);
	routes.Cancel();
	CHECK(!routes.visible);
	routes = {};
	CHECK(routes.visible);
}

static void CheckHunger()
{
	CHECK(WorldHungerEligible(true, true, 1, 0, 10, 10));
	CHECK(!WorldHungerEligible(true, true, 1, 1, 10, 12));
	CHECK(!WorldHungerEligible(true, true, 0, 0, 10, 12));
	CHECK(!WorldHungerEligible(false, true, 1, 0, 10, 12));
	CHECK(!WorldHungerEligible(true, false, 1, 0, 10, 12));
	CHECK(!WorldHungerEligible(true, true, 1, 0, 13, 12));
	std::vector<WorldHungerMember> members;
	CHECK(!WorldHungerAnchor(members));
	members.push_back({9, 21, 100, 10, -20, 1, 3});
	CHECK(WorldHungerAnchor(members) == &members.front());
	members.push_back({2, 21, 300, 10, -24, 2, 1});
	CHECK(WorldHungerAnchor(members)->handle == 2);
	std::swap(members[0], members[1]);
	CHECK(WorldHungerAnchor(members)->handle == 2);
	members.push_back({7, 21, 190, 11, -27, -2, 4});
	const auto *anchor = WorldHungerAnchor(members);
	CHECK(anchor == &members.back());
	CHECK(anchor->y + anchor->barY == -16 && anchor->backX == -2 && anchor->backY == 4);
	members.clear();
	for (uint16_t i = 1; i <= 71; i++) members.push_back({i, 80, 10 * i, 20, -32, 0, 0});
	CHECK(WorldHungerAnchor(members)->handle == 36);
	std::vector<WorldHungerGroup> groups;
	WorldGroupHunger(groups, 0, members);
	CHECK(groups.size() == 1 && groups[0].members.size() == 71);
	WorldGroupHunger(groups, 1, {{73, 80}, {74, 81}, {75, 0xffff}, {76, 0xffff}});
	CHECK(groups.size() == 3 && groups[0].members.size() == 72);
	CHECK(groups[1].members.front().leader == 81 && groups[2].members.size() == 2);
	WorldGroupHunger(groups, 2, {{77, 0xffff}});
	CHECK(groups.size() == 4 && groups[3].notice == 2);
	WorldGroupHunger(groups, 3, {});
	CHECK(groups.size() == 4);
}

static void CheckUnitSight()
{
	for (bool explored : {false, true}) {
		CHECK(!WorldUnitVisible(true, false, false, false, explored));
		CHECK(WorldUnitVisible(true, false, true, false, explored));
		CHECK(WorldUnitVisible(true, true, false, false, explored));
		CHECK(WorldUnitVisible(false, false, false, false, explored));
		CHECK(WorldUnitVisible(true, false, false, true, explored) == explored);
		CHECK(WorldUnitVisible(true, false, false, true, explored, true) == explored);
		CHECK(!WorldUnitVisible(true, false, false, false, explored, true));
		CHECK(!WorldUnitVisible(true, false, true, false, explored, true));
		CHECK(!WorldUnitVisible(false, false, false, true, explored, true));
	}
}

static void CheckNativeFog()
{
	CHECK(WorldSightShade(0, 0) == 0x2000);
	CHECK(WorldSightShade(256, 224 * 224) == 0x3e00);
	CHECK(WorldSightShade(256, (224 * 224 + 256 * 256) / 2) == 0x2f00);
	CHECK(WorldSightShade(256, 256 * 256) == 0x2000);
	CHECK(WorldSightShade(256, 1LL << 33) == 0x2000);
	CHECK(WorldInterpolateShade(0, 0x2000, 0x3e00, 0x3e00, 0, 0) == 0);
	CHECK(WorldInterpolateShade(0, 0x2000, 0x3e00, 0x3e00, 8, 8) == 0x2700);
	CHECK(WorldInterpolateShade(16, 0, 16, 0, 15, 7) == 1);
	CHECK(WorldInterpolateShade(0, 1, 1, 2, 8, 8) == 0);
	CHECK(WorldShadeLight(0) == 0);
	CHECK(WorldShadeLight(0x2000) == 128);
	CHECK(WorldShadeLight(0x3c00) == 255);
	CHECK(WorldShadeLight(0x3e00) == 255);
	for (int shade = 0; shade <= 0x3e00; ++shade) {
		int total = 0;
		for (int rank = 0; rank < 64; ++rank) {
			const int sample = shade + (rank + 1) / 2 * 32 - 512;
			total += sample > 0x3a00 ? 32 : std::max(0, sample) / 1024 * 68 / 31;
		}
		CHECK(WorldShadeLight(shade) == (total * 255 + 1024) / 2048);
	}

	CHECK(WorldOverviewPixel(-80, 15920, -1, 1600) == -80);
	CHECK(WorldOverviewPixel(-80, 15920, 800, 1600) == 7924);
	CHECK(WorldOverviewPixel(-80, 15920, 1599, 1600) == 15919);
	CHECK(WorldOverviewPixel(-40, 9960, 768, 765) == 9959);
	CHECK(WorldOverviewPixel(50, 80, 0, 1) == 50);
}

static void CheckOverviewSight()
{
	const auto known = [](int, int) { return true; };
	const auto unknown = [](int, int) { return false; };
	const std::vector<WorldSight> eyes = {{16, 16, 256}};
	const WorldNativeFog outside;
	// Both points are inside the logical radius. The ground does not reveal the second one yet.
	CHECK(WorldSightBright(outside.Shade(255, 16, eyes, known)));
	CHECK(!WorldSightBright(outside.Shade(256, 16, eyes, known)));
	CHECK(!WorldSightBright(outside.Shade(16, 16, eyes, unknown)));
	CHECK(!WorldSightBright(outside.Shade(16, 16, {}, known)));
	CHECK(WorldSightBright(outside.Shade(256, 16, {{16, 16, 256}, {256, 16, 64}}, known)));

	const uint16_t native[] = {0x2000, 0x3000, 0x2fff, 0x3e00};
	const WorldNativeFog inside{native, 16, 16, 2, 2};
	// A neutral replay frame is fully lit. Switching POV must discard it even
	// if the new player's camera occupies exactly the same rectangle.
	const uint16_t full[] = {0x3e00, 0x3e00, 0x3e00, 0x3e00};
	const WorldNativeFog neutral{full, 16, 16, 2, 2};
	const auto followed = neutral.ForViewer(true);
	CHECK(!followed.shades);
	CHECK_EQ(followed.Shade(24, 24, eyes, known), 0x3e00);
	CHECK_EQ(followed.Shade(24, 24, {}, known), 0x2000);
	CHECK_EQ(followed.Shade(24, 24, eyes, unknown), 0);
	bool sharing = true;
	const auto shared = [&](int, int) { return WorldFogDiscovered(false, true, true, [&] { return sharing; }); };
	CHECK_EQ(followed.Shade(24, 24, eyes, shared), 0x3e00);
	sharing = false;
	CHECK_EQ(followed.Shade(24, 24, eyes, shared), 0);
	CHECK(!WorldFogDiscovered(false, true, false, [] { return true; }));
	CHECK(!WorldFogDiscovered(false, false, true, [] { return true; }));
	CHECK_EQ(neutral.ForViewer(false).Shade(24, 24, {}, unknown), 0x3e00);
	// A bright source cannot override the engine's own fade, and the threshold is inclusive.
	CHECK(!WorldSightBright(inside.Shade(16, 16, eyes, known)));
	CHECK(!WorldSightBright(inside.Shade(16, 32, eyes, known)));
	CHECK(WorldSightBright(inside.Shade(32, 16, eyes, known)));
	for (int y = 0; y < 16; ++y) {
		for (int x = 0; x < 16; ++x) {
			const int expected = WorldInterpolateShade(native[0], native[1], native[2], native[3], x, y);
			CHECK(inside.Shade(x + 16, y + 16, eyes, known) == expected);
		}
	}
	// At the edge of the native view, the other two samples come from extended ground sight.
	CHECK(inside.Shade(8, 24, eyes, known) == WorldInterpolateShade(0x3e00, native[0], 0x3e00, native[2], 8, 8));
}

static void CheckScrollingFog()
{
	// At 2558 x 1219, a vertical scroll copies 161 of the 162 columns.
	constexpr int cols = 162, rows = 133, pitch = cols + 4;
	for (const bool vertical : {false, true}) {
		for (const uint16_t known : {0, 0x2000}) {
			const uint16_t stale = known ? 0 : 0x2000;
			std::vector<uint16_t> native(cols * rows, known);
			std::vector<uint16_t> drawn(pitch * (rows + 4), known);
			WorldFogWindow window;
			window.Reset(2, 2, cols, rows);
			for (int k = 1; k <= 24; ++k)
				native[vertical ? (rows - k) * cols - 1 : rows * cols - k - 1] = stale;
			for (int y = 0; y < rows + 4; ++y) {
				for (int x = 0; x < pitch; ++x) {
					const size_t i = y * pitch + x;
					if (!window.Copy(x, y, native.data(), drawn, i, [known] { return known != 0; })) drawn[i] = known;
				}
			}
			CHECK(window.saved.size() == cols + rows - 1);
			CHECK(window.Inside(2, 2) && window.Inside(cols, rows));
			CHECK(!window.Inside(1, 2) && !window.Inside(cols + 1, 2) && !window.Inside(2, rows + 1));
			CHECK(std::all_of(drawn.begin(), drawn.end(), [known](uint16_t cell) { return cell == known; }));
			window.Restore(drawn);
			for (int y = 0; y < rows; ++y)
				CHECK(std::equal(native.begin() + y * cols, native.begin() + (y + 1) * cols, drawn.begin() + (y + 2) * pitch + 2));
		}
	}

	WorldFogWindow cropped;
	const auto explored = [] { return true; };
	cropped.Reset(-1, -1, 3, 3);
	const uint16_t native[] = {0, 1, 2, 3, 4, 5, 6, 7, 8};
	std::vector<uint16_t> drawn(4);
	CHECK(cropped.Copy(0, 0, native, drawn, 0, explored) && drawn[0] == 4);
	CHECK(!cropped.Copy(1, 1, native, drawn, 3, explored));
	cropped.Restore(drawn);
	CHECK(drawn[3] == 8);
	cropped.Reset(0, 0, 0, 0);
	CHECK(cropped.saved.empty() && !cropped.Copy(0, 0, nullptr, drawn, 0, explored));
}

static void CheckGroundFogSeams()
{
	constexpr int cols = 51, rows = 39;
	for (int col : {0, 20, cols - 2, cols - 1}) {
		for (int row : {0, 22, rows - 2, rows - 1}) {
			WorldFogWindow window;
			window.Reset(0, 0, cols, rows);
			std::vector<uint16_t> native(cols * rows), drawn(cols * rows);
			for (int y = 0; y < rows; ++y) native[y * cols + col] = 0x2000;
			for (int x = 0; x < cols; ++x) native[row * cols + x] = 0x1e00;
			for (int y = 0; y < rows; ++y) {
				for (int x = 0; x < cols; ++x) {
					const size_t i = y * cols + x;
					if (!window.Copy(x, y, native.data(), drawn, i, [] { return false; })) drawn[i] = 0;
				}
			}
			CHECK(std::all_of(drawn.begin(), drawn.end(), [](uint16_t cell) { return !cell; }));
			window.Restore(drawn);
			CHECK(drawn == native);
		}
	}

	// A strip crossing explored ground must keep its exact shade, including
	// the half step before the frontier. The same strip beyond it stays black.
	const auto known = [](int x, int y) { return x == 32 && y == 32; };
	for (int y : {0, 16, 32}) {
		for (int x : {0, 16, 32}) CHECK(WorldFogHasExploration(x, y, known) == (x != 0 && y != 0));
	}
	WorldFogWindow window;
	window.Reset(-1, -2, 6, 6);
	std::vector<uint16_t> native(36), drawn(9);
	native[2 * 6 + 2] = 0x2000;
	native[3 * 6 + 2] = 0x1000;
	native[4 * 6 + 2] = 0x1800;
	native[4 * 6 + 3] = 0x3000;
	for (int y = 0; y < 3; ++y) {
		for (int x = 0; x < 3; ++x) {
			const auto explored = [&] { return WorldFogHasExploration(16 * x, 16 * y, known); };
			CHECK(window.Copy(x, y, native.data(), drawn, 3 * y + x, explored));
		}
	}
	CHECK(!drawn[1] && drawn[4] == 0x1000 && drawn[7] == 0x1800 && drawn[8] == 0x3000);
	window.Restore(drawn);
	CHECK(drawn[1] == 0x2000);

	// Ordinary gradients, live sight and darkness do not query exploration.
	window.Reset(0, 0, 6, 6);
	native.assign(36, 0);
	native[0] = 0x0800;
	native[1] = native[6] = 0x1000;
	native[7] = 0x2000;
	native[4] = 0x3000;
	int probes = 0;
	for (int i : {0, 1, 6, 7, 4, 8}) {
		CHECK(window.Copy(i % 6, i / 6, native.data(), drawn, i, [&] { ++probes; return false; }));
		CHECK(drawn[i] == native[i]);
	}
	CHECK(probes == 0 && window.saved.empty());
}

static void CheckClassicFog()
{
	ClassicFog fog;
	WorldFogGrid grid;
	for (const int w : {800, 2048, 2558, 3841}) {
		const int h = 47;
		grid.cols = (w + 7) / 8 + 1;
		grid.rows = (h + 7) / 8 + 1;
		const size_t size = grid.cols * grid.rows;
		std::vector<uint16_t> src(w, 0x7fff), dst(w + 2, 0xbeef);
		grid.explored.assign(size, 255);
		grid.seen.assign(size, 0);
		fog.Prepare(grid);
		for (int y = 0; y < h; ++y) {
			fog.Row(dst.data() + 1, src.data(), w, y, 0);
			CHECK(dst.front() == 0xbeef && dst.back() == 0xbeef);
			CHECK(std::all_of(dst.begin() + 1, dst.end() - 1, [](uint16_t p) { return p == 0x4631 || p == 0x4a52; }));
		}
		grid.seen.assign(size, 255);
		fog.Prepare(grid);
		fog.Row(dst.data() + 1, src.data(), w, h - 1, 0);
		CHECK(std::equal(src.begin(), src.end(), dst.begin() + 1));
		grid.explored.assign(size, 0);
		grid.seen.assign(size, 0);
		fog.Prepare(grid);
		fog.Row(dst.data() + 1, src.data(), w, h - 1, 0x102);
		CHECK(std::all_of(dst.begin() + 1, dst.end() - 1, [](uint16_t p) { return p == 0x102; }));
	}

	// Change the viewer without changing the bitmap's dimensions.
	for (int y = 0; y < grid.rows; ++y) {
		for (int x = 0; x < grid.cols; ++x) {
			grid.explored[y * grid.cols + x] = x < 128 ? 0 : 255;
			grid.seen[y * grid.cols + x] = x < 256 ? 0 : 255;
		}
	}
	std::vector<uint16_t> src(3841, 0x7fff), dst(3841);
	fog.Prepare(grid);
	fog.Row(dst.data(), src.data(), 3841, 23, 0);
	CHECK(dst[999] == 0 && dst[1024] > 0 && dst[1024] < dst[1050]);
	CHECK(dst[2016] < dst[2048] && dst[2048] < dst[2080] && dst[2080] == 0x7fff);
	CHECK(dst.back() == 0x7fff);
}

static void CheckFogUploads()
{
	std::vector<uint8_t> soft, across;
	for (bool overview : {false, true}) {
		for (bool explored : {false, true}) {
			for (int rows : {1, 2, 17}) {
				const int cols = rows == 1 ? 1 : 13;
				WorldFogGrid grid;
				grid.cols = cols;
				grid.rows = rows;
				grid.overview = overview;
				grid.seen.resize(cols * rows);
				for (size_t i = 0; i < grid.seen.size(); i++) grid.seen[i] = i % 3 ? 255 : 0;
				grid.explored = grid.seen;
				const auto whole = [&](const WorldFogGrid *old) {
					const auto band = WorldFogChangedRows(grid, old, explored);
					CHECK(band.first == 0 && band.end == rows);
				};
				whole(nullptr);
				WorldFogGrid old = grid;
				old.x0 += 1;
				whole(&old);
				old = grid;
				old.overview = !overview;
				whole(&old);
				old = grid;
				auto &mask = explored ? grid.explored : grid.seen;
				const auto full = [&] {
					if (!overview) return mask;
					std::vector<uint8_t> out;
					WorldFogSoften(mask, cols, rows, explored, out);
					return out;
				};
				auto pixels = full();
				for (int y = 0; y < rows; y++) {
					mask[y * cols + (y % 2 ? cols - 1 : 0)] ^= 255;
					CHECK(WorldFogChangedRows(grid, &old, !explored).end == 0);
					const auto band = WorldFogChangedRows(grid, &old, explored);
					CHECK(band.first == std::max(0, y - (overview ? 1 : 0)));
					CHECK(band.end == std::min(rows, y + (overview ? 2 : 1)));
					if (overview) WorldFogSoften(mask, cols, rows, explored, soft, across, band);
					const auto &source = overview ? soft : mask;
					std::copy(source.begin() + band.first * cols, source.begin() + band.end * cols, pixels.begin() + band.first * cols);
					CHECK(pixels == full());
					old = grid;
				}
				mask.front() ^= 255;
				if (rows > 1) mask.back() ^= 255;
				whole(&old);
			}
		}
	}
}

static void CheckFog()
{
	CheckUnitSight();
	CheckNativeFog();
	CheckOverviewSight();
	CheckScrollingFog();
	CheckGroundFogSeams();
	CheckClassicFog();
	CheckFogUploads();
	std::vector<uint8_t> soft;
	for (bool explored : {false, true}) {
		WorldFogSoften({0}, 1, 1, explored, soft);
		CHECK(soft.size() == 1 && soft[0] == 0);
		WorldFogSoften({255}, 1, 1, explored, soft);
		CHECK(soft.size() == 1 && soft[0] == 255);
	}
	const std::vector<uint8_t> edge = {0, 0, 255, 255};
	WorldFogSoften(edge, 4, 1, true, soft);
	CHECK(soft == std::vector<uint8_t>({0, 0, 128, 255}));
	WorldFogSoften(edge, 1, 4, false, soft);
	CHECK(soft == std::vector<uint8_t>({0, 64, 191, 255}));
	WorldFogSoften({255, 0, 0, 0}, 2, 2, true, soft);
	CHECK(soft == std::vector<uint8_t>({32, 0, 0, 0}));

	WorldCamSample cam;
	cam.bounds[0] = -80;
	cam.bounds[1] = -40;
	cam.bounds[2] = 15920;
	cam.bounds[3] = 9960;
	cam.mw = 1600;
	cam.mh = 765;
	cam.cx = 2000;
	cam.cy = 1800;
	const auto map = WorldFogArea(cam, true, 0.0765f, {});
	CHECK(map.cols == 201 && map.rows == 97);
	CHECK(map.cellX == 80 && std::fabs(map.cellY * 765 / 10000 - 8) < 0.001f);
	CHECK(map.x0 + 0.5f * map.cellX == -80 && map.y0 + 0.5f * map.cellY == -40);
	for (float z : {0.5f, 0.8f, 1.0f, 2.0f}) {
		cam.cx = 2000;
		const auto nearHero = WorldFogArea(cam, false, z, map);
		CHECK(nearHero.cellX == 16 && nearHero.cellY * 256 == 16 * 181);
		CHECK(nearHero.y0 <= cam.cy - cam.mh / (2 * z));
		CHECK(nearHero.y0 + nearHero.rows * nearHero.cellY >= cam.cy + cam.mh / (2 * z));
		cam.cx += 10;
		CHECK(WorldFogArea(cam, false, z, nearHero) == nearHero);
		cam.cx = 14500;
		const auto otherHero = WorldFogArea(cam, false, z, nearHero);
		CHECK(otherHero.x0 > nearHero.x0 + nearHero.cols * nearHero.cellX);
		CHECK(otherHero.x0 <= cam.cx - cam.mw / (2 * z));
		CHECK(otherHero.x0 + otherHero.cols * otherHero.cellX >= std::min(cam.bounds[2], cam.cx + cam.mw / (2 * z)));
		CHECK(WorldFogArea(cam, true, 0.0765f, otherHero) == map);
	}
}

static void CheckCaveRoutes()
{
	CaveMouth a{200, 300}, b{1200, 800};
	CaveView view{2, 200, 300, 0.25f, 0.125f};
	std::vector<SupplyRoute> routes(1);
	view.Add(routes, a, b);
	CHECK(routes.size() == 1 && !routes[0].twoWay);
	b.traversed = 4;
	a.selected = true;
	view.Add(routes, a, b);
	CHECK(routes.size() == 1);
	a.selected = false;
	b.traversed |= 2;
	view.Add(routes, a, b);
	view.Add(routes, b, a);
	CHECK(routes.size() == 2 && routes.back().twoWay && routes.back().rgb == 0xe8dcc0);
	CHECK(routes.back().ax == a.x && routes.back().by == b.y);
	routes.clear();
	a.traversed = 2;
	b.traversed = 0;
	view.x = b.x + 64.0f;
	view.y = b.y + 96.0f;
	view.Add(routes, a, b);
	CHECK(routes.size() == 1);
	routes.clear();
	view.y += 1;
	view.Add(routes, a, b);
	CHECK(routes.empty());
	view.zx = view.zy = 0;
	view.x = a.x;
	view.y = a.y;
	view.Add(routes, a, b);
	CHECK(routes.empty());
	b.selected = true;
	view.Add(routes, a, b);
	CHECK(routes.size() == 1);
	routes.clear();
	b.selected = false;
	a.selected = true;
	view.Add(routes, a, b);
	CHECK(routes.size() == 1);
}

int main()
{
	CheckTerrainCoverage();
	CheckWildlife();
	CheckMapWildlife();
	CheckWildlifeFog();
	CheckArmyColors();
	CheckArmyBounds();
	CheckTradeRoutes();
	CheckHunger();
	CheckCaveRoutes();
	CheckFog();
	CHECK(!kShowUnitRoutes);
	CHECK(UnitOrderPress(0x121, false) && UnitOrderPress(0x123, false));
	CHECK(!UnitOrderPress(0x122, false) && !UnitOrderPress(0x121, true));
	CHECK(UnitOrderPress(0x111, true) && UnitOrderPress(0x113, true));
	CHECK(!UnitOrderPress(0x111, false) && !UnitOrderPress(0x112, true));
	UnitOrderButtons buttons;
	UnitOrderClicks clicks;
	clicks.Order(buttons.TakeShift(0x121), 12, 24, 1, 1, 10);
	CHECK(clicks.points.empty());
	buttons.shiftRight = true;
	CHECK(!buttons.TakeShift(0x101) && !buttons.TakeShift(0x111));
	clicks.Order(buttons.TakeShift(0x121), 12, 24, 1, 1, 20);
	CHECK(clicks.points.size() == 1 && !buttons.TakeShift(0x121));
	buttons.shiftLeft = true;
	CHECK(!buttons.TakeShift(0x123));
	clicks.Order(buttons.TakeShift(0x113), 40, 48, 1, 1, 30);
	CHECK(clicks.points.size() == 2 && !buttons.TakeShift(0x111));
	clicks.Update(false, 40);
	// A normal order on an object replaces the queue, even during the fade of an earlier click at the same spot.
	clicks.Order(buttons.TakeShift(0x121), 40, 48, 1, 1, 50);
	CHECK(clicks.points.empty());
	clicks.Order(true, 12, 24, 0.5f, 0.25f, 100);
	clicks.Order(true, 12, 32, 0.5f, 0.25f, 200);
	CHECK(clicks.points.size() == 1 && clicks.points.front().y == 32 && clicks.points.front().at == 200);
	clicks.Order(true, 20, 32, 0.5f, 0.25f, 300);
	clicks.Update(true, 4000);
	CHECK(clicks.points.size() == 2 && clicks.Opacity(4000) == 1);
	clicks.Update(false, 4100);
	CHECK(clicks.Opacity(4450) == 0.5f);
	clicks.Order(true, 25, 30, 1, 1, 4450);
	CHECK(clicks.points.size() == 1 && clicks.Opacity(4450) == 1);
	for (int i = 1; i <= 32; ++i) clicks.Order(true, i * 16.0f, 64, 1, 1, 4450 + i);
	CHECK(clicks.points.size() == 32 && clicks.points.front().x == 16);
	clicks.Update(false, UINT32_MAX - 100);
	clicks.Update(true, 598);
	CHECK(!clicks.points.empty());
	clicks.Update(true, 599);
	CHECK(clicks.points.empty());

	WorldSelection selection;
	selection.SelectHero(1, 21, 0xffffffffu);
	selection.SelectHero(1, 22, 0xff7bff5au);
	selection.SelectHero(1, 0xffff, 0xffffffffu);
	CHECK(selection.Color(1, 21) == 0xffffffffu);
	CHECK(selection.Color(1, 22) == 0xff7bff5au);
	CHECK(selection.Color(2, 21) == 0);
	CHECK(selection.Color(1, 0xffff) == 0);
	CHECK(selection.Color(1, 19) == 0);
	CHECK(WorldSelection().Color(1, 21) == 0);

	WorldCamSample cam;
	cam.mcx = 800;
	cam.mcy = 463;
	cam.cx = 1000;
	cam.cy = 2000;
	cam.zx = 0.125f;
	cam.zy = 0.1f;
	WorldIcon icon;
	icon.x = 1168;
	icon.y = 1910;
	icon.sprite.x = 4;
	icon.sprite.y = 10;
	icon.sprite.w = 32;
	icon.sprite.h = 22;
	const auto ordinary = icon.Placed(cam, 0, 0.5f);
	CHECK(ordinary.x == 825 && ordinary.y == 464 && ordinary.alpha == 0.5f);
	icon.hunger = true;
	icon.sprite.backX = -16;
	icon.sprite.backY = -20;
	const auto moving = icon.Placed(cam, 0.5f, 1);
	CHECK(moving.x + moving.w / 2 == 820 && moving.y + moving.h == 451);
	CHECK(moving.backX == 0 && moving.backY == 0);
	cam.zx = cam.zy = 2;
	const auto ground = icon.Placed(cam, 0, 0);
	CHECK(ground.x + ground.w / 2 == 1136 && ground.y + ground.h == 281);
	CHECK(ground.alpha == 1 && ground.w == moving.w && ground.h == moving.h);
	icon.hunger = false;
	CHECK(icon.Placed(cam, 0, 0).alpha == 0);

	WorldMarker roofs{10, 4, 20, 32};
	roofs.Include({5, 6, 40, 25});
	CHECK(roofs.left == 5 && roofs.top == 4 && roofs.right == 40 && roofs.bottom == 32);

	WorldSilhouette square{15, 15, std::vector<float>(225, 1.0f)};
	const auto full = MakeWorldContour(&square, 15, 15);
	CHECK(full.w == 27 && full.h == 27);
	CHECK(full.pixels.size() == 27 * 27 * 2);
	const auto check = [&](int x, int neutral, int owned) {
		const int i = 2 * (13 * full.w + x);
		CHECK(full.pixels[i] == neutral && full.pixels[i + 1] == owned);
	};
	check(13, 0, 0);
	check(6, 204, 204);
	check(5, 255, 255);
	check(4, 153, 255);
	check(3, 0, 153);
	check(2, 0, 0);
	check(1, 0, 0);
	for (size_t i = 0; i < full.pixels.size(); i += 2) CHECK(full.pixels[i] <= full.pixels[i + 1]);

	// Enclosed courtyards are clear. Open entrances change the contour.
	for (int y = 5; y < 10; y++)
		for (int x = 5; x < 10; x++) square.alpha[y * 15 + x] = 0;
	CHECK(MakeWorldContour(&square, 15, 15).pixels == full.pixels);
	for (int y = 0; y < 5; y++)
		for (int x = 5; x < 10; x++) square.alpha[y * 15 + x] = 0;
	CHECK(MakeWorldContour(&square, 15, 15).pixels != full.pixels);
	CHECK(MakeWorldContour(&square, 50, 45).pixels.size() == 62 * 57 * 2);
	const auto fallback = MakeWorldContour(nullptr, 15, 15);
	CHECK(!fallback.pixels.empty() && fallback.pixels != full.pixels);
	square.alpha.resize(4);
	CHECK(MakeWorldContour(&square, 15, 15).pixels == fallback.pixels);
	CHECK(MakeWorldContour(nullptr, 0, 100).pixels.empty());
	CHECK(MakeWorldContour(nullptr, 1, 513).pixels.empty());
	return test::Summary("worldmarkers");
}
