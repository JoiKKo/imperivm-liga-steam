// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 THIONG
// Part of Imperivm Liga Steam. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#pragma once
// The low word of the room hash and the rules tag prevent desyncs between different movement simulations.
// Earlier marks reserved 0xc000 (/mfs1), 0xa000 (/mfs2), 0x6000 (/mfs3) and 0xe000 (/mfs4).
// Group orders, building exits, gates and pathfinding must all agree for a match to run in lockstep.

struct MoveMark {
	unsigned hash;
	const char *rules;
};

inline constexpr unsigned kMoveHashMark = 0x2000;
inline constexpr const char *kMoveRulesTag = "/mfs5";

inline MoveMark MoveMarkFor(bool active) { return active ? MoveMark{kMoveHashMark, kMoveRulesTag} : MoveMark{0, ""}; }
