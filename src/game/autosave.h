// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 THIONG
// Part of Imperivm Liga Steam. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#pragma once
#include <cstdint>
#include <string>

class FinalSave {
public:
	bool Due(uint32_t turn, uint32_t endTurn, bool savePending)
	{
		if (!savePending) pendingPath.clear();
		if (!endTurn) {
			if (turn) played = true;
			return false;
		}
		// The engine still simulates the last turn. A local defeat can also precede the end by many turns.
		return played && !attempted && turn > endTurn && !savePending;
	}

	void Attempted(const std::string &path)
	{
		attempted = true;
		pendingPath = path;
	}

	bool Owns(const std::string &path) const
	{
		return !pendingPath.empty() && pendingPath == path;
	}

private:
	bool played = false;
	bool attempted = false;
	std::string pendingPath;
};

void InstallAutosave(bool knownExe);
void AutosaveTick();
void CancelPendingFinalSave();
std::string AutosaveRequestNamed(const std::string &name);
bool AutosavePending();
