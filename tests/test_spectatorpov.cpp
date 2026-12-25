// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 THIONG
// Part of Imperivm Liga Steam. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#include "check.h"
#include "game/playerpov_sample.h"
#include "net/spectatorcamera.h"
#include "net/spectatorpov.h"
#include "net/sharemsg.h"

using namespace spectatorpov;

static bool Decode(const std::string &wire, PlayerPovFrame &f)
{
	size_t p = 0;
	return ReadFrame(wire, p, f) && p == wire.size();
}

static void CameraPlayback()
{
	std::vector<CamSample> views;
	int x = 0, y = 0, z = 0;
	CHECK(!CameraAt(views, 0, x, y, z));
	// Zoom and match times from a real map-ground-map sequence. A spectator can seek back across either cut.
	StoreCamera(views, {3046700, 8000, 4000, 0, 84}, 3);
	StoreCamera(views, {3049040, 8000, 4000, 0, kWorldCamOverviewZoom}, 3);
	StoreCamera(views, {3047980, 2400, 1400, 0, 1000}, 3);
	CHECK(!CameraAt(views, 3046699, x, y, z));
	for (uint32_t t = 3046700; t <= 3049040; ++t) {
		CHECK(CameraAt(views, t, x, y, z));
		if (t < 3047980 || t >= 3049040) CHECK(x == 8000 && y == 4000 && z == kWorldCamOverviewZoom);
		else CHECK(x == 2400 && y == 1400 && z == 1000);
	}
	CHECK(CameraAt(views, 3047979, x, y, z) && z == kWorldCamOverviewZoom);

	views.clear();
	StoreCamera(views, {1000, 100, 200, 0, 1000}, 3);
	StoreCamera(views, {1500, 8000, 4000, 0, kWorldCamOverviewZoom}, 3);
	StoreCamera(views, {2000, 500, 300, 0, 2000}, 3);
	StoreCamera(views, {1500, 300, 250, 0, 1000}, 3);
	CHECK(views.size() == 3);
	CHECK(CameraAt(views, 1250, x, y, z) && x == 200 && y == 225 && z == 1000);
	CHECK(CameraAt(views, 1750, x, y, z) && x == 400 && y == 275 && z == 1414);
	StoreCamera(views, {2000, 450, 450, 0, 0}, 3);
	CHECK(CameraAt(views, 2000, x, y, z) && x == 450 && y == 450 && z == 0);
	StoreCamera(views, {5000, 900, 600, 0, 1000}, 4);
	CHECK(CameraAt(views, 4900, x, y, z) && x == 450 && y == 450 && z == 0);
	// A hero jump is a cut even when neither side opens the overview.
	StoreCamera(views, {5250, 12000, 6400, 0, 1000}, 4);
	CHECK(views.size() == 4 && views.front().clock == 1500);
	CHECK(CameraAt(views, 5249, x, y, z) && x == 900 && y == 600);
	CHECK(CameraAt(views, 5250, x, y, z) && x == 12000 && y == 6400);
	StoreCamera(views, {100, 1, 2, 0, 1000}, 4);
	CHECK(views.size() == 4 && views.front().clock == 1500);
	StoreCamera(views, {5100, 950, 650, 0, 1000}, 4);
	CHECK(CameraAt(views, 5050, x, y, z) && x == 925 && y == 625);
	CHECK(CameraAt(views, 5249, x, y, z) && x == 950 && y == 650);
	CHECK(CameraJump(100, 100, 2000, 100, 600, 2000));
	CHECK(!CameraJump(100, 100, 500, 1400, 600, 500));
	CHECK(!CameraDue(64, 100, 100, 1000, 8000, 4000, 1000));
	CHECK(CameraDue(65, 100, 100, 1000, 8000, 4000, 1000));
	CHECK(CameraDue(65, 100, 100, 1000, 100, 100, kWorldCamOverviewZoom));
	CHECK(!CameraDue(200, 100, 100, 1000, 200, 100, 1000));
	CHECK(CameraDue(250, 100, 100, 1000, 200, 100, 1000));
	CHECK(CameraDue(3000, 100, 100, 1000, 100, 100, 1000));
}

static void FollowSelection()
{
	povcapture::Samples senders[2];
	Timeline feeds[2];
	auto send = [&](int player, uint32_t clock, bool overview, std::vector<uint16_t> selected) {
		PlayerPovFrame frame;
		frame.clock = clock;
		frame.strategicMap = overview;
		std::vector<PlayerPovFrame> outgoing;
		uint16_t empty = 0;
		senders[player].Observe(frame, selected.empty() ? &empty : selected.data(), static_cast<unsigned>(selected.size()), outgoing);
		for (const auto &f : outgoing) {
			std::string wire;
			WriteFrame(wire, f);
			PlayerPovFrame decoded;
			CHECK(Decode(wire, decoded));
			feeds[player].Add(decoded);
		}
	};
	send(0, 100, false, {29});
	send(1, 100, false, {18441, 18441});
	send(0, 150, true, {29});
	send(1, 150, true, {18441});
	send(0, 200, true, {101});
	send(1, 200, true, {108});
	send(0, 250, false, {});
	PlayerPovView view;
	for (unsigned pass = 0; pass < 100; ++pass) {
		CHECK(feeds[0].View(150, view) && view.strategicMap && view.selection == std::vector<uint16_t>{29});
		CHECK(feeds[1].View(150, view) && view.strategicMap && view.selection == std::vector<uint16_t>{18441});
		CHECK(feeds[1].View(240, view) && view.selection == std::vector<uint16_t>{108});
		CHECK(feeds[0].View(250, view) && !view.strategicMap && view.selection.empty());
		CHECK(feeds[0].View(205, view) && view.selection == std::vector<uint16_t>{101});
		CHECK(feeds[1].View(130, view) && !view.strategicMap && view.selection == std::vector<uint16_t>{18441});
	}
}

int main()
{
	FollowSelection();
	CameraPlayback();
	CHECK(SpectatorSenderAllowed(kSpPov, false, true));
	CHECK(!SpectatorSenderAllowed(kSpPov, true, false));
	CHECK(SpectatorSenderAllowed(kSpHello, true, false));
	CHECK(!SpectatorSenderAllowed(kSpResend, false, true));
	struct Camera { uint32_t clock; };
	std::vector<Camera> cams(604, {80});
	cams[302].clock = 101;
	size_t camNext = 0;
	std::vector<uint32_t> sent;
	auto record = [&](const Camera &cam) { sent.push_back(cam.clock); };
	CHECK(CameraBatch(cams, camNext, 100, false, 300, record) == 300 && camNext == 300);
	CHECK(CameraBatch(cams, camNext, 100, false, 300, record) == 2 && camNext == 302);
	CHECK(CameraBatch(cams, camNext, 100, true, 300, record) == 300 && camNext == 603);
	CHECK(CameraBatch(cams, camNext, 100, true, 300, record) == 1 && camNext == 604);
	CHECK(sent.size() == 603 && std::find(sent.begin(), sent.end(), 101u) == sent.end());
	PlayerPovFrame f;
	f.clock = 100;
	f.cursor = {PovSpace::Bar, 8192, 65535, 42};
	f.dragStart = {PovSpace::Map, -140, 240};
	f.click = PovClick::Left;
	f.strategicMap = true;
	f.hasSelection = true;
	f.selection = {45, 37, 66};
	std::string wire;
	WriteFrame(wire, f);
	PlayerPovFrame decoded;
	CHECK(Decode(wire, decoded));
	CHECK(decoded.clock == 100 && decoded.cursor.command == 42 && decoded.click == PovClick::Left && decoded.strategicMap);
	CHECK(decoded.dragStart.x == -140 && decoded.selection == f.selection);
	for (size_t i = 0; i < wire.size(); ++i) CHECK(!Decode(wire.substr(0, i), decoded));
	CHECK(!Decode(wire + "x", decoded));
	auto bad = wire;
	bad[4] = 20;
	CHECK(!Decode(bad, decoded));
	bad = wire;
	bad[bad.size() - 2] = bad.back() = static_cast<char>(0xff);
	CHECK(!Decode(bad, decoded));
	auto tooMany = f;
	tooMany.selection.resize(kPovMaxSelection + 1);
	bad.clear();
	WriteFrame(bad, tooMany);
	CHECK(!Decode(bad, decoded));

	Timeline source, other;
	source.Add(f);
	f.clock = 120;
	f.cursor = {PovSpace::Map, 1000, 500};
	f.hasSelection = false;
	f.selection.clear();
	f.click = PovClick::Right;
	source.Add(f);
	f.click = PovClick::None;
	f.strategicMap = false;
	f.clock = 180;
	f.hasSelection = true;
	source.Add(f);
	other.Add(f);
	PlayerPovView view;
	CHECK(!source.View(99, view));
	CHECK(source.View(125, view) && view.clicks.size() == 2 && view.clicks.back().point.x == 1000 && view.selection.size() == 3);
	CHECK(source.View(100, view) && view.clicks.size() == 1 && view.cursor.command == 42 && view.selection.size() == 3 && view.strategicMap);
	CHECK(source.View(180, view) && view.clicks.empty() && !view.strategicMap);
	CHECK(other.View(180, view) && view.selection.empty() && view.clicks.empty());
	CHECK(source.View(720, view) && view.selection.empty() && view.clicks.empty());
	CHECK(!source.View(6000, view));

	size_t next = 0;
	CHECK(Batch(source, 3, next, 99).empty() && next == 0);
	std::string batch = Batch(source, 3, next, 119);
	std::vector<PlayerPovFrame> frames;
	unsigned player = 10;
	CHECK(ReadBatch(batch, player, frames));
	CHECK(player == 3 && frames.size() == 1 && frames[0].cursor.command == 42);
	CHECK(next == 1 && Batch(source, 3, next, 119).empty());
	CHECK(VisibleClock(180, true, false, 119) == 119 && VisibleClock(180, true, true, 119) == 180);
	CHECK(VisibleClock(60, true, false, 119) == 60 && VisibleClock(119, false, true, 200) == 119);
	batch = Batch(source, 3, next, VisibleClock(180, true, false, 179));
	CHECK(next == 2);
	frames.clear();
	CHECK(ReadBatch(batch, player, frames) && frames.size() == 1 && frames[0].clock == 120);
	batch = Batch(source, 3, next, 180);
	CHECK(next == 3 && !batch.empty());
	frames.clear();
	CHECK(!ReadBatch(batch + "X", player, frames));
	batch[0] = static_cast<char>(kPlayers);
	frames.clear();
	CHECK(!ReadBatch(batch, player, frames));

	f.clock = 30200;
	f.hasSelection = false;
	source.Add(f);
	CHECK(source.StartAt(90000) == 2);
	for (uint32_t i = 0; i < 65537; ++i) {
		f.clock = 50000 + i;
		source.Add(f);
	}
	CHECK(source.First() > 0 && source.End() - source.First() == 65536);
	next = 0;
	batch = Batch(source, 0, next, 90000);
	CHECK(batch.size() <= kBatchBytes && next > source.First());
	source = {};
	CHECK(source.First() == 0 && source.End() == 0 && !source.View(200, view));
	f.clock = 15;
	f.hasSelection = true;
	f.selection = {108};
	source.Add(f);
	CHECK(source.View(15, view) && view.selection == f.selection && view.clicks.empty());
	return test::Summary("spectatorpov");
}
