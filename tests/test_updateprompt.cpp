// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 THIONG
// Part of Imperivm Liga Steam. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#include "check.h"
#include "ui/updateprompt.h"

int main()
{
	UpdatePrompt prompt;
	UpdaterInfo info;
	const auto options = UpdateSurface::Options, menu = UpdateSurface::MainMenu;
	for (const auto check : {UpdaterInfo::kChecking, UpdaterInfo::kUpToDate, UpdaterInfo::kPrivate, UpdaterInfo::kCheckFailed}) {
		info.check = check;
		prompt.Refresh(info, menu);
		CHECK(!prompt.open);
	}
	info.state = UpdaterInfo::kAvailable;
	info.check = UpdaterInfo::kNewer;
	prompt.Refresh(info, UpdateSurface::MatchOptions);
	CHECK(!prompt.open);
	prompt.Refresh(info, menu);
	CHECK(prompt.open);
	prompt.open = false;
	prompt.Refresh(info, menu);
	CHECK(!prompt.open);
	++info.manualCheck;
	prompt.Refresh(info, options);
	CHECK(prompt.open);
	prompt = {};
	info = {};
	prompt.Refresh(info, options);
	CHECK(!prompt.open);
	info.manualCheck = 1;
	info.check = UpdaterInfo::kChecking;
	prompt.Refresh(info, options);
	CHECK(!prompt.open);
	info.state = UpdaterInfo::kAvailable;
	info.check = UpdaterInfo::kNewer;
	prompt.Refresh(info, options);
	CHECK(prompt.open);
	prompt.open = false;
	prompt.Refresh(info, options);
	prompt.Refresh(info, menu);
	CHECK(!prompt.open);
	++info.manualCheck;
	prompt.Refresh(info, options);
	CHECK(prompt.open);
	info.state = UpdaterInfo::kDownloading;
	prompt.Refresh(info, options);
	CHECK(prompt.open);
	prompt.open = false;
	info.state = UpdaterInfo::kReady;
	prompt.Refresh(info, options);
	CHECK(prompt.open);
	prompt.open = false;
	prompt.Refresh(info, menu);
	CHECK(!prompt.open);

	for (const auto check : {UpdaterInfo::kUpToDate, UpdaterInfo::kCheckFailed, UpdaterInfo::kPrivate}) {
		info.state = UpdaterInfo::kNone;
		info.check = check;
		++info.manualCheck;
		prompt.Refresh(info, options);
		CHECK(prompt.open);
		prompt.open = false;
		prompt.Refresh(info, options);
		CHECK(!prompt.open);
	}
	prompt = {};
	info = {};
	info.state = UpdaterInfo::kAvailable;
	info.check = UpdaterInfo::kNewer;
	prompt.Refresh(info, options);
	CHECK(!prompt.open);
	prompt.Refresh(info, menu);
	CHECK(prompt.open);
	prompt = {};
	++info.manualCheck;
	prompt.Refresh(info, UpdateSurface::MatchOptions);
	CHECK(prompt.open);
	prompt.open = false;
	prompt.Refresh(info, UpdateSurface::MatchOptions);
	CHECK(!prompt.open);
	prompt.Refresh(info, menu);
	CHECK(prompt.open);
	return test::Summary("updateprompt");
}
