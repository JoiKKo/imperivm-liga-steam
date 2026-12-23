// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Imperivm Resurrected contributors
// Part of Imperivm Liga Steam. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#include "net/turnqueue.h"
#include "net/rejoin_internal.h"
#include "addr/engine.h"
#include "addr/net.h"
#include "addr/state.h"
#include "core/log.h"
#include "game/gamelayout.h"

#include <cstdint>
#include <cstring>
#include <string>

namespace rejoin_impl {
namespace {
constexpr unsigned kHeader = 9, kTrailer = 2;
using Checksum = uint16_t(__cdecl *)(const char *, unsigned);
using Free = void(__cdecl *)(void *);
using FileCtor = void *(__fastcall *)(void *, void *, const char *, unsigned);
using Attach = void(__fastcall *)(void *, void *, void *, int);
using Position = unsigned(__fastcall *)(void *);
using Codec = int(__fastcall *)(void *, void *, void *, void **);
ThisOnly_t g_executeQueued = nullptr;

void __fastcall FlushTurnOrders(void *pump)
{
	bool handled = false;
	GuardTurnFlush(pump, handled);
	if (!handled) g_executeQueued(pump);
}

template <class T> T Load(const char *data)
{
	T value;
	memcpy(&value, data, sizeof value);
	return value;
}

// Keep only the seat and registry id. Orders can contain chat, names and map positions.
struct OrderDiagnostic {
	const char *phase;
	std::string &failure;
	unsigned seat = turns::kSeats;
	int id = -1;

	bool Reject(const char *reason) const
	{
		failure = std::string("native order ") + phase + " failed";
		if (seat < turns::kSeats) failure += " for seat " + std::to_string(seat);
		if (id >= 0) failure += " (id " + std::to_string(id) + ")";
		failure += " - ";
		failure += reason;
		LogW("net", "coordinated turns: %s", failure.c_str());
		return false;
	}
};

// The native reader allocates vectors and strings from lengths in the stream.
// Bound those reads and check the seat before the registry sees any bytes.
// Every record starts with a 16-bit class id and a player byte.
unsigned CommandBytes(const char *p, unsigned left, unsigned seat, OrderDiagnostic &diag)
{
	diag.id = left >= 2 ? Load<uint16_t>(p) : -1;
	if (left < 3 || static_cast<unsigned char>(p[2]) != seat) return 0;
	const unsigned id = diag.id;
	switch (id) {
	case 0: // UI
	case 1: // default
	case 9: // use item
	case 15: { // multiple UI
		if (left < 4) return 0;
		const unsigned flags = static_cast<unsigned char>(p[3]);
		const unsigned extra = (flags & 4 ? 2 : 0) + (flags & 8 ? 2 : 0) + (flags & 16 ? 2 : 0);
		const unsigned suffix = id == 1 ? 0 : id == 15 ? 3 : 2;
		return 4 + extra + suffix;
	}
	case 5:
	case 6:
		return left >= 5 ? 5 + 2 * Load<uint16_t>(p + 3) : 0;
	case 13: // unit name after player and position
	case 14: // message
	case 16: { // chat with trailing position and recipient mask
		const unsigned prefix = id == 13 ? 15 : 3;
		const unsigned fixed = prefix + 4 + (id == 16 ? 10 : 0);
		if (left < fixed) return 0;
		const unsigned text = Load<uint32_t>(p + prefix);
		return text <= left - fixed ? fixed + text : 0;
	}
	default: {
		// Fixed-size records in this build's CCmdRegistry. Index 11 is unregistered.
		static constexpr unsigned sizes[] = {0, 0, 9, 7, 3, 0, 0, 8, 4, 0, 17, 0, 3, 0, 0, 0, 0, 19, 11, 3, 7, 7, 10};
		return id < sizeof sizes / sizeof sizes[0] ? sizes[id] : 0;
	}
	}
}

bool Valid(const turns::Input &input, OrderDiagnostic &diag)
{
	const std::string &packet = input.packet;
	if (input.seat >= turns::kSeats) return diag.Reject("invalid seat");
	if (turns::IsPause(input)) return true;
	if (!input.commands || input.commands > turns::kMaxCommands) return diag.Reject("invalid command count");
	if (packet.size() > turns::kMaxPacket || packet.size() <= kHeader + kTrailer) return diag.Reject("invalid packet length");
	const unsigned end = static_cast<unsigned>(packet.size()) - kTrailer;
	if (Load<uint16_t>(packet.data() + end) != reinterpret_cast<Checksum>(addr::kTickPacketChecksum)(packet.data(), end))
		return diag.Reject("packet checksum mismatch");
	unsigned pos = kHeader;
	for (unsigned i = 0; i < input.commands; ++i) {
		const unsigned bytes = CommandBytes(packet.data() + pos, end - pos, input.seat, diag);
		if (!bytes) return diag.Reject("invalid command header or layout");
		if (bytes > end - pos) return diag.Reject("truncated command");
		pos += bytes;
	}
	if (pos != end) return diag.Reject("trailing bytes in packet");
	diag.id = -1;
	return true;
}

void Release(void *cmd)
{
	reinterpret_cast<ThisInt_t>(Vt(cmd)[2])(cmd, nullptr, 1);
}

bool Capture(char *t, unsigned seat, turns::Input &input, OrderDiagnostic &diag)
{
	auto game = static_cast<char *>(Game());
	if (!t || !game || seat >= turns::kSeats || Field<unsigned>(t, 0x4c) != seat ||
		layout::LocalPlayer(game) != layout::PlayerAt(game, seat) || Field<int>(t, 0x54) < 0) return diag.Reject("invalid transport, seat or tick");
	auto pump = Field<char *>(t, 0x28);
	if (!pump) return diag.Reject("missing command pump");
	auto list = pump + 0xf4 + seat * 12;
	const unsigned count = Field<unsigned>(list, 8);
	input.seat = seat;
	input.commands = 0;
	input.packet.clear();
	if (!count) return true;
	if (count > turns::kMaxCommands) return diag.Reject("too many commands");

	const auto head = Field<char *>(list, 4);
	if (!head) return diag.Reject("missing command list");
	auto node = Field<char *>(head, 0);
	void *originals[turns::kMaxCommands];
	for (unsigned i = 0; i < count; ++i) {
		if (!node || node == head) return diag.Reject("incomplete command list");
		auto cmd = Field<void *>(node, 8);
		if (!cmd) return diag.Reject("missing local command");
		if (Field<void *>(cmd, 4) != layout::LocalPlayer(game)) return diag.Reject("wrong command owner");
		originals[i] = cmd;
		node = Field<char *>(node, 0);
	}
	if (node != head) return diag.Reject("command count mismatch");

	// BuildLocalTick reads the local list but caches the packet in a three-turn
	// ring. Give it a private ring so the last native packet stays intact.
	alignas(8) char scratch[0x400] = {};
	memcpy(scratch, t, 0xa4);
	reinterpret_cast<ThisOnly_t>(addr::kBuildLocalTick)(scratch);
	auto record = Record(scratch, seat, Field<int>(scratch, 0x54));
	const auto bytes = Field<unsigned>(record, 0x10);
	auto packet = Field<char *>(record, 0x14);
	if (!packet) return diag.Reject("native packet missing");
	if (bytes <= turns::kMaxPacket) input.packet.assign(packet, bytes);
	reinterpret_cast<Free>(addr::kGameFree)(packet);
	input.commands = count;
	if (bytes > turns::kMaxPacket) return diag.Reject("native packet too large");
	if (!Valid(input, diag)) return false;
	reinterpret_cast<ThisOnly_t>(addr::kClearCommandList)(list);
	for (unsigned i = 0; i < count; ++i) Release(originals[i]);
	return true;
}

struct Staged {
	void *objects[turns::kSeats * turns::kMaxCommands];
	unsigned count = 0, transferred = 0;
};

bool ReadCommands(void *registry, void *file, char *stream, const turns::Input &input, Staged &out, OrderDiagnostic &diag)
{
	const auto read = reinterpret_cast<Codec>(Vt(registry)[11]);
	const auto position = reinterpret_cast<Position>(Vt(file)[9]);
	auto owner = layout::PlayerAt(static_cast<char *>(Game()), input.seat);
	const unsigned length = static_cast<unsigned>(input.packet.size()) - kHeader - kTrailer;
	unsigned pos = 0;
	for (unsigned i = 0; i < input.commands; ++i) {
		const char *p = input.packet.data() + kHeader + pos;
		const unsigned bytes = CommandBytes(p, length - pos, input.seat, diag);
		if (!bytes || bytes > length - pos) return diag.Reject("invalid command length");
		if (position(file) != pos) return diag.Reject("unexpected stream position");
		void *cmd = nullptr;
		const int err = read(registry, nullptr, stream, &cmd);
		if (!cmd) return diag.Reject("decoder returned no command");
		out.objects[out.count++] = cmd;
		pos += bytes;
		if (err) return diag.Reject("native decoder error");
		if (position(file) != pos) return diag.Reject("decoder length mismatch");
		if (Field<unsigned>(cmd, 8) != static_cast<unsigned>(diag.id)) return diag.Reject("decoded id mismatch");
		if (Field<void *>(cmd, 4) != owner) return diag.Reject("decoded owner mismatch");
		if ((diag.id == 0 || diag.id == 15) && !Field<void *>(cmd, 0x20)) return diag.Reject("missing UI command descriptor");
	}
	if (pos != length) return diag.Reject("unread command data");
	diag.id = -1;
	return true;
}

bool DecodeInput(void *registry, const turns::Input &input, Staged &out, OrderDiagnostic &diag)
{
	alignas(8) char stream[0x60] = {};
	const unsigned length = static_cast<unsigned>(input.packet.size()) - kHeader - kTrailer;
	void *storage = reinterpret_cast<OperatorNew_t>(addr::kOperatorNew)(0x24);
	if (!storage) return diag.Reject("stream allocation failed");
	void *file = reinterpret_cast<FileCtor>(addr::kTickMemoryFileCtor)(storage, nullptr, input.packet.data() + kHeader, length);
	if (!file) {
		reinterpret_cast<Free>(addr::kGameFree)(storage);
		return diag.Reject("stream initialization failed");
	}
	reinterpret_cast<ThisInt_t>(addr::kStreamLoadCtor)(stream, nullptr, 1);
	reinterpret_cast<Attach>(addr::kTickStreamAttach)(stream, nullptr, file, 1);
	bool ok = false;
	__try {
		ok = ReadCommands(registry, file, stream, input, out, diag);
	}
	__finally {
		reinterpret_cast<ThisOnly_t>(addr::kTickStreamClose)(stream);
		reinterpret_cast<ThisOnly_t>(addr::kTickStreamDtor)(stream);
	}
	return ok;
}

bool Apply(char *t, const turns::Frame &frame, Staged &out, OrderDiagnostic &diag)
{
	if (!t || !Game()) return diag.Reject("missing game or transport");
	if (frame.inputs.size() > turns::kSeats) return diag.Reject("too many input batches");
	auto pump = Field<char *>(t, 0x28);
	auto registry = *reinterpret_cast<void **>(addr::kCmdRegistry);
	if (!pump || !registry) return diag.Reject("missing command pump or registry");
	unsigned floor = 0;
	for (const auto &in : frame.inputs) {
		diag.seat = in.seat;
		if (in.seat < floor) return diag.Reject("out-of-order seat");
		if (!Valid(in, diag)) return false;
		floor = in.seat + 1;
	}
	diag.phase = "read";
	for (const auto &in : frame.inputs) {
		if (turns::IsPause(in)) continue;
		diag.seat = in.seat;
		if (!DecodeInput(registry, in, out, diag)) return false;
	}
	// The engine owns an object as soon as it enters AddCommand. A rejected
	// record above leaves the live execution queue completely untouched.
	diag.phase = "apply";
	diag.seat = turns::kSeats;
	while (out.transferred < out.count) {
		auto cmd = static_cast<int *>(out.objects[out.transferred++]);
		reinterpret_cast<AddCommand_t>(addr::kAddCommand)(pump, nullptr, cmd);
	}
	return true;
}
}

bool InstallTurnOrders()
{
	return HookAt(addr::kCmdPumpExecuteQueued, reinterpret_cast<void *>(&FlushTurnOrders), reinterpret_cast<void **>(&g_executeQueued));
}

bool CaptureTurnOrders(char *t, unsigned seat, turns::Input &input, std::string &failure)
{
	OrderDiagnostic diag{"capture", failure, seat};
	__try {
		return Capture(t, seat, input, diag);
	}
	__except (EXCEPTION_EXECUTE_HANDLER) {
		return diag.Reject("native exception");
	}
}

bool ApplyTurnOrders(char *t, const turns::Frame &frame, std::string &failure)
{
	Staged staged;
	OrderDiagnostic diag{"validation", failure};
	__try {
		__try {
			return Apply(t, frame, staged, diag);
		}
		__finally {
			while (staged.transferred < staged.count) Release(staged.objects[staged.transferred++]);
		}
	}
	__except (EXCEPTION_EXECUTE_HANDLER) {
		return diag.Reject("native exception");
	}
}
}
