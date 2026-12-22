// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Imperivm Liga Steam contributors
// Part of Imperivm Liga Steam. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#pragma once

namespace visualstate {

using SetState = void(__fastcall *)(void *visual, void *edx, int state, int direction, const int *point);

// Turning during an animation gives -1 for the still state. SetState stops the animation timer before checking only the upper
// bound, so a negative state would reach GetAnimImage and GetAnimOffset as an index before the entity's first state.
inline void Apply(SetState set, void *visual, void *edx, int state, int direction, const int *point)
{
	if (state >= 0) set(visual, edx, state, direction, point);
}

}
