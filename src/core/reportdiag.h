// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Imperivm Liga Steam contributors
// Part of Imperivm Liga Steam. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#pragma once

#include <string>
#include <vector>

#include "core/json.h"

// Only feed the same redacted, size-limited text that goes into the ZIP.
class ReportDiagnosis {
public:
	void Add(const std::string &name, const std::string &clean, unsigned long long modified);
	Json Index() const;
	static std::string Summary(const Json &index);

private:
	struct Session {
		unsigned long long modified = 0;
		std::vector<Json> incidents;
		Json stats = Json::MakeObject();
	};
	std::vector<Session> sessions_;
	Json cancellation_;
};
