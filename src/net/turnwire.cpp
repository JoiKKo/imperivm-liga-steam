// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Imperivm Resurrected contributors
// Part of Imperivm Liga Steam. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#include "net/turnwire.h"

#include <climits>
#include <cstdint>
#include <string>
#include <string_view>
#include <utility>

namespace turns {
bool ValidAbortReason(const std::string &reason)
{
	return !reason.empty() && reason.size() <= UINT8_MAX && reason.front() != ' ' &&
		reason.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789 ,().-") == std::string::npos;
}

namespace {
constexpr char kMagic[] = "IRTC";
constexpr unsigned kVersion = 17;
static_assert(kSeats == 8 && kMaxCommands <= UINT16_MAX && kMaxPacket <= UINT16_MAX);

bool Active(unsigned mask, unsigned seat)
{
	return seat < kSeats && (mask & (1u << seat)) != 0;
}

bool ValidHeader(const Packet &p)
{
	return p.lobby && p.match && p.mask < (1u << kSeats) && (p.mask & (p.mask - 1)) && Active(p.mask, p.seat);
}

bool ValidBatch(const Input &b, unsigned mask)
{
	return Active(mask, b.seat) && b.sequence && (b.commands || IsPause(b)) && b.commands <= kMaxCommands &&
		!b.packet.empty() && b.packet.size() <= kMaxPacket;
}

bool ValidBody(const Packet &p)
{
	if (!p.quits.empty()) {
		if (p.kind != Kind::Quit && p.kind != Kind::Freeze) return false;
		unsigned seen = 0;
		for (const auto &q : p.quits) {
			if (!Active(p.mask & ~p.remaining & ~seen, q.seat)) return false;
			seen |= 1u << q.seat;
		}
	}
	switch (p.kind) {
	case Kind::Quit:
		return p.quits.size() == 1 && p.quits.front().seat == p.seat;
	case Kind::TeamReady:
		if (!p.reconnectPause && p.waitUsed) return false;
		if (!p.teamSide || p.teamSide == p.teams || p.teams >= (1u << kSeats) || ((p.mask | p.waitUsed | p.teamSide) & ~p.teams))
			return false;
		for (unsigned i = 0; i < kSeats; ++i) {
			if (p.waitLeftMs[i] > kTeamWaitMs || (p.waitLeftMs[i] && !Active(p.waitUsed & ~p.mask, i))) return false;
		}
		[[fallthrough]];
	case Kind::Ready:
		if (!Active(p.mask, p.owner)) return false;
		for (unsigned i = 0; i < kSeats; ++i) {
			if ((p.roster[i] != 0) != Active(p.mask, i)) return false;
			if (p.costs[i] && (i == p.seat || !p.roster[i])) return false;
			if (!p.roster[i]) continue;
			for (unsigned j = 0; j < i; ++j) {
				if (p.roster[j] == p.roster[i]) return false;
			}
		}
		return true;
	case Kind::Confirm:
		return Active(p.mask, p.coordinator);
	case Kind::Exclude:
		return p.remaining != p.mask && (p.remaining & p.mask) == p.remaining && Active(p.remaining, p.seat) &&
			p.next < INT_MAX && p.oldest && p.oldest < p.next && p.next - p.oldest == kWindow;
	case Kind::TeamExpiry:
		return p.next && p.next < INT_MAX && p.waiting < (1u << kSeats) && !(p.waiting & p.mask);
	case Kind::TeamSave:
		return p.next && p.next < INT_MAX && p.saveSlot < kSeats && !Active(p.mask, p.saveSlot);
	case Kind::TeamResume:
		if (p.waiting >= (1u << kSeats) || (p.waiting & p.mask)) return false;
		[[fallthrough]];
	case Kind::Freeze:
	case Kind::Resume:
		return p.remaining != p.mask && (p.remaining & p.mask) == p.remaining && (p.remaining & (p.remaining - 1)) &&
			Active(p.remaining, p.seat) && Active(p.remaining, p.owner) && Active(p.remaining, p.coordinator) &&
			p.next && p.next < INT_MAX;
	case Kind::Input:
		return p.input.seat == p.seat && ValidBatch(p.input, p.mask);
	case Kind::Replay:
	case Kind::Frame: {
		if (!p.frame.tick || p.frame.tick >= INT_MAX || p.frame.inputs.size() > kSeats) return false;
		unsigned floor = 0;
		for (const Input &b : p.frame.inputs) {
			if (b.seat < floor || !ValidBatch(b, p.mask)) return false;
			floor = b.seat + 1;
		}
		return true;
	}
	case Kind::State:
		return p.state.tick >= 0 && p.state.tick < INT_MAX && (p.defeated & p.mask) == p.defeated;
	case Kind::Abort:
		return Active(p.mask, p.abort.origin) && p.abort.tick && p.abort.tick < INT_MAX && ValidAbortReason(p.abort.reason);
	default:
		return false;
	}
}

// Little-endian integers. The game packet itself is opaque, including any zero bytes.
void Put(std::string &out, uint64_t value, unsigned width)
{
	for (unsigned i = 0; i < width; ++i) {
		out.push_back(static_cast<char>(value & 255));
		value >>= 8;
	}
}

void PutBatch(std::string &out, const Input &b)
{
	Put(out, b.seat, 1);
	Put(out, b.sequence, 4);
	Put(out, b.commands, 2);
	Put(out, b.packet.size(), 2);
	out += b.packet;
	out.append(reinterpret_cast<const char *>(b.proof.data()), b.proof.size());
}

struct Reader {
	std::string_view data;
	bool ok = true;

	uint64_t Get(unsigned width)
	{
		if (width > data.size()) {
			ok = false;
			return 0;
		}
		uint64_t value = 0;
		for (unsigned i = 0; i < width; ++i)
			value |= uint64_t(static_cast<uint8_t>(data[i])) << (8 * i);
		data.remove_prefix(width);
		return value;
	}

	unsigned Number(unsigned width) { return static_cast<unsigned>(Get(width)); }

	bool Batch(Input &b)
	{
		b.seat = Number(1);
		b.sequence = Number(4);
		b.commands = Number(2);
		const unsigned size = Number(2);
		if (!ok || !size || size > kMaxPacket || size > data.size()) return false;
		b.packet.assign(data.data(), size);
		data.remove_prefix(size);
		for (auto &byte : b.proof) byte = static_cast<uint8_t>(Get(1));
		return ok;
	}
};
}

std::string Encode(const Packet &p)
{
	if (!ValidHeader(p) || !ValidBody(p)) return {};
	std::string out(kMagic);
	Put(out, kVersion, 1);
	Put(out, static_cast<uint8_t>(p.kind), 1);
	Put(out, p.seat, 1);
	Put(out, p.mask, 1);
	Put(out, p.lobby, 8);
	Put(out, p.match, 8);
	switch (p.kind) {
	case Kind::Quit:
		break;
	case Kind::TeamReady:
		Put(out, p.teams, 1);
		Put(out, p.teamSide, 1);
		Put(out, p.waitUsed, 1);
		for (unsigned left : p.waitLeftMs) Put(out, left, 4);
		[[fallthrough]];
	case Kind::Ready:
		for (uint64_t id : p.roster) Put(out, id, 8);
		Put(out, p.owner, 1);
		for (uint16_t cost : p.costs) Put(out, cost, 2);
		out.append(reinterpret_cast<const char *>(p.publicKey.data()), p.publicKey.size());
		Put(out, p.reconnectPause, 1);
		break;
	case Kind::Confirm:
		Put(out, p.coordinator, 1);
		break;
	case Kind::Exclude:
		Put(out, p.remaining, 1);
		Put(out, p.next, 4);
		Put(out, p.oldest, 4);
		break;
	case Kind::TeamExpiry:
	case Kind::TeamSave:
		Put(out, p.next, 4);
		Put(out, p.kind == Kind::TeamExpiry ? p.waiting : p.saveSlot, 1);
		break;
	case Kind::TeamResume:
		Put(out, p.waiting, 1);
		[[fallthrough]];
	case Kind::Freeze:
	case Kind::Resume:
		Put(out, p.remaining, 1);
		Put(out, p.owner, 1);
		Put(out, p.coordinator, 1);
		Put(out, p.next, 4);
		Put(out, p.history, 8);
		break;
	case Kind::Input:
		PutBatch(out, p.input);
		break;
	case Kind::Replay:
	case Kind::Frame:
		Put(out, p.frame.tick, 4);
		Put(out, p.frame.inputs.size(), 1);
		for (const Input &b : p.frame.inputs) PutBatch(out, b);
		break;
	case Kind::State:
		Put(out, p.state.tick, 4);
		for (uint32_t c : p.state.counters) Put(out, c, 4);
		Put(out, p.state.turn, 4);
		Put(out, p.state.speed, 4);
		Put(out, p.state.clock, 4);
		Put(out, p.defeated, 1);
		break;
	case Kind::Abort:
		Put(out, p.abort.origin, 1);
		Put(out, p.abort.tick, 4);
		Put(out, p.abort.reason.size(), 1);
		out += p.abort.reason;
		out.append(reinterpret_cast<const char *>(p.abort.proof.data()), p.abort.proof.size());
		break;
	}
	if (p.kind == Kind::Freeze) Put(out, p.quits.size(), 1);
	for (const auto &q : p.quits) {
		Put(out, q.seat, 1);
		out.append(reinterpret_cast<const char *>(q.proof.data()), q.proof.size());
	}
	return out;
}

bool Decode(const std::string &wire, Packet &packet)
{
	if (wire.size() < 24 || wire.size() > kMaxWire || wire.compare(0, 4, kMagic)) return false;
	Reader in{wire};
	in.data.remove_prefix(4);
	if (in.Number(1) != kVersion) return false;
	Packet p;
	p.kind = static_cast<Kind>(in.Number(1));
	p.seat = in.Number(1);
	p.mask = in.Number(1);
	p.lobby = in.Get(8);
	p.match = in.Get(8);
	if (!ValidHeader(p)) return false;
	switch (p.kind) {
	case Kind::Quit:
		break;
	case Kind::TeamReady:
		p.teams = in.Number(1);
		p.teamSide = in.Number(1);
		p.waitUsed = in.Number(1);
		for (auto &left : p.waitLeftMs) left = in.Number(4);
		[[fallthrough]];
	case Kind::Ready:
		for (auto &id : p.roster) id = in.Get(8);
		p.owner = in.Number(1);
		for (auto &cost : p.costs) cost = static_cast<uint16_t>(in.Get(2));
		for (auto &byte : p.publicKey) byte = static_cast<uint8_t>(in.Get(1));
		if (in.data.size() != 1 || static_cast<unsigned char>(in.data.front()) > 1) return false;
		p.reconnectPause = in.Number(1) != 0;
		break;
	case Kind::Confirm:
		p.coordinator = in.Number(1);
		break;
	case Kind::Exclude:
		p.remaining = in.Number(1);
		p.next = in.Number(4);
		p.oldest = in.Number(4);
		break;
	case Kind::TeamExpiry:
	case Kind::TeamSave:
		p.next = in.Number(4);
		if (p.kind == Kind::TeamExpiry) p.waiting = in.Number(1);
		else p.saveSlot = in.Number(1);
		break;
	case Kind::TeamResume:
		p.waiting = in.Number(1);
		[[fallthrough]];
	case Kind::Freeze:
	case Kind::Resume:
		p.remaining = in.Number(1);
		p.owner = in.Number(1);
		p.coordinator = in.Number(1);
		p.next = in.Number(4);
		p.history = in.Get(8);
		break;
	case Kind::Input:
		if (!in.Batch(p.input)) return false;
		break;
	case Kind::Replay:
	case Kind::Frame: {
		p.frame.tick = in.Number(4);
		const unsigned count = in.Number(1);
		if (count > kSeats) return false;
		p.frame.inputs.resize(count);
		for (Input &b : p.frame.inputs) {
			if (!in.Batch(b)) return false;
		}
		break;
	}
	case Kind::State: {
		const unsigned tick = in.Number(4);
		if (tick >= INT_MAX) return false;
		p.state.tick = static_cast<int32_t>(tick);
		for (auto &c : p.state.counters) c = in.Number(4);
		p.state.turn = in.Number(4);
		p.state.speed = in.Number(4);
		p.state.clock = in.Number(4);
		p.state.mask = p.mask;
		p.defeated = in.Number(1);
		break;
	}
	case Kind::Abort: {
		p.abort.origin = in.Number(1);
		p.abort.tick = in.Number(4);
		const unsigned size = in.Number(1);
		if (!in.ok || in.data.size() != size + p.abort.proof.size()) return false;
		p.abort.reason.assign(in.data.data(), size);
		in.data.remove_prefix(size);
		for (auto &byte : p.abort.proof) byte = static_cast<uint8_t>(in.Get(1));
		break;
	}
	default:
		return false;
	}
	if (p.kind == Kind::Quit || p.kind == Kind::Freeze) {
		constexpr size_t noticeSize = 1 + sizeof(Proof);
		const unsigned count = p.kind == Kind::Freeze ? in.Number(1) : 1;
		if (!in.ok || count > kSeats || in.data.size() != count * noticeSize) return false;
		while (!in.data.empty()) {
			QuitNotice q;
			q.seat = in.Number(1);
			for (auto &byte : q.proof) byte = static_cast<uint8_t>(in.Get(1));
			p.quits.push_back(q);
		}
	}
	if (!in.ok || !in.data.empty() || !ValidBody(p)) return false;
	packet = std::move(p);
	return true;
}
}
