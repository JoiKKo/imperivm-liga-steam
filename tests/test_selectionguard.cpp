// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Imperivm Liga Steam contributors
// Part of Imperivm Resurrected. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#include "check.h"

#include <vector>

#include "hooks/selectionguard.h"
#include "hooks/handleguard.h"

int main()
{
	selection::Node head{}, archer{}, hero{};
	std::vector<uint16_t> seen;
	const auto read = [&](const selection::Node *list, unsigned size) {
		seen.clear();
		return selection::Walk(list, size, [&](uint16_t h) { seen.push_back(h); });
	};
	head.next = head.prev = &head;
	CHECK(!read(nullptr, 1));
	CHECK(read(&head, 0) && seen.empty());
	CHECK(!read(&head, 1));
	archer.handle = 7;
	hero.handle = 12;
	head.next = &archer;
	archer.prev = &head;
	archer.next = &hero;
	hero.prev = &archer;
	hero.next = &head;
	head.prev = &hero;
	CHECK(read(&head, 2) && seen.size() == 2 && seen[0] == 7 && seen[1] == 12);
	CHECK(!read(&head, 1));
	CHECK(!read(&head, 3));
	CHECK(!read(&head, ~0u) && seen.empty());
	archer.next = nullptr;
	CHECK(!read(&head, 2));
	archer.next = &archer;
	CHECK(!read(&head, 2) && seen.size() == 1);
	head.next = &hero;
	CHECK(!read(&head, 1) && seen.empty());
	hero.prev = &head;
	CHECK(read(&head, 1) && seen.size() == 1 && seen[0] == 12);
#if defined(_MSC_VER) && defined(_M_IX86)
	head.next = reinterpret_cast<selection::Node *>(1);
	CHECK(!read(&head, 1));
	alignas(void *) char game[0x12cc + 800 * 16]{}, army[0x14]{}, squad{};
	char *slots[] = {nullptr, &squad};
	CHECK(!FindArmySquad(nullptr, 0x13));
	CHECK(!FindArmySquad(game, 0x13));
	*reinterpret_cast<char **>(game + 0x12cc + 3 * 800 + 0x8c) = army;
	*reinterpret_cast<char ***>(army + 0xc) = slots;
	*reinterpret_cast<char ***>(army + 0x10) = slots + 2;
	CHECK(!FindArmySquad(game, 0x03));
	CHECK(FindArmySquad(game, 0x13) == &squad);
	CHECK(!FindArmySquad(game, 0x14));
	CHECK(!FindArmySquad(game, 0x23));
	*reinterpret_cast<char ***>(army + 0x10) = slots + 1;
	CHECK(!FindArmySquad(game, 0x13));
#endif
	return test::Summary("selectionguard");
}
