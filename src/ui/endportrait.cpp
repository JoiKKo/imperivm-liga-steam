// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Imperivm Liga Steam contributors
// Part of Imperivm Liga Steam. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#include "ui/endportrait.h"

#include <algorithm>
#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "ui/helpui_view.h"
#include "core/helpdoc.h"
#include "core/winpath.h"
#include "game/helpdialog.h"
#include "game/profiles.h"
#include "hooks/gamefiles.h"
#include "mods/mods.h"

namespace {

using Picture = std::shared_ptr<const BattleImage>;
using Index = std::map<std::string, std::string>;

std::string NameKey(const std::string &name)
{
	if (name.empty()) return {};
	const std::string folded = HelpFold(winpath::Widen(name, CP_UTF8).empty() ? winpath::Utf8(winpath::Widen(name, 1252)) : name);
	const auto first = folded.find_first_not_of(' ');
	return first == std::string::npos ? std::string() : folded.substr(first, folded.find_last_not_of(' ') - first + 1);
}

// The help can reuse a portrait for several classes. A shared name with different portraits needs the player's class to disambiguate.
void Remember(Index &index, const std::string &name, const std::string &path)
{
	if (name.empty() || name.size() > 160) return;
	const auto key = NameKey(name);
	if (key.empty()) return;
	auto [entry, added] = index.emplace(key, path);
	if (!added && helpui::ImageKey(entry->second) != helpui::ImageKey(path)) entry->second.clear();
}

Index ReadIndex()
{
	std::string xml;
	if (!HelpGameText(xml) || xml.empty()) return {};
	const HelpDoc doc = ParseHelpXml(xml);
	Index index;
	for (const HelpTopic &topic : doc.topics) {
		for (const HelpEntry &e : topic.entries) {
			if (e.image.empty() || e.web) continue;
			const std::string key = helpui::ImageKey(e.image);
			// Only read icon files named by the mounted help, never a path from a player or match record.
			if (key.size() < 14 || key.size() > 240 || key.compare(0, 9, "ui/icons/") || key.compare(key.size() - 4, 4, ".bmp") ||
				key.find("..") != std::string::npos || key.find(':') != std::string::npos || key.find('\0') != std::string::npos) continue;
			if (e.target >= 0 && e.target < static_cast<int>(doc.topics.size())) {
				const HelpTopic &target = doc.topics[e.target];
				Remember(index, target.id, e.image);
				if (!target.entries.empty() && target.entries.front().large) Remember(index, target.entries.front().text, e.image);
				Remember(index, e.text, e.image);
			}
			else if (e.link.empty()) Remember(index, topic.id, e.image);
		}
	}
	return index;
}

Picture Load(const std::string &path)
{
	BattleImage image;
	if (!HelpGameImage(path, image) || image.w < 1 || image.h < 1 || image.w > 512 || image.h > 512) return {};
	helpui::KeyOut(image);
	// Painter::Image uses an opaque stretch. Replace the keyed background before filtering so the green mask cannot bleed into the edges.
	bool visible = false;
	for (uint32_t &pixel : image.bgra) {
		if (pixel >> 24) visible = true;
		else pixel = 0xff000000u | ui::PixelOf(ui::pal::bg);
	}
	return visible ? std::make_shared<const BattleImage>(ShrinkBattleImage(std::move(image), 128)) : nullptr;
}

}

std::shared_ptr<const BattleImage> EndHeroPortrait(const std::string &id)
{
	if (!ValidPortraitId(id)) return {};
	static uint64_t serial = 0;
	static std::map<std::string, Picture> cache;
	const uint64_t current = ModsListSerial();
	if (serial != current || cache.size() >= 256) {
		cache.clear();
		serial = current;
	}
	auto [entry, added] = cache.emplace(id, Picture());
	if (!added) return entry->second;
	std::vector<char> data;
	if (ReadGameFile(("data/classes/" + id + ".sc.xml").c_str(), 1, data)) {
		const auto path = HeroIconPath(std::string(data.begin(), data.end()), id);
		if (!path.empty()) entry->second = Load(path);
	}
	// Some versions of CHero4 refer to a missing Anibal.bmp but ship an icon under the class id.
	if (!entry->second) entry->second = Load("UI/icons/" + id + ".bmp");
	return entry->second;
}

std::shared_ptr<const BattleImage> EndPortrait(const std::string &unit)
{
	if (unit.empty() || unit.size() > 128) return {};
	static uint64_t serial = 0;
	static std::string language;
	static Index index;
	static std::map<std::string, Picture> cache;
	const uint64_t current = ModsListSerial();
	if (serial != current || language != ModsLanguage() || (index.empty() && cache.empty())) {
		index = ReadIndex();
		cache.clear();
		serial = current;
		language = ModsLanguage();
	}
	const auto known = cache.find(unit);
	if (known != cache.end()) return known->second;
	if (cache.size() >= 128) cache.clear();
	Picture &picture = cache[unit];
	auto match = index.find(NameKey(unit));
	if (match == index.end()) match = index.find(NameKey(ProfileUnitName(unit)));
	if (match != index.end() && !match->second.empty()) picture = Load(match->second);
	return picture;
}

void PaintEndPortrait(ui::Painter &p, const BattleImage &image, int x, int y, int size)
{
	if (size <= 0 || image.w <= 0 || image.h <= 0 || image.bgra.size() < static_cast<size_t>(image.w) * image.h) return;
	const int longest = std::max(image.w, image.h);
	const int w = std::max(1, (size * image.w + longest / 2) / longest);
	const int h = std::max(1, (size * image.h + longest / 2) / longest);
	p.Image(x + (size - w) / 2, y + (size - h) / 2, w, h, image.bgra.data(), image.w, image.h);
}
