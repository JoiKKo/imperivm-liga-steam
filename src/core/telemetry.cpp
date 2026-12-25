// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Imperivm Liga Steam contributors
// Part of Imperivm Liga Steam. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#define NOMINMAX
#include <windows.h>
#include <bcrypt.h>
#include <winhttp.h>
#include <wincrypt.h>

#include <algorithm>
#include <cstdio>
#include <cstring>

#include "core/buildid.h"
#include "core/sha256.h"
#include "core/telemetry.h"
#include "core/telemetry_target.h"
#include "core/version_info.h"
#include "core/winpath.h"

namespace telemetry {
#ifdef IMPERIVM_TELEMETRY_WORKER_TEST
bool MockUpload(const std::string &body);
bool WorkerBusy() noexcept;
#endif
namespace {
constexpr unsigned kSlots = 64, kBytes = 16384, kRam = 8;
constexpr ULONGLONG kWeek = 7ull * 86400 * 10000000;
struct Buffer {
	Report active, out[kRam];
	unsigned seq = 0, first = 0, count = 0;
	bool open = false;
};
Buffer g;
SRWLOCK g_lock = SRWLOCK_INIT;
std::atomic<unsigned> g_epoch{0}, g_queued{0}, g_clear{0};
std::atomic<bool> g_running{false}, g_shutdown{false}, g_previous{false};
std::atomic<uint64_t> g_previousStart{0};
std::atomic<unsigned> g_checkpoint{0};
std::atomic<unsigned> g_code{0}, g_module{0}, g_offset{0};

template<class F> void Observe(F fn) noexcept
{
	if (!enabled.load(std::memory_order_relaxed) || !TryAcquireSRWLockExclusive(&g_lock)) return;
	if (enabled.load()) fn();
	ReleaseSRWLockExclusive(&g_lock);
}

void Push(const Report &r)
{
	if (g.count == kRam) {
		g.first = (g.first + 1) % kRam;
		--g.count;
	}
	g.out[(g.first + g.count++) % kRam] = r;
}

void Finish(unsigned flags)
{
	if (!g.open) return;
	g.active.flags |= flags;
	if (exceptions.exchange(0)) g.active.flags |= Exception;
	g.active.code = g_code.exchange(0);
	g.active.module = g_module.exchange(0);
	g.active.offset = g_offset.exchange(0);
	Push(g.active);
	g.open = false;
	g.active = {};
	++g_checkpoint;
}

bool RandomId(char (&id)[33])
{
	unsigned char bytes[16] = {};
	if (BCryptGenRandom(nullptr, bytes, sizeof(bytes), BCRYPT_USE_SYSTEM_PREFERRED_RNG) < 0) return false;
	const char digits[] = "0123456789abcdef";
	for (int i = 0; i < 16; ++i) {
		id[i * 2] = digits[bytes[i] >> 4];
		id[i * 2 + 1] = digits[bytes[i] & 15];
	}
	id[32] = 0;
	return true;
}

bool Allowed(unsigned epoch)
{
	return enabled.load() && !g_shutdown.load() && g_epoch.load() == epoch;
}

bool Idle(unsigned epoch)
{
	return Allowed(epoch) && !playing.load();
}

#if defined(IMPERIVM_TELEMETRY_WORKER_TEST)
bool Post(const std::string &body, unsigned epoch)
{
	return Idle(epoch) && MockUpload(body);
}
#elif !defined(IMPERIVM_TELEMETRY_TEST)
bool Post(const std::string &body, unsigned epoch)
{
	if (!Connected() || !Idle(epoch)) return false;
	const auto host = winpath::Widen(std::string(kProject) + ".supabase.co", CP_UTF8);
	const auto headers = winpath::Widen(std::string("Content-Type: application/json\r\nX-Liga-Ticket: ") + kWriteTicket + "\r\n", CP_UTF8);
	HINTERNET session = WinHttpOpen(L"LigaSteam/1", WINHTTP_ACCESS_TYPE_NO_PROXY, nullptr, nullptr, 0);
	if (!session) return false;
	WinHttpSetTimeouts(session, 2500, 2500, 3000, 4000);
	HINTERNET connection = WinHttpConnect(session, host.c_str(), INTERNET_DEFAULT_HTTPS_PORT, 0);
	HINTERNET request = connection ? WinHttpOpenRequest(connection, L"POST", L"/functions/v1/liga-telemetry", nullptr, nullptr,
		nullptr, WINHTTP_FLAG_SECURE) : nullptr;
	DWORD disable = WINHTTP_DISABLE_REDIRECTS | WINHTTP_DISABLE_COOKIES, status = 0, size = sizeof(status);
	bool ok = request && WinHttpSetOption(request, WINHTTP_OPTION_DISABLE_FEATURE, &disable, sizeof(disable)) && Idle(epoch) &&
		WinHttpSendRequest(request, headers.c_str(), static_cast<DWORD>(-1), const_cast<char *>(body.data()),
			static_cast<DWORD>(body.size()), static_cast<DWORD>(body.size()), 0) &&
		WinHttpReceiveResponse(request, nullptr) &&
		WinHttpQueryHeaders(request, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, nullptr, &status, &size, nullptr) &&
		status == 200;
	if (request) WinHttpCloseHandle(request);
	if (connection) WinHttpCloseHandle(connection);
	WinHttpCloseHandle(session);
	return ok;
}
#endif

// Only this worker touches the queue. The index is bounded even when the network is down.
struct Queue {
	std::wstring dir;
	std::wstring Path(unsigned i) const
	{
		if (i == kSlots) return dir + L"\\active-v2.bin";
		return dir + L"\\event-" + std::to_wstring(i) + L".bin";
	}

	bool Prepare()
	{
		if (!CreateDirectoryW(dir.c_str(), nullptr) && GetLastError() != ERROR_ALREADY_EXISTS) return false;
		DWORD attr = GetFileAttributesW(dir.c_str());
		return attr != INVALID_FILE_ATTRIBUTES && (attr & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) == FILE_ATTRIBUTE_DIRECTORY;
	}

	unsigned Scan(bool purge, unsigned &oldest, unsigned &slot)
	{
		FILETIME ft;
		GetSystemTimeAsFileTime(&ft);
		const auto time = [](FILETIME t) { return (static_cast<ULONGLONG>(t.dwHighDateTime) << 32) | t.dwLowDateTime; };
		const auto now = time(ft);
		unsigned count = 0;
		ULONGLONG first = ~0ull;
		oldest = slot = kSlots;
		for (unsigned i = 0; i < kSlots; ++i) {
			const auto path = Path(i);
			WIN32_FILE_ATTRIBUTE_DATA a = {};
			if (GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &a)) {
				if (a.dwFileAttributes & (FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_DIRECTORY)) continue;
				const auto created = time(a.ftLastWriteTime);
				if (!purge && !a.nFileSizeHigh && a.nFileSizeLow && a.nFileSizeLow <= kBytes && created <= now && now - created < kWeek) {
					if (created < first) {
						first = created;
						oldest = i;
					}
					++count;
					continue;
				}
				if (!DeleteFileW(path.c_str())) continue;
			}
			if (slot == kSlots) slot = i;
		}
		return count;
	}

	bool Store(unsigned slot, const std::string &body)
	{
		if (slot > kSlots || body.empty() || body.size() > kBytes) return false;
		DATA_BLOB in{static_cast<DWORD>(body.size()), reinterpret_cast<BYTE *>(const_cast<char *>(body.data()))}, out{};
		if (!CryptProtectData(&in, L"Liga v1", nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &out)) return false;
		const auto path = Path(slot);
		HANDLE f = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
		DWORD n = 0;
		bool ok = f != INVALID_HANDLE_VALUE && out.cbData <= kBytes && WriteFile(f, out.pbData, out.cbData, &n, nullptr) && n == out.cbData;
		if (f != INVALID_HANDLE_VALUE) {
			CloseHandle(f);
			if (!ok) DeleteFileW(path.c_str());
		}
		LocalFree(out.pbData);
		return ok;
	}

	std::string Read(unsigned slot)
	{
		BYTE b[kBytes] = {};
		HANDLE f = CreateFileW(Path(slot).c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
		if (f == INVALID_HANDLE_VALUE) return {};
		DWORD n = 0;
		bool ok = ReadFile(f, b, sizeof(b), &n, nullptr) && n;
		CloseHandle(f);
		DATA_BLOB in{n, b}, out{};
		if (!ok || !CryptUnprotectData(&in, nullptr, nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &out)) return {};
		std::string body(reinterpret_cast<const char *>(out.pbData), out.cbData);
		LocalFree(out.pbData);
		return body;
	}
};

#ifndef IMPERIVM_TELEMETRY_TEST
uint64_t ProcessStart()
{
	FILETIME start, end, kernel, user;
	if (!GetProcessTimes(GetCurrentProcess(), &start, &end, &kernel, &user)) return 0;
	return (static_cast<uint64_t>(start.dwHighDateTime) << 32) | start.dwLowDateTime;
}

// The extra encrypted slot never enters Scan. Recover it only for the process
// whose session lock survived, before the next game can write another marker.
bool Recover(Queue &q, uint64_t previous, unsigned epoch)
{
	if (!previous) return false;
	FILETIME ft;
	GetSystemTimeAsFileTime(&ft);
	const auto now = (static_cast<uint64_t>(ft.dwHighDateTime) << 32) | ft.dwLowDateTime;
	if (now < previous || now - previous >= kWeek) return false;
	const auto prefix = std::to_string(previous) + "/";
	const auto saved = q.Read(kSlots);
	if (saved.compare(0, prefix.size(), prefix) != 0) return false;
	const auto body = saved.substr(prefix.size());
	if (!shareName.load() && body.find("\"player\":\"\"") == std::string::npos) return false;
	unsigned oldest, slot;
	q.Scan(false, oldest, slot);
	if (!Allowed(epoch)) return false;
	if (slot == kSlots && oldest < kSlots && DeleteFileW(q.Path(oldest).c_str())) slot = oldest;
	return slot < kSlots && q.Store(slot, body);
}

void Checkpoint(Queue &q, uint64_t start, unsigned epoch, unsigned &written)
{
	const unsigned current = g_checkpoint.load();
	if (current == written || !start) return;
	Report active;
	if (!TryAcquireSRWLockShared(&g_lock)) return;
	const bool open = g.open && g.active.seat && g.active.started;
	if (open) active = g.active;
	ReleaseSRWLockShared(&g_lock);
	if (!Allowed(epoch)) return;
	written = current;
	DeleteFileW(q.Path(kSlots).c_str());
	if (!open) return;
	char id[33] = {};
	if (!RandomId(id)) return;
	if (!(active.flags & (WindowClosing | QuitConfirmed))) active.flags |= Unclean;
	if (exceptions.load()) {
		active.flags |= Exception;
		active.code = g_code.load();
		active.module = g_module.load();
		active.offset = active.module ? g_offset.load() : 0;
	}
	const auto body = active.Encode(id, IMPERIVM_VERSION_TEXT, BuildShortId(BuildSha256()));
	if (Allowed(epoch) && !body.empty()) q.Store(kSlots, std::to_string(start) + "/" + body);
}

void Work()
{
	Queue q{winpath::Widen(winpath::GameDir(), CP_ACP) + L"\\liga-telemetry-" + winpath::Widen(kConsent, CP_UTF8)};
	if (!q.Prepare()) {
		g_clear = 0;
		return;
	}
	unsigned failures = 0, next = 0, oldest = kSlots, slot = kSlots;
	const auto start = ProcessStart();
	unsigned written = 0;
	bool scan = true;
	const unsigned initial = g_epoch.load();
	if (g_previous.load() && Allowed(initial) && !g_clear && Recover(q, g_previousStart.load(), initial)) g_previous = false;
	DeleteFileW(q.Path(kSlots).c_str());
	while (!g_shutdown.load()) {
		unsigned epoch = g_epoch.load();
		if (g_clear.exchange(0)) {
			q.Scan(true, oldest, slot);
			DeleteFileW(q.Path(kSlots).c_str());
			written = 0;
			g_queued = 0;
			scan = true;
		}
		if (!Allowed(epoch)) return;
		Checkpoint(q, start, epoch, written);
		if (playing.load()) {
			Sleep(500);
			continue;
		}
		Report r;
		bool have = false;
		AcquireSRWLockExclusive(&g_lock);
		if (Allowed(epoch) && g.count) {
			r = g.out[g.first];
			g.first = (g.first + 1) % kRam;
			--g.count;
			have = true;
		}
		ReleaseSRWLockExclusive(&g_lock);
		if (!have && g_previous.exchange(false)) {
			r.mode = Mode::System;
			r.flags = Unclean;
			have = true;
		}
		const auto now = GetTickCount();
		const bool send = Connected() && Idle(epoch) && !g_clear.load() && (next == 0 || static_cast<int>(now - next) >= 0);
		if (scan || have || (send && g_queued.load())) {
			g_queued = q.Scan(false, oldest, slot);
			scan = false;
		}
		if (have && Allowed(epoch)) {
			char id[33] = {};
			if (!RandomId(id)) continue;
			auto text = r.Encode(id, IMPERIVM_VERSION_TEXT, BuildShortId(BuildSha256()));
			if (slot == kSlots && oldest < kSlots && DeleteFileW(q.Path(oldest).c_str())) slot = oldest;
			if (slot < kSlots && Allowed(epoch)) q.Store(slot, text);
			scan = true;
			continue;
		}
		if (send) {
			if (oldest < kSlots) {
				const auto body = q.Read(oldest);
				const bool revoked = !shareName.load() && body.find("\"player\":") != std::string::npos &&
					body.find("\"player\":\"\"") == std::string::npos;
				if (body.empty() || revoked || (Idle(epoch) && Post(body, epoch))) {
					DeleteFileW(q.Path(oldest).c_str());
					failures = 0;
					scan = true;
				} else failures = std::min(8u, failures + 1);
			}
			next = now + (failures ? 5000u << failures : 3000u);
		}
		Sleep(500);
	}
}

DWORD WINAPI Worker(void *)
{
	do {
		try { Work(); } catch (...) {}
		g_running = false;
		if (g_shutdown || !g_clear.load() || g_running.exchange(true)) break;
		Sleep(500);
	} while (true);
	return 0;
}

void Wake()
{
	if (g_running.exchange(true)) return;
	HANDLE thread = CreateThread(nullptr, 0, Worker, nullptr, 0, nullptr);
	if (thread) CloseHandle(thread);
	else g_running = false;
}
#else
void Wake() {}
#endif
}

#ifdef IMPERIVM_TELEMETRY_TEST
bool TakeForTest(Report &out)
{
	if (!g.count) return false;
	out = g.out[g.first];
	g.first = (g.first + 1) % kRam;
	--g.count;
	return true;
}

bool QueueForTest(const std::wstring &directory, const std::string &body)
{
	Queue q{directory};
	unsigned first, slot;
	if (!q.Prepare() || q.Scan(false, first, slot) || !q.Store(slot, body)) return false;
	if (q.Scan(false, first, slot) != 1 || q.Read(first) != body || q.Store(first, body)) return false;
	HANDLE file = CreateFileW(q.Path(first).c_str(), FILE_WRITE_ATTRIBUTES, 0, nullptr, OPEN_EXISTING, 0, nullptr);
	if (file == INVALID_HANDLE_VALUE) return false;
	FILETIME past{1234, 1};
	bool saved = SetFileTime(file, nullptr, nullptr, &past) != 0;
	CloseHandle(file);
	if (!saved || q.Scan(false, first, slot)) return false;
	for (unsigned i = 0; i < kSlots; ++i) if (!q.Store(i, body)) return false;
	if (q.Scan(false, first, slot) != kSlots || slot != kSlots) return false;
	return !q.Scan(true, first, slot) && !q.Scan(false, first, slot);
}
#endif

#ifdef IMPERIVM_TELEMETRY_WORKER_TEST
bool WorkerBusy() noexcept { return g_running.load(); }
bool Connected() noexcept { return true; }
#else
bool Connected() noexcept
{
	return std::strlen(kProject) == 20 && std::strspn(kProject, "abcdefghijklmnopqrstuvwxyz0123456789") == 20 && ValidKey(kWriteTicket, 64);
}
#endif

void Clear() noexcept
{
	AcquireSRWLockExclusive(&g_lock);
	++g_epoch;
	g = {};
	exceptions = g_code = g_module = g_offset = 0;
	g_previous = false;
	g_clear = 1;
	ReleaseSRWLockExclusive(&g_lock);
	Wake();
}

// A new choice starts with an empty queue, even after an ini reset.
void ChangeSharing(bool consent) noexcept
{
	enabled = consent;
	if (!consent) playing = true;
	Clear();
}

void Configure(bool consent, bool previousUnclean, uint64_t previousStart) noexcept
{
	if (enabled.load() == consent) return;
	if (!consent) return ChangeSharing(false);
	enabled = true;
	g_previousStart = previousStart;
	g_previous = previousUnclean;
	Wake();
}

void Stop() noexcept { enabled = false; g_shutdown = true; }
unsigned Queued() noexcept { return g_queued; }

void Countdown(unsigned sequence, bool host, char *tag) noexcept
{
	char random[33] = {};
	if (host && enabled.load()) RandomId(random);
	Observe([&] {
		if (g.open && g.active.mode != Mode::Lobby) return;
		if (g.open && g.seq == sequence) {
			if (host) std::memcpy(tag, g.active.attempt, 33);
			return;
		}
		Finish(Cancelled);
		g.open = true;
		g.seq = sequence;
		g.active.role = host ? Role::Host : Role::Guest;
		if (host) std::memcpy(g.active.attempt, random, 33);
		else if (ValidKey(tag, 32)) std::memcpy(g.active.attempt, tag, 33);
		if (host) std::memcpy(tag, g.active.attempt, 33);
	});
}

void Cancel(unsigned sequence) noexcept
{
	Observe([&] {
		if (g.open && g.active.mode == Mode::Lobby && g.seq == sequence) Finish(Cancelled);
	});
}

void Begin(Mode mode, Role role, uint64_t started, unsigned seat, const char *player, const char *fallback) noexcept
{
	Observe([&] {
		if (g.open && g.active.mode != Mode::Lobby && g.active.mode != mode) Finish(0);
		g.open = true;
		g.active.mode = mode;
		g.active.role = role;
		g.active.started = started;
		g.active.seat = seat <= 8 ? seat : 0;
		g.active.player[0] = 0;
		if (shareName.load() && g.active.seat && player && *player && std::strlen(player) < sizeof(g.active.player))
			std::memcpy(g.active.player, player, std::strlen(player) + 1);
		// A returning player missed the countdown. Use the same match reference on every client.
		if (ValidKey(fallback, 32)) std::memcpy(g.active.attempt, fallback, 33);
		++g_checkpoint;
	});
}

void Departure(Flag evidence) noexcept
{
	Observe([&] {
		if (!g.open || (g.active.role != Role::Host && g.active.role != Role::Guest)) return;
		if (evidence == QuitConfirmed && g.active.mode == Mode::Lobby) return;
		if (evidence != NetworkLost && evidence != QuitConfirmed && evidence != WindowClosing && evidence != PeerLost) return;
		if (!(g.active.flags & evidence)) {
			g.active.flags |= evidence;
			++g_checkpoint;
		}
	});
}

void Rejected(Denial why, int slot, int state, unsigned clock) noexcept
{
	Observe([&] {
		if (!g.open || g.active.role != Role::Host) return;
		g.active.flags |= ReturnDenied;
		g.active.refusal = static_cast<unsigned>(why);
		g.active.target = slot >= 0 && slot < 8 ? slot + 1 : 0;
		g.active.state = state >= 1 && state <= 3 ? state : 0;
		g.active.clock = clock;
		if (g.active.retries < 255) ++g.active.retries;
		++g_checkpoint;
	});
}

void RankedMenu(const std::string &ref, Role role, Flag event, Denial why) noexcept
{
	if (!ValidKey(ref.c_str(), 32) || (role != Role::Host && role != Role::Guest)) return;
	if (event == ReturnDenied) {
		if (role != Role::Guest || why == Denial::None) return;
	} else if ((event != QuitConfirmed && event != Timeout) || why != Denial::None) return;
	Observe([&] {
		Report r;
		std::memcpy(r.attempt, ref.c_str(), 33);
		r.mode = Mode::Ranked;
		r.role = role;
		r.flags = event;
		r.refusal = static_cast<unsigned>(why);
		r.retries = why != Denial::None ? 1 : 0;
		Push(r);
	});
}

void End(unsigned flags) noexcept
{
	Observe([&] {
		if (!g.open && flags == StartFailed) g.open = true;
		Finish(flags);
	});
}

void Signal(unsigned flag) noexcept
{
	Observe([&] {
		if (!g.open) {
			if (flag != Hang && flag != StartFailed) return;
			Report r;
			r.mode = flag == Hang ? Mode::System : Mode::Lobby;
			r.flags = flag;
			Push(r);
			return;
		}
		g.active.flags |= flag;
		if (flag == PausedRejoin) ++g.active.pauses;
	});
}

void LatePeer(unsigned tick, unsigned generation) noexcept
{
	Observe([&] {
		if (!g.open || g.active.mode == Mode::Lobby || g.active.role == Role::Viewer) return;
		if (!(g.active.flags & (Lag | Desync | Isolated))) {
			g.active.tick = tick;
			g.active.generation = generation;
		}
		g.active.flags |= Lag;
		++g_checkpoint;
	});
}

void Timing(unsigned load, unsigned gap, unsigned ping, unsigned fps) noexcept
{
	Observe([&] {
		if (!g.open) return;
		g.active.load = std::max(g.active.load, load);
		g.active.ping = std::max(g.active.ping, ping);
		if (g.active.mode == Mode::Lobby) return;
		g.active.gap = std::max(g.active.gap, gap);
		if (fps && (!g.active.fps || fps < g.active.fps)) g.active.fps = fps;
	});
}

void Failure(unsigned tick, unsigned generation, const std::vector<SyncSnapshot> &history, bool isolated) noexcept
{
	Observe([&] {
		if (!g.open) return;
		g.active.Freeze(tick, generation, history);
		g.active.flags |= isolated ? Isolated : Desync;
		++g_checkpoint;
	});
}

// Link retries during this process without transmitting a filename or
// retaining a cross-installation identifier for a recording.
std::string RecordingRef(unsigned count, unsigned first, unsigned last, unsigned slots, unsigned threads)
{
	if (!enabled.load()) return {};
	static const std::string nonce = [] {
		char id[33] = {};
		return RandomId(id) ? std::string(id) : std::string();
	}();
	if (nonce.empty()) return {};
	const unsigned identity[] = {count, first, last, slots, threads};
	Sha256 sha;
	sha.Add(nonce);
	sha.Add(identity, sizeof(identity));
	const auto key = sha.Hex().substr(0, 32);
	return key == std::string(32, '0') ? "" : key;
}

void ReplayError(unsigned tick, unsigned mask, bool live) noexcept
{
	Observe([&] {
		if (!g.open) {
			g.open = true;
			g.active.mode = live ? Mode::Live : Mode::Recording;
			g.active.role = Role::Viewer;
		}
		if (g.active.role != Role::Viewer || (g.active.flags & Replay)) return;
		g.active.flags |= Replay;
		g.active.tick = tick;
		g.active.difference = mask;
	});
}

// DescribeAddress emits a basename and an unsigned hexadecimal RVA. Do not
// retain arbitrary module names or perform any allocations in the handler.
static bool ModuleOffset(const char *text, const char *prefix, unsigned &offset) noexcept
{
	if (!text) return false;
	while (*prefix) {
		char c = *text++;
		if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
		if (c != *prefix++) return false;
	}
	unsigned value = 0;
	if (!*text) return false;
	for (unsigned n = 0; *text; ++n) {
		if (n == 8) return false;
		const char c = *text++;
		if (c >= '0' && c <= '9') value = value * 16 + c - '0';
		else if (c >= 'a' && c <= 'f') value = value * 16 + c - 'a' + 10;
		else if (c >= 'A' && c <= 'F') value = value * 16 + c - 'A' + 10;
		else return false;
	}
	offset = value;
	return true;
}

void Crash(unsigned code, const char *where) noexcept
{
	if (!enabled.load()) return;
	unsigned offset = 0, module = 0;
	if (ModuleOffset(where, "gbr.exe+", offset)) module = 1;
	else if (ModuleOffset(where, "winmm.dll+", offset)) module = 2;
	g_code = code;
	g_module = module;
	g_offset = module ? offset : 0;
	++exceptions;
	++g_checkpoint;
}

void Score(bool pending) noexcept
{
	Observe([&] {
		Report r;
		r.mode = Mode::Score;
		if (pending) r.flags = Pending;
		Push(r);
	});
}
}
