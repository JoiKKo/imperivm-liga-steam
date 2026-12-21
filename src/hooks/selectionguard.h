// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 THIONG
// Part of Imperivm Resurrected. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#pragma once

#include <cstdint>
#ifdef _MSC_VER
#include <windows.h>
#endif

namespace selection {
// The engine's list has a circular sentinel. An attachment can replace several entries at once.
struct Node {
	Node *next, *prev;
	union {
		uint16_t handle;
		void *cls;
	};
};

template <class Visit> bool WalkNodes(const Node *head, unsigned size, Visit &visit)
{
	if (!head || size > 0xffff) return false;
	const Node *previous = head, *node = head->next;
	for (unsigned i = 0; i < size; ++i) {
		if (!node || node == head || node->prev != previous) return false;
		visit(node->handle);
		previous = node;
		node = node->next;
	}
	return node == head && head->prev == previous;
}

template <class Visit> bool Walk(const Node *head, unsigned size, Visit visit)
{
#ifdef _MSC_VER
	// A detach can leave the old chain pointing into a released allocation.
	__try {
		return WalkNodes(head, size, visit);
	}
	__except (GetExceptionCode() == EXCEPTION_ACCESS_VIOLATION ? EXCEPTION_EXECUTE_HANDLER : EXCEPTION_CONTINUE_SEARCH) {
		return false;
	}
#else
	return WalkNodes(head, size, visit);
#endif
}
}

void InstallSelectionGuard(bool knownExe);
// Called as the game sets up the selection bars for a player (a world was just created): empties the effective selection
// when it still holds objects of a world that is gone.
void DropStaleEffectiveSelection(void *manager);
// The live map object in this slot. The engine retains stale pointers when it recycles a handle.
char *SelectionMapObject(unsigned short handle);
