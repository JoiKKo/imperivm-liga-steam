// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Imperivm Liga Steam contributors
// Part of Imperivm Liga Steam. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#pragma once

// A release can supply a project ref and a revocable, write-only public ticket.
// Never put a database password, administrative token or Supabase secret here.
namespace telemetry {
#if defined(LIGA_PROJECT_REF) && defined(LIGA_PUBLIC_TICKET)
inline constexpr char kProject[] = LIGA_PROJECT_REF;
inline constexpr char kWriteTicket[] = LIGA_PUBLIC_TICKET;
#else
inline constexpr char kProject[] = "";
inline constexpr char kWriteTicket[] = "";
#endif
constexpr const char *ConsentTarget(const char *project) { return *project ? project : "local-v1"; }
inline constexpr const char *kConsent = ConsentTarget(kProject);
}
