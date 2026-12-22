// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Imperivm Liga Steam contributors
// Part of Imperivm Liga Steam. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#pragma once

// One player's military production. A class lives for the whole map. Keep only its address in the simulation callback,
// without allocating or translating any names there.
class UnitProduction {
public:
	struct Entry {
		const char *type = nullptr;
		unsigned count = 0;
	};

	void Clear()
	{
		game_ = nullptr;
		used_ = total_ = 0;
	}

	void Observe(const void *game, const char *type, unsigned before, unsigned after)
	{
		if (!game || before == after) return;
		if (game != game_ || !before) {
			Clear();
			game_ = game;
		}
		if (!type || before != total_ || after <= before || after != before + 1) {
			Clear();
			return;
		}
		unsigned i = 0;
		while (i < used_ && entries_[i].type != type) ++i;
		if (i == kMaxClasses) {
			Clear();
			return;
		}
		if (i == used_) entries_[used_++] = {type, 0};
		++entries_[i].count;
		total_ = after;
	}

	Entry MostUsed(const void *game, unsigned produced) const
	{
		// A save carries the total but only gold spent per class. A partial count would favour units acquired after loading.
		if (game != game_ || total_ != produced) return {};
		Entry best;
		for (unsigned i = 0; i < used_; ++i) {
			if (entries_[i].count > best.count) best = entries_[i];
		}
		return best;
	}

private:
	static constexpr unsigned kMaxClasses = 256;
	const void *game_ = nullptr;
	unsigned used_ = 0, total_ = 0;
	Entry entries_[kMaxClasses];
};
