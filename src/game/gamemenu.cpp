// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 THIONG
// Part of Imperivm Liga Steam. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#include "game/gamemenu.h"

#include <windows.h>

#include <algorithm>
#include <cstdint>
#include <vector>

#include "addr/net.h"
#include "addr/state.h"
#include "addr/ui.h"
#include "addr/world.h"
#include "core/log.h"
#include "game/bigmap.h"
#include "game/chat.h"
#include "game/gamehook.h"
#include "game/gamelayout.h"
#include "hooks/gamestate.h"

namespace {
const unsigned kMsgButtonClick = 0x12345604, kFlagVisible = 2, kFlagBusy = 0x100, kFlagDisabled = 0x200;
const size_t kTextBuffer = 0x98, kStatsCount = 0x60, kStatsPlayers = 0x64;
const int kMaxText = 512, kEndMenuLoad = 0x1001, kLoadKindScenario = 3, kLoadFromEndMenu = 3;

typedef int(__fastcall *IsKindOf_t)(void *obj, void *edx, const char *cls);
typedef bool(__fastcall *HasFlags_t)(void *window, void *edx, unsigned flags);
typedef void *(__fastcall *GetChild_t)(void *dlg, void *edx, int id, const char *cls);
typedef void(__fastcall *SendNotify_t)(void *ctrl, void *edx, int target, unsigned msg, int id, int value, int extra);
typedef void(__fastcall *ModifyFlags_t)(void *window, void *edx, unsigned set, unsigned clear, int invalidate);
typedef int(__fastcall *ConfirmSetup_t)(void *dlg, void *edx, const char *text, void *owner);

using MenuMessage = unsigned(__fastcall *)(void *, void *, int *);
MenuMessage g_origEndMessage = nullptr;

unsigned __fastcall HookEndMessage(void *dlg, void *edx, int *msg)
{
	if (FilterMatchRestart(msg, *reinterpret_cast<const int *>(addr::kEndMenuPendingAction))) return 0;
	return g_origEndMessage(dlg, edx, msg);
}

ConfirmSetup_t g_origConfirmSetup = nullptr;
void *g_confirm = nullptr;
std::string g_confirmText;
void *g_coveredStatistics = nullptr;
void *g_coveredEnd = nullptr;
std::vector<void *> g_hiddenStatsChildren;

int __fastcall HookConfirmSetup(void *dlg, void *edx, const char *text, void *owner)
{
	g_confirm = dlg;
	g_confirmText = text ? text : "";
	return g_origConfirmSetup(dlg, edx, text, owner);
}

bool HasFlags(void *window, unsigned flags)
{
	return reinterpret_cast<HasFlags_t>(addr::kWindowHasFlags)(window, nullptr, flags);
}

void SetVisible(void *window, bool visible)
{
	reinterpret_cast<ModifyFlags_t>(addr::kModifyFlags)(window, nullptr, visible ? kFlagVisible : 0, visible ? 0 : kFlagVisible, 1);
}

bool IsVisibleOfKind(char *w, uintptr_t nameAddr)
{
	__try {
		char *obj = w + 4 + *reinterpret_cast<int *>(*reinterpret_cast<char **>(w + 4) + 4);
		const char *cls = *reinterpret_cast<const char *const *>(nameAddr);
		if (reinterpret_cast<IsKindOf_t>((*reinterpret_cast<void ***>(obj))[1])(obj, nullptr, cls) == 0) return false;
		// Still attached to the desktop, but hidden so the transparent end menu cannot intercept map clicks.
		return (nameAddr == addr::kClassNameCVXUIEndGameMenu && w == g_coveredEnd) || HasFlags(w, kFlagVisible);
	}
	__except (EXCEPTION_EXECUTE_HANDLER) {
		return false;
	}
}

void *VisibleWindowOfKind(uintptr_t nameAddr)
{
	char *root = *reinterpret_cast<char **>(addr::kUIRoot);
	if (!root) return nullptr;
	int guard = 0;
	for (char *w = *reinterpret_cast<char **>(root + 0x20); w && guard < 64; w = *reinterpret_cast<char **>(w + 0x18), guard++) {
		if (IsVisibleOfKind(w, nameAddr)) return w;
	}
	return nullptr;
}

void *FindChild(void *dlg, int id, uintptr_t classAddr)
{
	return reinterpret_cast<GetChild_t>((*reinterpret_cast<void ***>(dlg))[0x7c / 4])(dlg, nullptr, id, *reinterpret_cast<const char **>(classAddr));
}

bool LogicallyVisible(void *dlg, void *child)
{
	return HasFlags(child, kFlagVisible) || (dlg == g_coveredStatistics &&
		std::find(g_hiddenStatsChildren.begin(), g_hiddenStatsChildren.end(), child) != g_hiddenStatsChildren.end());
}

int ReadWide(void *text, wchar_t *out, int size)
{
	int count = 0;
	__try {
		const wchar_t *from = *reinterpret_cast<const wchar_t **>(static_cast<char *>(text) + kTextBuffer);
		while (from && from[count] && count < size - 1) {
			out[count] = from[count];
			count++;
		}
	}
	__except (EXCEPTION_EXECUTE_HANDLER) {
		count = 0;
	}
	out[count] = 0;
	return count;
}
}

void InstallGameMenuHooks(bool knownExe)
{
	if (!knownExe) return;
	if (!HookFunction(addr::kEndMenuOnMessage, &HookEndMessage, &g_origEndMessage))
		LogE("ui", "could not guard the end menu against multiplayer restart");
	if (!HookFunction(addr::kConfirmSetup, &HookConfirmSetup, &g_origConfirmSetup)) {
		LogE("ui", "could not hook the confirmation dialog");
	}
}

void *GameMenuVisible() { return VisibleWindowOfKind(addr::kClassNameCVXUIGameMenu); }

void *EndMenuVisible() { return VisibleWindowOfKind(addr::kClassNameCVXUIEndGameMenu); }

bool EndMenuCovered() { return g_coveredEnd != nullptr; }

bool EndMenuCanSelect(int x, int y)
{
	// A command still waiting for its target must not turn a selection into an order.
	const char *manager = *reinterpret_cast<const char **>(addr::kSelectionManager);
	return manager && !Field<void *>(manager, layout::kManagerArmed) && (BigMapShown() || GameMapWindowAt(x, y));
}

void *StatisticsOpen() { return *reinterpret_cast<void **>(addr::kStatisticsDlg); }

StatisticsPaintArea CoveredStatistics()
{
	void *covered = g_coveredEnd ? g_coveredEnd : g_coveredStatistics;
	if (!covered || covered != (g_coveredEnd ? EndMenuVisible() : StatisticsOpen())) return {};
	// The native window stores four inclusive screen coordinates.
	const short *bounds = reinterpret_cast<const short *>(static_cast<const char *>(covered) + 0x10);
	return {covered, bounds[0], bounds[1], bounds[2] + 1, bounds[3] + 1};
}

void SetCoveredStatistics(void *dlg)
{
#ifdef IMPERIVM_STEAM_LEAGUE
	if (g_coveredEnd && g_coveredEnd != dlg) {
		if (EndMenuVisible() == g_coveredEnd) SetVisible(g_coveredEnd, true);
		g_coveredEnd = nullptr;
	}
	if (dlg && !StatisticsOpen() && dlg == EndMenuVisible()) {
		// ENDGAMEMENU is non-modal. Hide the parent, leaving the children's visibility intact for NativeButton and NativeText.
		g_coveredEnd = dlg;
		if (HasFlags(dlg, kFlagVisible)) SetVisible(dlg, false);
		dlg = nullptr;
	}
#endif
	if (!dlg && !g_coveredStatistics) return;
	void *current = StatisticsOpen();
	if (current != g_coveredStatistics) {
		g_hiddenStatsChildren.clear();
		g_coveredStatistics = nullptr;
	}
	if (dlg == g_coveredStatistics || (dlg && dlg != current)) return;
	// The dialog itself is transparent and retains modal input. Its frames, labels and buttons are children.
	for (char *child = *reinterpret_cast<char **>(static_cast<char *>(current) + 0x20); child; child = *reinterpret_cast<char **>(child + 0x18)) {
		if (dlg) {
			if (!HasFlags(child, kFlagVisible)) continue;
			g_hiddenStatsChildren.push_back(child);
			SetVisible(child, false);
		}
		else if (std::find(g_hiddenStatsChildren.begin(), g_hiddenStatsChildren.end(), child) != g_hiddenStatsChildren.end()) {
			SetVisible(child, true);
		}
	}
	g_coveredStatistics = dlg;
	if (!dlg) g_hiddenStatsChildren.clear();
	reinterpret_cast<void(__fastcall *)(void *, void *, int, int)>(addr::kInvalidateRect)(current, nullptr, 0, 1);
}

void HideNativeDialog(void *dlg, bool keepControls)
{
	for (char *child = *reinterpret_cast<char **>(static_cast<char *>(dlg) + 0x20); child; child = *reinterpret_cast<char **>(child + 0x18)) {
		if (!HasFlags(child, kFlagVisible)) continue;
		if (keepControls && (IsVisibleOfKind(child, addr::kClassNameCUIButton) || IsVisibleOfKind(child, addr::kClassNameCUITextW))) continue;
		SetVisible(child, false);
	}
}

void *ConfirmOpen()
{
	if (!g_origConfirmSetup) return nullptr;
	if (!*reinterpret_cast<void **>(addr::kConfirmDlg)) g_confirm = nullptr;
	return g_confirm;
}

std::string ConfirmText()
{
	return g_confirmText;
}

NativeButtonState NativeButton(void *dlg, int id)
{
	NativeButtonState state;
	void *button = FindChild(dlg, id, addr::kClassNameCUIButton);
	if (!button) return state;
	state.exists = true;
	state.visible = LogicallyVisible(dlg, button);
	state.enabled = !HasFlags(button, kFlagDisabled) && !HasFlags(button, kFlagBusy);
	return state;
}

void NativeButtonClick(void *dlg, int id)
{
	void *button = FindChild(dlg, id, addr::kClassNameCUIButton);
	if (!button) return;
	char *b = static_cast<char *>(button);
	reinterpret_cast<SendNotify_t>((*reinterpret_cast<void ***>(button))[0x6c / 4])(button, nullptr, *reinterpret_cast<int *>(b + 0x34), kMsgButtonClick,
		*reinterpret_cast<int *>(b + 0x30), *reinterpret_cast<short *>(b + 0x7e), 0);
}

void NativeButtonSetVisible(void *dlg, int id, bool visible)
{
	void *button = FindChild(dlg, id, addr::kClassNameCUIButton);
	if (!button) return;
	SetVisible(button, visible);
}

bool NativeWindowVisible(void *window)
{
	return window && HasFlags(window, kFlagVisible);
}

bool GameHasSeveralHumans()
{
	return reinterpret_cast<bool(__cdecl *)()>(addr::kMultiHumans)();
}

bool GameRestartBlocked()
{
	if (!GameIsMultiplayer()) return false;
	const bool demo = reinterpret_cast<int(__cdecl *)()>(addr::kIsDemoPlayback)() != 0;
	// Coordinated turns clear the native gate. The original slot addresses
	// are preserved for rejoining and still identify the network match.
	const auto transport = *reinterpret_cast<const char *const *>(addr::kTransport);
	const auto gate = transport ? Field<const char *>(transport, 0x50) : nullptr;
	return BlockMatchRestart(true, demo, gate && Field<uint8_t>(gate, 0x108), GameHasSeveralHumans());
}

void HideMatchRestart(void *dlg)
{
	if (!GameRestartBlocked()) return;
	void *button = FindChild(dlg, kGameRestart, addr::kClassNameCUIButton);
	if (button) reinterpret_cast<ModifyFlags_t>(addr::kModifyFlags)(button, nullptr, kFlagDisabled, kFlagVisible, 1);
}

bool FilterMatchRestart(int *msg, int pendingAction)
{
	if (!msg) return false;
	if (GameMenuConfirmedRestart(msg, pendingAction) && GameRestartBlocked()) {
		// Use the native cancel path to restore the dialog and clear the pending action.
		msg[0x14 / 4] = 1;
		return false;
	}
	if (static_cast<unsigned>(msg[0x10 / 4]) != kMsgButtonClick) return false;
	void *sender = reinterpret_cast<void *>(msg[0xc / 4]);
	if (!sender) return false;
	using GetId = int(__fastcall *)(void *);
	const int id = reinterpret_cast<GetId>((*reinterpret_cast<void ***>(sender))[0x1c / 4])(sender);
	return id == kGameRestart && GameRestartBlocked();
}

void EndMenuLoadGame(void *dlg)
{
	// The game's own handler only knows adventures and single games, and does nothing in a skirmish, which is a CVXGameMultiplayer.
	if (!GameIsMultiplayer()) {
		NativeButtonClick(dlg, kEndMenuLoad);
		return;
	}
	if (*reinterpret_cast<void **>(addr::kSelectionManager)) reinterpret_cast<void(__cdecl *)()>(addr::kPostCloseGameMenu)();
	reinterpret_cast<const char *(__cdecl *)(int, int)>(addr::kShowLoadDialog)(kLoadKindScenario, kLoadFromEndMenu);
}

void ToggleGameMenu()
{
	void *manager = *reinterpret_cast<void **>(addr::kSelectionManager);
	if (manager) reinterpret_cast<void(__fastcall *)(void *)>(addr::kToggleGameMenu)(manager);
}

std::string NativeText(void *dlg, int id)
{
	void *text = FindChild(dlg, id, addr::kClassNameCUITextW);
	if (!text || !LogicallyVisible(dlg, text)) return std::string();
	wchar_t wide[kMaxText];
	if (ReadWide(text, wide, kMaxText) == 0) return std::string();
	char utf8[kMaxText * 3];
	const int n = WideCharToMultiByte(CP_UTF8, 0, wide, -1, utf8, sizeof(utf8), nullptr, nullptr);
	return n > 0 ? std::string(utf8) : std::string();
}

int StatisticsPlayerCount(void *dlg)
{
	return *reinterpret_cast<int *>(static_cast<char *>(dlg) + kStatsCount);
}

int StatisticsPlayerIndex(void *dlg, int row)
{
	return *reinterpret_cast<int *>(static_cast<char *>(dlg) + kStatsPlayers + row * 4);
}
