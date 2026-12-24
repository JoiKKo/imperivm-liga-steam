// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Imperivm Resurrected contributors
// Part of Imperivm Liga Steam. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#include "net/rejoin_internal.h"
#include "net/leagueclient.h"
#include "net/netdrop.h"
#include "net/steamnet.h"
#include "net/turnpause.h"
#include "net/turnrender.h"
#include "net/turnsession.h"
#include "net/turnwire.h"
#include "addr/net.h"
#include "addr/state.h"
#include "core/log.h"
#include "core/syncdiag.h"
#include "core/uiport.h"
#include "game/gamelayout.h"
#include "i18n/tr.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cstdint>
#include <deque>
#include <mutex>
#include <string>
#include <utility>

namespace rejoin_impl {
namespace {
constexpr unsigned kFirstTurn = 20;
constexpr unsigned kMaxHeldBatches = 256;
// Size the inbox for a full window of frames, their direct copies and
// the extra outstanding inputs. Leave room for state and exclusion packets.
constexpr unsigned kInboxWindow = turns::kWindow + turns::kInputCredit;
constexpr unsigned kMaxInbox = turns::kSeats * kInboxWindow * 3;
constexpr unsigned kInboxBytes = (turns::kWindow + kInboxWindow) * turns::kMaxWire + 1024 * 1024;
struct Message {
	uint64_t peer;
	std::string data;
};
struct Inbox {
	std::deque<Message> entries;
	unsigned bytes = 0;
	bool overflow = false;
};
std::mutex g_inboxLock;
Inbox g_inbox;
bool g_installed = false;
std::atomic<unsigned> g_departed{0};

// Only TurnReceive runs on the Steam thread. All other state, including
// ownership of native command objects, belongs to the game thread.
struct GameTurns {
	void *game = nullptr;
	char *transport = nullptr;
	char *gate = nullptr;
	turns::Room room;
	turns::ReturnRoster original;
	std::array<std::string, turns::kSeats> names;
	turns::Session session;
	std::deque<turns::Input> held;
	SyncSnapshot state;
	unsigned defeated = 0;
	uint64_t started = 0, lastCheck = 0, invalidSince = 0, migratingSince = 0;
	unsigned tick = 0, sent = 0, applied = 0;
	unsigned advancedEarly = 0, lastRecoveryLog = 0;
	bool recoveryLogged = false;
	bool recovering = false;
	bool retryExit = false;
	bool advancing = false, captured = false, failed = false, exiting = false, skipped = false;
};
GameTurns g_turns;

void NoteDepartures()
{
	auto &g = g_turns;
	if (!g.session.Started() && !g.session.Removed()) return;
	// Destinations changes at each confirmed departure, while Mask still
	// covers the old roster until the handoff completes.
	const unsigned absent = g.original.Absent(g.session.Destinations());
	const unsigned delta = absent & ~g_departed.load();
	if (!delta) return;
	g_departed.store(absent);
	const unsigned excluded = delta & g.session.Excluded();
	if (excluded) LogI("net", "coordinated turns V1.4R: exclusion at tick %u, removed mask %u, mask %u, seat %u",
		g.tick, excluded, g.session.Mask(), g.room.local);
	if (g.session.Removed()) return;
	for (unsigned i = 0; i < turns::kSeats; ++i) {
		if (!(delta & (1u << i)) || i == g.room.local) continue;
		auto name = g.names[i];
		if (std::count(g.names.begin(), g.names.end(), name) > 1) name += " (#" + std::to_string(i + 1) + ")";
		LogI("net", "coordinated turns: seat %u (%s) left at tick %u", i, name.c_str(), g.tick);
		if (g.session.Desynced() & (1u << i)) {
			LogI("net", "coordinated turns: seat %u out of sync after defeat on tick %u", i, g.session.DesyncTick());
			UiToast(TrFmt("%s went out of sync after defeat and left the game.", {name}));
		} else if (excluded & (1u << i)) UiToast(TrFmt("%s fell too far behind and left the game.", {name}));
		else if (g.session.Migrating()) UiToast(TrFmt("%s left the game. Synchronizing the remaining players...", {name}));
		else UiToast(name + Tr(" has left the game."));
	}
}

void RecoverLocalTurn()
{
	auto &g = g_turns;
	// AdvanceTick just consumed one frame. A second published turn can be
	// approached sooner without advancing the simulation outside its update.
	const unsigned queued = g.session.QueuedFrames();
	const turns::LocalWindow window{Field<unsigned>(g.game, 0x124c), Field<unsigned>(g.game, 0x1250),
		Field<unsigned>(g.game, 0x1254), Field<unsigned>(g.transport, 0x74)};
	const bool hold = g.tick <= kFirstTurn || g.session.Migrating() || g.room.local == g.session.Coordinator() || Field<int>(g.game, 0x1240);
	const unsigned advance = window.RecoveryAdvance(queued, hold);
	// CVXTimer uses separate wall and simulation windows. Bring forward only
	// the local deadline, leaving the full game interval (+0x125c/+0x1260),
	// turn number, commands and sync hash to the engine on every update.
	if (advance) {
		At<unsigned>(g.game, 0x1254) = window.until - advance;
		++g.advancedEarly;
	}
	if ((advance != 0) == g.recovering) return;
	g.recovering = advance != 0;
	// A slightly slow machine can catch up every few turns. Rate-limit
	// start/finish pairs, keeping the cumulative count for diagnosis.
	if (g.recovering) {
		g.recoveryLogged = !g.lastRecoveryLog || g.tick - g.lastRecoveryLog >= 100 || queued >= 8;
		if (g.recoveryLogged) g.lastRecoveryLog = g.tick;
	}
	if (g.recoveryLogged)
		LogI("net", "coordinated turns V1.4R: local recovery %s at tick %u, seat %u, queued %u, checked %u, advanced early %u, mask %u",
			g.recovering ? "started" : "complete", g.tick, g.room.local, queued, g.session.Checked(), g.advancedEarly, g.session.Mask());
}

void SendAll()
{
	auto &g = g_turns;
	if (g.exiting || (g.session.Removed() && !g.session.Isolated())) return;
	for (const auto &wire : g.session.TakeOutput()) {
		// An exclusion must also reach the player leaving the old roster.
		const unsigned recipients = g.session.Recipients(wire);
		for (unsigned i = 0; i < turns::kSeats; ++i) {
			if (i != g.room.local && (recipients & (1u << i))) TurnSend(g.room.roster[i], wire);
		}
	}
	NoteDepartures();
}

std::string DesyncContext(unsigned tick)
{
	const auto &g = g_turns;
	return "Match " + std::to_string(g.room.match) + ", generation " + std::to_string(g.original.generation) +
		", original tick " + std::to_string(tick) + ", local seat " + std::to_string(g.room.local);
}

void ReportStop()
{
	const auto &g = g_turns;
	const auto &s = g.session;
	const auto player = [&](unsigned seat) {
		if (seat >= turns::kSeats) return std::string("local (unbound)");
		return "seat " + std::to_string(seat) + " (player " + std::to_string(seat + 1) +
			", Steam " + std::to_string(g.room.roster[seat]) + ")";
	};
	const auto origin = player(s.AbortOrigin());
	const auto sender = player(s.AbortSender());
	const unsigned tick = s.AbortTick() ? s.AbortTick() : g.tick;
	const uint64_t match = g.original.match ? g.original.match : g.room.match ? g.room.match : SteamGameStartedAtMs();
	LogE("match", "session failure id=%llu local=%d tick=%u kind=turns generation=%u", match,
		s.Started() ? static_cast<int>(g.room.local) : -1, tick, g.original.generation);
	LogE("net", "coordinated turns stopped at tick %u after %u checked states: origin %s, original tick %u, sender %s, reason %s",
		g.tick, s.Checked(), origin.c_str(), tick, sender.c_str(), s.Error().c_str());
	std::string text = "Last coordinated turn cancellation\r\nMatch start (ms): " + std::to_string(match) +
		"\r\nOrigin: " + origin + "\r\nOriginal tick: " + std::to_string(tick) + "\r\nReason: " + s.Error() +
		"\r\nSender: " + sender + "\r\nLocal: " + player(s.Started() ? g.room.local : turns::kSeats) +
		"\r\nLocal tick: " + std::to_string(g.tick) + "\r\nChecked states: " + std::to_string(s.Checked()) + "\r\n";
	text += "Reload generation: " + std::to_string(g.original.generation) + "\r\n";
	if (s.Started()) {
		text += "Host seat: " + std::to_string(s.Owner()) + "\r\n";
		if (s.Coordinator() < turns::kSeats) text += "Coordinator seat: " + std::to_string(s.Coordinator()) + "\r\n";
		text += "Active seat mask: " + std::to_string(s.Mask()) + "\r\nQueued frames: " + std::to_string(s.QueuedFrames()) + "\r\n";
	}
	if (s.StateMismatch()) {
		if (g.game && g.game == Game() && g.transport == Transport()) {
			// A defeated player's end screen is independent of the match end.
			const auto *game = static_cast<const char *>(g.game);
			text += "At cancellation: native turn " + std::to_string(Field<unsigned>(game, layout::kGameTurn)) +
				", native end turn " + std::to_string(*reinterpret_cast<const unsigned *>(addr::kGameEndTick)) + "\r\n";
			text += "Seat states at cancellation (1 playing, 2 defeated, 3 victorious):";
			for (unsigned i = 0; i < turns::kSeats; ++i) {
				if (g.original.players[i]) text += " " + std::to_string(i) + "=" +
					std::to_string(Field<int>(layout::PlayerAt(game, i), layout::kPlayerState));
			}
			text += "\r\n";
		}
		if (!s.ComparedStates().empty()) text += "Compared snapshots (columns in desync.txt):\r\n" + s.ComparedStates();
		SaveTurnDesync(static_cast<int>(tick), DesyncContext(tick), s.ComparedStates());
	}
	EnsureLogDir();
	if (!WriteFileAll(DiskPath("logs/imperivm/rejoin/turns.txt"), text))
		LogW("net", "coordinated turns: could not save the cancellation report");
}

bool Fail(const std::string &why, bool notify = true)
{
	auto &g = g_turns;
	// A local timeout or exclusion is terminal only for this machine.
	if (g.exiting || g.session.Removed() || g.session.LastPlayer()) return false;
	if (!g.failed) {
		g.failed = true;
		g.session.Abort(why);
		if (notify) SendAll();
		if (g.session.StateMismatch()) LeagueMatchDesync();
		ReportStop();
	}
	return false;
}

bool Collect()
{
	auto &g = g_turns;
	if (g.failed || g.exiting || g.session.Removed() || g.session.LastPlayer()) return false;
	turns::Input input, pause;
	std::string failure;
	if (!CaptureTurnOrders(g.transport, g.room.local, input, failure)) return Fail(failure);
	if (input.commands) {
		if (g.held.size() >= kMaxHeldBatches) return Fail("local input backlog");
		g.held.push_back(std::move(input));
	}
	if (turns::CapturePause(g.transport, g.room.local, Field<int>(g.game, 0x1240) != 0, pause)) {
		if (g.held.size() >= kMaxHeldBatches) return Fail("local input backlog");
		g.held.push_back(std::move(pause));
	}
	// The first coordinated frame is empty. Keep orders issued while
	// agreeing on the roster until the local engine confirms that frame.
	if (g.tick <= kFirstTurn || g.session.Migrating()) return true;
	while (!g.held.empty() && g.session.HasInputCredit()) {
		g.sent += g.held.front().commands;
		if (!g.session.Submit(std::move(g.held.front()), GetTickCount64())) return Fail("cannot submit input");
		g.held.pop_front();
	}
	SendAll();
	return true;
}

void Announce()
{
	auto &g = g_turns;
	g.room.host = g.session.Owner();
	TurnAnnounce(g.room, g.session.Coordinator());
}

bool PendingNativeTurn()
{
	const auto &g = g_turns;
	const unsigned remote = g.session.Mask() & ~(1u << g.room.local);
	if (Field<uint8_t>(g.gate, 0x108) != remote) return false;
	unsigned commands = 0;
	for (unsigned i = 0; i < turns::kSeats; ++i) {
		if (!(remote & (1u << i))) continue;
		const char *rec = Record(g.transport, i, g.tick);
		if (!Field<void *>(rec, 0x14)) return false;
		// Native packets have a nine-byte header and a two-byte checksum.
		if (Field<unsigned>(rec, 0x10) > 11) commands |= 1u << i;
	}
	LogI("net", "coordinated turns V1.4R: final native tick %u, remote mask %u, remote batches with commands %u", g.tick, remote, commands);
	return true;
}

bool Pump()
{
	auto &g = g_turns;
	if (g.session.LastPlayer()) return false;
	const uint64_t now = GetTickCount64();
	// A cancellation already in the inbox takes precedence over a departure.
	Inbox pending;
	{
		std::lock_guard<std::mutex> lock(g_inboxLock);
		std::swap(g_inbox, pending);
	}
	if (pending.overflow) return Fail("receive backlog");
	for (const auto &m : pending.entries) {
		if (!g.session.Receive(m.peer, m.data, now)) return Fail("invalid peer message");
		if (g.session.Removed()) return false;
	}
	if (!pending.entries.empty()) SendAll();
	if (now - g.lastCheck >= 250) {
		g.lastCheck = now;
		unsigned mask, owner;
		if (!TurnReadMembership(g.room, mask, owner) ||
			!turns::PlayingMembers(mask, owner, g.room.local, g.session.Mask(), g.session.Excluded())) {
			g.session.ForgetObservation();
			// A local exit or an incomplete Steam owner update is not a
			// reason to send an Abort to the players staying in the match.
			if (!g.invalidSince) g.invalidSince = now;
			if (now - g.invalidSince >= 10000) return Fail("Steam room unavailable", false);
		} else {
			g.invalidSince = 0;
			if (!g.session.Observe(mask, owner, now)) return Fail("cannot confirm membership");
			NoteDepartures();
			if (g.session.Removed() || g.session.LastPlayer()) return false;
			if (g.session.Migrating() && !g.migratingSince) {
				g.migratingSince = now;
				LogI("net", "coordinated turns V1.4R: migration started at tick %u, mask %u to %u", g.tick, g.session.Mask(), mask);
			}
			if (g.session.Migrating()) SendAll();
		}
	}
	return true;
}
}

void TurnInstall(bool ready)
{
	g_installed = ready && InstallTurnOrders();
	LogAt(g_installed ? kLogInfo : kLogError, "net", "coordinated turns preview: %s", g_installed ? "ready" : "hooks unavailable");
}

bool TurnRecovering(const void *game)
{
	const auto &g = g_turns;
	return g.recovering && !g.failed && !g.exiting && !g.session.Removed() && g.game == game && !g.session.Migrating();
}

void TurnReset()
{
	g_turns = GameTurns{};
	// The lobby clears the save name soon after starting. Remember the
	// engine's load flag while the transport is being constructed.
	if (g_reload.phase == kRLoading) g_turns.original = g_reload.turns;
	g_departed.store(g_turns.original.Absent(RejoinReloadMask()));
	g_turns.skipped = !g_turns.original.generation && *reinterpret_cast<const int *>(addr::kLoadingSavedGame) != 0;
	std::lock_guard<std::mutex> lock(g_inboxLock);
	g_inbox = Inbox{};
}

void TurnReceive(uint64_t peer, const std::string &data)
{
	if (!peer || data.size() < 24 || data.size() > turns::kMaxWire || data.compare(0, 4, "IRTC") != 0) return;
	std::lock_guard<std::mutex> lock(g_inboxLock);
	if (g_inbox.entries.size() >= kMaxInbox || g_inbox.bytes + data.size() > kInboxBytes) {
		g_inbox.overflow = true;
		return;
	}
	g_inbox.entries.push_back({peer, data});
	g_inbox.bytes += static_cast<unsigned>(data.size());
}

void GuardTurnFlush(void *pump, bool &handled)
{
	auto &g = g_turns;
	if (g.skipped) return;
	if (!g.transport || g.game != Game() || g.transport != Transport() || Field<void *>(g.transport, 0x28) != pump) return;
	if (g.exiting || g.session.Removed() || g_session.freezeTick >= 0) {
		handled = true;
		return;
	}
	if (g.session.Started()) handled = !Collect();
}

bool TurnControlsTransport()
{
	return g_turns.game && g_turns.game == Game() && g_turns.transport == Transport();
}

bool TurnRestarting()
{
	return g_turns.original.generation && !g_turns.game && !g_turns.skipped;
}

uint64_t TurnFreezeHost()
{
	const auto &g = g_turns;
	if (!TurnControlsTransport() || !g.session.Started() || g.session.Owner() >= turns::kSeats) return 0;
	return g.original.players[g.session.Owner()];
}

bool TurnCanFreeze(const void *cmd, int slot)
{
	const auto &g = g_turns;
	if (!g.session.Started() || g.session.Owner() >= turns::kSeats || slot < 0 || slot >= static_cast<int>(turns::kSeats)) return false;
	const auto sender = Field<const char *>(cmd, 4);
	return sender == layout::PlayerAt(static_cast<const char *>(g.game), g.session.Owner()) && g.original.players[slot] &&
		!((g.session.Mask() | g.original.excluded | g.session.Excluded()) & (1u << slot));
}

bool TurnReloadMatches(const ReloadState &reload)
{
	const auto &g = g_turns;
	return TurnControlsTransport() && !g.failed && !g.exiting && !g.session.Migrating() && !g.session.WaitingForDeparture() &&
		reload.wire.mask == g.session.Mask() && static_cast<unsigned>(reload.wire.hostIndex) == g.session.Owner() &&
		reload.turns.Follows(g.original, g.session.Excluded());
}

turns::ReturnStatus TurnReturnStatus(uint64_t peer, int slot)
{
	const auto &g = g_turns;
	if (g.exiting || g.failed || g.session.Removed() || g.session.LastPlayer()) return turns::ReturnStatus::Ended;
	if (!TurnControlsTransport() || !g.session.Started() || g.tick <= kFirstTurn || g.session.WaitingForDeparture())
		return turns::ReturnStatus::Wait;
	const auto game = static_cast<const char *>(g.game);
	bool ended = false;
	for (int i = 0; i < layout::kSettingsEntryCount; ++i) {
		if (Field<int>(layout::PlayerAt(game, i), layout::kPlayerState) == 3) ended = true;
	}
	auto roster = g.original;
	roster.excluded |= g.session.Excluded();
	return roster.Check(peer, slot, g.session.Mask(), g.session.Migrating() || g.session.Owner() != g.room.local, ended);
}

bool TurnPrepareReload(turns::ReturnRoster &roster)
{
	const auto &g = g_turns;
	if (!TurnControlsTransport() || !g_session.frozen ||
		TurnReturnStatus(g_session.peer, g_session.slot) != turns::ReturnStatus::Allow) return false;
	const auto player = layout::PlayerAt(static_cast<const char *>(g.game), g_session.slot);
	if (Field<int>(player, layout::kPlayerState) != layout::kStatePlaying) return false;
	roster = g.original;
	roster.excluded |= g.session.Excluded();
	++roster.generation;
	return roster.Valid(g.session.Mask() | (1u << g_session.slot));
}

void TurnResumeAfterFreeze()
{
	auto &g = g_turns;
	if (!TurnControlsTransport() || !g.session.Started()) return;
	g.session.ResumeAfterReloadCancel(GetTickCount64());
	g.invalidSince = g.lastCheck = 0;
}

bool TurnBeforeAdvance(char *t)
{
	auto &g = g_turns;
	if (!t || g.skipped || !Game()) return true;
	const unsigned tick = Field<unsigned>(t, 0x54);
	if (!g.game) {
		if (tick != kFirstTurn) return true;
		if (!g.original.generation && !TurnRoomEligible(t)) {
			g.skipped = true;
			return true;
		}
		g.game = Game();
		g.transport = t;
		g.gate = Field<char *>(t, 0x50);
		g.tick = tick;
		g.started = GetTickCount64();
		if (!g_installed || !g.gate) return Fail("missing native hooks or gate");
	}
	if (g.failed || g.exiting || g.session.Removed()) return false;
	if (g.game != Game() || g.transport != t || g.gate != Field<char *>(t, 0x50) || tick != g.tick || g.advancing)
		return Fail("unexpected transport or tick");
	if (!g.session.Started()) {
		if (!TurnReadRoom(t, g.room, g.original)) {
			if (GetTickCount64() - g.started >= 10000) return Fail("could not bind Steam players to native seats");
			return false;
		}
		if (!g.original.generation) {
			g.original.lobby = g.room.lobby;
			g.original.match = g.room.match;
			g.original.players = g.room.roster;
		}
		auto stream = g.room;
		stream.match = g.original.SessionId();
		if (!g.session.Start(stream, tick, GetTickCount64())) return Fail("invalid room");
		// Steam has already removed a departing player by the time we announce them.
		for (unsigned i = 0; i < turns::kSeats; ++i) {
			if (!stream.roster[i]) continue;
			const auto player = layout::PlayerAt(static_cast<const char *>(g.game), i);
			g.names[i] = layout::StringValue(player + layout::kPlayerName, 256);
			if (g.names[i].empty()) g.names[i] = TrFmt("Player %s", {std::to_string(i + 1)});
		}
		// Steam can still admit reserved players from an earlier generation.
		g.room.roster = g.original.players;
		if (g.original.generation)
			LogI("net", "coordinated turns: restarting after reload %u, active seats %u", g.original.generation, g.session.Mask());
		LogI("match", "session bound id=%llu local=%u host=%u generation=%u", g.room.match, g.room.local, g.room.host, g.original.generation);
		LogI("net", "coordinated turns: confirming seats, local %u host %u", g.room.local, g.room.host);
		SendAll();
	}
	if (!Pump() || !Collect()) return false;
	turns::Frame frame;
	const bool advanced = g.session.Next(GetTickCount64(), frame);
	if (g.session.Removed()) return false;
	if (!g.session.Error().empty()) return Fail("turn unavailable");
	SendAll();
	if (g.migratingSince && !g.session.Migrating()) {
		LogI("net", "coordinated turns V1.4R: migration complete at tick %u, mask %u, owner seat %u, coordinator seat %u, %llu ms",
			g.tick, g.session.Mask(), g.session.Owner(), g.session.Coordinator(), GetTickCount64() - g.migratingSince);
		g.migratingSince = 0;
		Announce();
	}
	if (!advanced) return false;
	if (frame.tick != tick) return Fail("unexpected frame number");
	if (Field<unsigned>(t, 0x4c) != g.room.local) return Fail("local seat changed");
	if (tick == kFirstTurn) {
		// The preceding native step has already queued the local commands
		// for this tick. AdvanceTick must still read their remote counterparts.
		if (!frame.inputs.empty() || !PendingNativeTurn()) return Fail("incomplete final native turn");
		At<unsigned>(t, 0x3f0) = At<unsigned>(t, 0x3f4) = turns::kStepMs;
		LogI("net", "coordinated turns active: tick %u, %u ms", tick, turns::kStepMs);
		LogI("net", "coordinated turns V1.4R: owner seat %u, coordinator seat %u", g.room.host, g.session.Coordinator());
		LogI("net", "coordinated turns V1.4R: election reason: %s", g.session.ElectionReason());
		Announce();
	} else if (Field<uint8_t>(g.gate, 0x108)) return Fail("transport membership changed");
	std::string failure;
	if (!ApplyTurnOrders(t, frame, failure)) return Fail(failure);
	const bool paused = Field<int>(g.game, 0x1240) != 0;
	const bool toggle = turns::ApplyPause(t, frame, g.room.local, paused);
	for (const auto &input : frame.inputs) {
		g.applied += input.commands;
		if (turns::IsPause(input))
			LogI("net", "coordinated turns: pause control %c from seat %u at tick %u, paused before %d, frame toggle %d",
				input.packet[0], input.seat, tick, paused, toggle);
	}
	g.advancing = true;
	g.captured = false;
	return true;
}

void TurnRecordState(SyncSnapshot &s)
{
	auto &g = g_turns;
	if (!g.advancing || g.failed || s.tick != static_cast<int>(g.tick)) return;
	// GetHash runs after native packet decoding and before BuildLocalTick
	// for the next turn. Cut over here so neither path drops or repeats a batch.
	if (g.tick == kFirstTurn) {
		auto &remote = At<uint8_t>(g.gate, 0x108);
		turns::CarryNativePauses(g.transport, remote, [&](unsigned seat, unsigned tick) {
			return Field<uint8_t>(Record(g.transport, seat, tick), 0x18);
		});
		// The native drop scan compares the gate against the original peer
		// mask at +0x400. Retire both together so it cannot replace survivors.
		transportstart::RestrictPeers(g.transport, g.gate, 0);
	}
	// After cutover the native gate only contains the local seat. Keep
	// the same roster in the diagnostic ring as in the state comparison.
	s.mask = g.session.StateMask();
	// Read defeat at the same tick as the counters. The end screen and
	// player states at packet arrival may already belong to a later turn.
	const auto *game = static_cast<const char *>(g.game);
	g.defeated = 0;
	for (unsigned i = 0; i < turns::kSeats; ++i) {
		if ((g.session.Mask() & (1u << i)) && Field<int>(layout::PlayerAt(game, i), layout::kPlayerState) == 2)
			g.defeated |= 1u << i;
	}
	g.state = s;
	g.captured = true;
}

void TurnAfterAdvance(char *t)
{
	auto &g = g_turns;
	if (!g.advancing || g.failed) return;
	g.advancing = false;
	if (g.transport != t || g.game != Game() || Field<unsigned>(t, 0x54) != g.tick + 1 || !g.captured ||
		Field<uint8_t>(g.gate, 0x108) || !g.session.Record(g.state, g.defeated)) {
		Fail("incomplete native turn");
		return;
	}
	SendAll();
	if (g.session.Removed()) return;
	RecoverLocalTurn();
	if ((g.tick - kFirstTurn) % 250 == 0)
		LogI("net", "coordinated turns: tick %u, checked %u, local orders %u, scheduled %u", g.tick, g.session.Checked(), g.sent, g.applied);
	++g.tick;
}

void TurnGameThreadTick()
{
	auto &g = g_turns;
	if (!g.game) {
		if (g_installed) TurnLobbyTick();
		return;
	}
	if (g.game != Game() || g.transport != Transport()) {
		TurnReset();
		return;
	}
	if (g.retryExit) {
		g.retryExit = !RejoinExitToMenu(g.game);
		return;
	}
	if (g.exiting || g.advancing || (!g.failed && !g.session.Removed() && g_session.freezeTick >= 0)) return;
	if (!g.failed && !g.session.Removed() && g.session.Started()) Pump();
	if (g.session.LastPlayer()) {
		g.exiting = g.skipped = true;
		g.recovering = false;
		g.held.clear();
		// The final observation may have happened in TurnBeforeAdvance, before
		// the local player left the room or the match changed.
		unsigned mask, owner;
		if (TurnReadMembership(g.room, mask, owner) && mask == (1u << g.room.local) && owner == g.room.local)
			NetDropLastPlayerVictory(g.game, g.room.local);
		else LogI("net", "coordinated turns: last player left or room changed before victory");
	} else if (g.session.Removed()) {
		if (g.session.Isolated()) SendAll();
		g.exiting = true;
		g.recovering = false;
		g.held.clear();
		NoteDepartures();
		LogW("match", "session failure id=%llu local=%u tick=%u kind=%s generation=%u", g.room.match, g.room.local,
			g.session.Isolated() ? g.session.DesyncTick() : g.tick, g.session.Isolated() ? "isolated" : "lag", g.original.generation);
		LogI("net", "coordinated turns V1.4R: local exit at tick %u, seat %u, mask %u", g.tick, g.room.local, g.session.Mask());
		if (g.session.Isolated()) {
			LeagueMatchIsolated();
			const unsigned tick = g.session.DesyncTick();
			LogW("net", "coordinated turns: local desync after defeat on tick %u, seat %u", tick, g.room.local);
			SaveTurnDesync(static_cast<int>(tick), DesyncContext(tick) + ", local exit after defeat", g.session.ComparedStates());
			UiToast(Tr("You went out of sync after defeat. Returning to the menu."), true);
		} else UiToast(Tr("You fell too far behind to catch up. Returning to the menu."), true);
		if (!RejoinExitToMenu(g.game)) {
			LogW("net", "coordinated turns: retrying local exit to menu");
			g.retryExit = true;
		}
	} else if (g.failed) {
		g.exiting = true;
		if (g.session.StateMismatch())
			UiToast(TrFmt("The game went out of sync on turn %s. Please save a problem report.", {std::to_string(g.session.AbortTick())}), true);
		else UiToast(Tr("Coordinated turns stopped. Check the match log before trying again."), true);
		RejoinExitToMenu(g.game);
	}
}
}

int RejoinTurnMask()
{
	const auto &g = rejoin_impl::g_turns;
	if (!g.session.Started() || !rejoin_impl::TurnControlsTransport()) return -1;
	return static_cast<int>(g.session.Mask());
}

unsigned RejoinDepartedSeats()
{
	return rejoin_impl::g_departed.load();
}
