// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Imperivm Liga Steam contributors
// Part of Imperivm Liga Steam. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#include "check.h"

#include "game/visualstate.h"

namespace {
struct Visual {
	int calls = 0, state = -1, direction = -1;
	const int *point = nullptr;
};

void __fastcall Set(void *visual, void *, int state, int direction, const int *point)
{
	Visual &v = *static_cast<Visual *>(visual);
	v.calls++;
	v.state = state;
	v.direction = direction;
	v.point = point;
}
}

int main()
{
	Visual v;
	const int point[] = {50, 75};
	visualstate::Apply(Set, &v, nullptr, -1, 2, nullptr);
	visualstate::Apply(Set, &v, nullptr, -2, 1, point);
	CHECK_EQ(v.calls, 0);
	visualstate::Apply(Set, &v, nullptr, 0, 2, nullptr);
	CHECK(v.calls == 1 && v.state == 0 && v.direction == 2 && !v.point);
	visualstate::Apply(Set, &v, nullptr, 3, 5, point);
	CHECK(v.calls == 2 && v.state == 3 && v.direction == 5 && v.point == point);
	return test::Summary("visualstate");
}
