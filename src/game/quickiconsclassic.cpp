// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 THIONG
// Part of Imperivm Resurrected. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#include "game/quickiconsclassic.h"

#define NOMINMAX
#include <windows.h>
#include <intrin.h>

#include <cstdint>

#include "addr/state.h"
#include "addr/world.h"
#include "core/log.h"
#include "game/bigmap.h"
#include "game/gamehook.h"
#include "game/gamelayout.h"
#include "game/quickicons.h"

namespace {
using DrawNotices = void(__fastcall *)(void *, void *, void *, const int *);
using DrawIcon = void(__fastcall *)(void *, void *, void *, int);
using Mouse = int(__fastcall *)(void *, void *, int, short *);

DrawNotices g_drawNotices = nullptr;
Mouse g_noticeMouse = nullptr;
bool g_enabled = false;
void *g_hoverBar = nullptr;

void *ClassicBar()
{
	const char *game = *reinterpret_cast<const char **>(addr::kGame);
	void *bar = *reinterpret_cast<void **>(addr::kQuickIconBarGlobal);
	if (!game || !bar || !BigMapShown() || *reinterpret_cast<int *>(addr::kViewLocked) ||
		!*reinterpret_cast<void **>(addr::kMap) || !*reinterpret_cast<void **>(addr::kVisibleMgr) ||
		!*reinterpret_cast<void **>(addr::kSelectionManager) || *reinterpret_cast<int *>(addr::kEditorMode) ||
		*reinterpret_cast<int *>(addr::kLoadingSavedGame) || *reinterpret_cast<int *>(addr::kLoadRequest) ||
		reinterpret_cast<int(__cdecl *)()>(addr::kIsDemoPlayback)()) return nullptr;
	const char *player = layout::LocalPlayer(game);
	if (!player) return nullptr;
	const int id = Field<int>(player, layout::kPlayerId);
	if (id < 0 || id >= layout::kSettingsEntryCount || player != layout::PlayerAt(game, id) ||
		Field<int>(player, layout::kPlayerState) != layout::kStatePlaying ||
		Field<unsigned>(player, layout::kPlayerControl) >= layout::kControlNeutral) return nullptr;
	return bar;
}

void DrawAt(void *icon, void *surface, const int *origin)
{
	// UpdateRect stores the ground view origin plus the local hit rectangle's top-left.
	// Use the classic window origin for Draw only, leaving both views' hit rectangles intact.
	const int x = Field<int>(icon, 0x34), y = Field<int>(icon, 0x38);
	__try {
		At<int>(icon, 0x34) = origin[0] + Field<int>(icon, 0x84);
		At<int>(icon, 0x38) = origin[1] + Field<int>(icon, 0x88);
		reinterpret_cast<DrawIcon>(addr::kQuickIconDraw)(icon, nullptr, surface, 0);
	}
	__finally {
		At<int>(icon, 0x34) = x;
		At<int>(icon, 0x38) = y;
	}
}

void __fastcall HookDrawNotices(void *manager, void *edx, void *surface, const int *origin)
{
	g_drawNotices(manager, edx, surface, origin);
	if (!g_enabled || !surface || !origin) return;
	__try {
		if (!ClassicBar()) return;
		for (int slot = 0; slot < 10; ++slot) {
			if (void *icon = QuickIconAt(slot)) DrawAt(icon, surface, origin);
		}
	}
	__except (EXCEPTION_EXECUTE_HANDLER) {
		g_enabled = false;
		LogE("game", "classic map: failed to draw shortcut icons, disabled");
	}
}

bool BarMouse(int message, short *point)
{
	__try {
		void *bar = ClassicBar();
		if (!bar) return false;
		const bool hit = QuickIconGroupAt(point) >= 0;
		// Give the native bar one leave event for its tooltip. On other misses it would reset placement mode.
		if (!hit && g_hoverBar != bar) return false;
		g_hoverBar = hit ? bar : nullptr;
		short local[2] = {point[0], point[1]};
		return reinterpret_cast<Mouse>(addr::kQuickIconBarOnMouse)(bar, nullptr, message, local) == 0;
	}
	__except (EXCEPTION_EXECUTE_HANDLER) {
		g_enabled = false;
		LogE("game", "classic map: failed to handle shortcut icons, disabled");
		return false;
	}
}

int __fastcall HookNoticeMouse(void *manager, void *edx, int message, short *point)
{
	const uintptr_t caller = reinterpret_cast<uintptr_t>(_ReturnAddress());
	if (g_enabled && point && (caller == addr::kZoomMapAfterNoticeMouse || caller == addr::kZoomMapIconAfterNoticeMouse) &&
		BarMouse(message, point)) return 0;
	return g_noticeMouse(manager, edx, message, point);
}
}

void InstallQuickIconsClassic(bool knownExe)
{
	if (!knownExe) return;
	g_enabled = HookFunction(addr::kNotificationMgrDrawOnZoomMap, &HookDrawNotices, &g_drawNotices) &&
		HookFunction(addr::kNotificationMgrOnMouse, &HookNoticeMouse, &g_noticeMouse);
	if (!g_enabled) LogE("game", "classic map: shortcut icons unavailable");
}
