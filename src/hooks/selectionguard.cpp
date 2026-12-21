// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 THIONG
// Part of Imperivm Resurrected. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#include <windows.h>

#include <cstdint>

#include "hooks/selectionguard.h"
#include "hooks/hookcount.h"
#include "core/log.h"
#include "addr/script.h"
#include "addr/ui.h"
#include "addr/engine.h"
#include "addr/world.h"

namespace {
typedef void(__fastcall *RebuildCommandList_t)(char *manager);
typedef void(__fastcall *SelectionRevalidate_t)(char *selection);
typedef void(__fastcall *SelectionClear_t)(char *selection);
typedef void *(__fastcall *IsKindOf_t)(char *object, void *unused, const char *className);
RebuildCommandList_t g_origRebuild = nullptr;

const unsigned kEffectiveSelection = 0xf0;
const unsigned kSelectionHead = 0x18;
const unsigned kSelectionSize = 0x1c;
const unsigned kObjectHandle = 8;

// Whether the object behind a selected handle is still a map object with that handle. When an adventure goes back to a
// map it left, the world is rebuilt but the effective selection still lists the handles of the old one; by then a handle
// may belong to a script object or to freed memory (a "Query" string where the vtable should be), and
// CSelectionManager::ApplySelection calls its virtual functions to clear the "selected" flag: a crash.
// IsKindOf is slot 1 of the object's virtual base, which the pointer at +4 locates, as the game casts: slot 1 of the object's own table
// is another function for some classes, Serialize for buildings (CVXBuilding::Serialize, 004e0eb0) and heroes (CVXHero::Serialize,
// 0052f8b0). Called there with the class name, they took the name for a save stream and crashed in CVXPersistSection (00681c50) each
// time the view was built again with a hero or a building selected (a rejoin's reload, a new window size), or wrote over memory.
bool IsSelectedMapObject(char *object, unsigned short handle)
{
	__try {
		if (*reinterpret_cast<unsigned short *>(object + kObjectHandle) != handle) return false;
		// Virtual tables live in gbr.exe's .rdata and their functions in its .text.
		const uintptr_t bases = *reinterpret_cast<uintptr_t *>(object + 4);
		if (bases < addr::kGameRdataBegin || bases >= addr::kGameRdataEnd) return false;
		const int offset = reinterpret_cast<const int *>(bases)[1];
		if (offset < 0 || offset > 0x10000) return false;
		char *base = object + 4 + offset;
		const uintptr_t vtable = *reinterpret_cast<uintptr_t *>(base);
		if (vtable < addr::kGameRdataBegin || vtable >= addr::kGameRdataEnd) return false;
		const uintptr_t isKindOf = reinterpret_cast<uintptr_t *>(vtable)[1];
		if (isKindOf < addr::kGameTextBegin || isKindOf >= addr::kGameTextEnd) return false;
		return reinterpret_cast<IsKindOf_t>(isKindOf)(base, nullptr, *reinterpret_cast<const char **>(addr::kMapObjClassName)) != nullptr;
	}
	__except (EXCEPTION_EXECUTE_HANDLER) {
		return false;
	}
}

// Revalidate handles missing from the table normally. A recycled non-null slot is unsafe even for
// Revalidate, so clear just the effective selection used by the local command bar in that case.
int CheckEffectiveSelection(char *manager)
{
	char *shown = manager + kEffectiveSelection;
	const auto *head = *reinterpret_cast<const selection::Node **>(shown + kSelectionHead);
	const unsigned size = *reinterpret_cast<unsigned *>(shown + kSelectionSize);
	int gone = 0, stale = 0;
	if (!size) return 0;
	const bool complete = selection::Walk(head, size, [&](uint16_t handle) {
		char *object = handle == 0xffff ? nullptr : reinterpret_cast<char **>(addr::kHandleTable)[handle];
		if (!object) ++gone;
		else if (!IsSelectedMapObject(object, handle)) ++stale;
	});
	if (!complete) return -1;
	if (!stale) return gone;
	LogW("game", "selection: %d of %u selected handles are stale; clearing the local command bar selection", stale, size);
	reinterpret_cast<SelectionClear_t>(addr::kSelectionClear)(shown);
	return 0;
}

void __fastcall HookRebuildCommandList(char *manager)
{
	if (manager) {
		char *selection = manager + kEffectiveSelection;
		const int gone = CheckEffectiveSelection(manager);
		if (gone < 0) return;
		if (gone) {
			LogW("game", "selection: %d selected objects no longer exist; the selection is checked again before its commands are rebuilt", gone);
			reinterpret_cast<SelectionRevalidate_t>(addr::kSelectionRevalidate)(selection);
		}
	}
	g_origRebuild(manager);
}
}

char *SelectionMapObject(unsigned short handle)
{
	if (handle == 0xffff) return nullptr;
	char *object = reinterpret_cast<char **>(addr::kHandleTable)[handle];
	return object && IsSelectedMapObject(object, handle) ? object : nullptr;
}

void DropStaleEffectiveSelection(void *manager)
{
	if (manager) CheckEffectiveSelection(static_cast<char *>(manager));
}

void InstallSelectionGuard(bool knownExe)
{
	if (!knownExe) return;
	if (!HookInstall(addr::kRebuildCommandList, &HookRebuildCommandList, &g_origRebuild)) {
		LogE("game", "selection: could not hook the rebuilding of the command bar; a crash of the original game when a selected object disappears stays possible");
		return;
	}
	LogD("game", "selection: objects that no longer exist are dropped before the command bar is rebuilt");
}
