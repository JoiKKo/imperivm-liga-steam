// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 THIONG
// Part of Imperivm Liga Steam. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#include "core/modcredits.h"

#include <string>

#include "core/version.h"
#include "i18n/tr.h"

ModCredits LigaSteamCredits()
{
	ModCredits c;
	c.name = "Imperivm Liga Steam";
	c.version = ModVersionText();
	c.tagline = Tr("Modified version of Imperivm Resurrected");
	c.original = TrFmt("Original mod by %s", {"THIONG"});
	c.maintainer = "JoiKKo";
	c.summary = {Tr("Competitive matches, rankings and clans on Steam")};
	c.groups = {
		{Tr("Imperivm Resurrected contributors"), {"iiTzSenn", "Villoh"}},
		{Tr("Liga Steam source code"), {Tr("Modified since 21 December 2026"), Tr("GPL-3.0-or-later with a Steamworks exception")}},
		{Tr("Thanks to"), {"Syncrash - AlvaroPeyleth", "ImperivmVoicesPatch - Upercat"}},
		{Tr("Libraries"), {"MinHook - Tsuda Kageyu", "miniaudio - David Reid", "miniz - Rich Geldreich", "Steamworks SDK - Valve"}},
	};
	return c;
}

std::string LigaSteamCreditsText(const ModCredits &c)
{
	const std::string bar = "==================================================";
	const std::string nl = "\r\n";
	std::string t;
	t += c.name + " " + c.version + nl;
	t += c.tagline + nl + c.original + nl + nl + nl;
	t += bar + nl + nl + nl;
	t += Tr("Liga Steam maintainer") + nl;
	t += c.maintainer + nl + nl;
	for (const std::string &line : c.summary) t += line + nl;
	t += nl + nl;
	for (const ModCreditsGroup &g : c.groups) {
		t += g.title + nl + nl;
		for (const std::string &name : g.names) t += name + nl;
		t += nl + nl;
	}
	t += bar + nl + nl + nl;
	return t;
}
