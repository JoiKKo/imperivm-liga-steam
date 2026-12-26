// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Imperivm Resurrected contributors
// Part of Imperivm Liga Steam. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#include "core/telemetry.h"
#include "net/rejoin_internal.h"
#include "net/leagueclient.h"
#include "net/netdrop.h"
#include "net/steamnet.h"
#include "net/transportstart.h"
#include "net/turnduel.h"
#include "net/turnpause.h"
#include "net/turnrender.h"
#include "net/turnsession.h"
#include "net/turnvictory.h"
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
using transportstart::kFirstTurn;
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
std::atomic<bool> g_waitWake{false};

// Only TurnReceive runs on the Steam thread. All other state, including
// ownership of native command objects, belongs to the game thread.
struct GameTurns {
	void *game = nullptr;
	char *transport = nullptr;
	char *gate = nullptr;
	turns::Room room;
	turns::ReturnRoster original;
	turns::DuelWait duel;
	unsigned rival = turns::kSeats;
	int surrendered = -1;
	unsigned teamSurrenders = 0, announcedWait = 0;
	uint64_t reloadReceived = 0;
	bool teamWon = false;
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
	// Wait for the shared checkpoint to distinguish a quit from a drop.
	if (g.original.team && g.session.Migrating()) return;
	const unsigned absent = g.original.Absent(g.session.Destinations());
	const unsigned delta = absent & ~g_departed.load();
	if (!delta) return;
	g_departed.store(absent);
	const unsigned voluntary = delta & g.session.Abandoned();
	const unsigned excluded = delta & g.session.Excluded() & ~voluntary;
	if (g.room.local == g.session.Coordinator() && (excluded & ~g.session.Desynced()))
		telemetry::LatePeer(g.tick, g.original.generation);
	if (excluded) LogI("net", "coordinated turns V1.4R: exclusion at tick %u, removed mask %u, mask %u, seat %u",
		g.tick, excluded, g.session.Mask(), g.room.local);
	if (g.session.Removed()) return;
	for (unsigned i = 0; i < turns::kSeats; ++i) {
		if (!(delta & (1u << i)) || i == g.room.local) continue;
		auto name = g.names[i];
		if (std::count(g.names.begin(), g.names.end(), name) > 1) name += " (#" + std::to_string(i + 1) + ")";
		LogI("net", "coordinated turns: seat %u (%s) left at tick %u", i, name.c_str(), g.tick);
		if (voluntary & (1u << i)) {
			LogI("match", "voluntary departure id=%llu seat=%u tick=%u generation=%u", g.room.match, i, g.tick, g.original.generation);
			UiToast(TrFmt("%s chose to leave the match.", {name}));
		} else if (g.session.Desynced() & (1u << i)) {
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
	const bool hold = g.tick <= kFirstTurn || g.session.Migrating() || g.session.WaitMask() ||
		g.room.local == g.session.Coordinator() || Field<int>(g.game, 0x1240);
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

void ReportTransport(unsigned tick, unsigned reason)
{
	const auto &g = g_turns;
	const auto &s = g.session;
	const auto seat = [](unsigned i) { return i < turns::kSeats ? i + 1 : 0u; };
	telemetry::Stopped({reason, tick, g.original.generation, seat(s.AbortOrigin()), seat(s.AbortSender()),
		s.Started() ? seat(s.Owner()) : 0, s.Started() ? seat(s.Coordinator()) : 0,
		s.Started() ? s.Mask() : 0u, s.QueuedFrames(), s.Checked()}, s.ComparedPair());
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
	if (s.Error() == "turn timeout" || s.Error() == "team wait timeout") telemetry::Signal(telemetry::Timeout);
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
		SaveTurnDesync(static_cast<int>(tick), DesyncContext(tick), s.ComparedStates(), g.original.generation, false);
	}
	const auto &why = s.Error();
	const auto contains = [&](const char *part) { return why.find(part) != std::string::npos; };
	ReportTransport(tick, s.StateMismatch() ? 1 : why == "turn timeout" ? 3 : why == "team wait timeout" ? 4 :
		(contains("roster") || contains("seat") || contains("membership")) ? 5 :
		(contains("coordinator") || contains("election")) ? 6 :
		(contains("input") || contains("queue") || contains("backlog")) ? 7 :
		(contains("frame") || contains("tick") || contains("turn")) ? 8 :
		(contains("reload") || contains("freeze") || contains("resume")) ? 9 : 10);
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
	if (g.session.WaitMask()) return true;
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

unsigned TeamWinner()
{
	const auto &g = g_turns;
	if (!g.original.team || g.teamWon || g.failed || g.exiting || g.session.Removed() || g.session.Migrating() ||
		!g.session.TeamCheckpoint() || g.session.WaitingForDeparture() || g.tick <= kFirstTurn || g_session.freezeTick >= 0 ||
		!g.original.Absent(g.session.Mask())) return turns::kSeats;
	const unsigned humans = g.room.teams;
	const unsigned standing = turns::StandingPlayers(static_cast<const char *>(g.game), humans) & ~g.teamSurrenders;
	const unsigned winner = turns::WinningTeamSeat(humans, g.original.team, standing, g.session.Mask(), g.session.WaitMask());
	return winner < turns::kSeats && NetDropCanWinTeam(g.game, winner) ? winner : turns::kSeats;
}

void FreezeCurrentTurn()
{
	g_session.freezeTick = Field<int>(g_turns.transport, 0x54);
	g_session.frozen = true;
	RaiseQuitTimeouts();
}

bool PumpTeamWait(uint64_t now)
{
	auto &g = g_turns;
	if (!g.original.team || g.teamWon || g.session.Migrating() || g.tick <= kFirstTurn) return true;
	const int save = g.session.TeamSaveSlot();
	if (save >= 0 && g.room.local != g.session.Owner() && g_session.role == kNoRole) {
		// The owner sent this stop over the agreed stream. There is no
		// future turn to carry a native freeze command during a team wait.
		g_session.role = kOther;
		g_session.peer = TurnFreezeHost();
		g_session.coordinated = true;
		g_session.slot = save;
		g_session.deadline = GetTickCount() + 180000;
		FreezeCurrentTurn();
		LogI("rejoin", "team save at tick %d for seat %d", g_session.freezeTick, save);
		return false;
	}
	if (g.session.WaitMask()) {
		if (!g.session.PollTeamWait(now)) return Fail("cannot synchronize reconnect deadlines");
		SendAll();
	}
	const unsigned waiting = g.session.WaitMask();
	if (waiting != g.announcedWait) {
		g_waitWake = waiting != 0;
		g.announcedWait = waiting;
		LogI("match", "team reconnect id=%llu tick=%u active=%u waiting=%u used=%u generation=%u",
			g.room.match, g.tick, g.session.Mask(), waiting, g.session.WaitUsed(), g.original.generation);
	}
	return TeamWinner() == turns::kSeats;
}

bool Pump()
{
	auto &g = g_turns;
	const uint64_t now = GetTickCount64();
	// A cancellation already in the inbox takes precedence over a departure.
	Inbox pending;
	{
		std::lock_guard<std::mutex> lock(g_inboxLock);
		std::swap(g_inbox, pending);
	}
	if (g.session.LastPlayer()) {
		const unsigned before = g.session.Abandoned();
		for (const auto &m : pending.entries) g.session.Receive(m.peer, m.data, now);
		const unsigned late = g.session.Abandoned() & ~before;
		if (late) LogI("match", "late voluntary departure id=%llu seats=%u tick=%u", g.room.match, late, g.tick);
		PumpTeamWait(now);
		return false;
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
			if (g.session.Removed()) return false;
			if (g.session.LastPlayer()) {
				PumpTeamWait(now);
				return false;
			}
			if (g.session.Migrating() && !g.migratingSince) {
				g.migratingSince = now;
				LogI("net", "coordinated turns V1.4R: migration started at tick %u, mask %u to %u", g.tick, g.session.Mask(), mask);
			}
			if (g.session.Migrating()) SendAll();
		}
	}
	return PumpTeamWait(now);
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
	g_waitWake = false;
	g_turns = GameTurns{};
	// The lobby clears the save name soon after starting. Remember the
	// engine's load flag while the transport is being constructed.
	if (g_reload.phase == kRLoading) {
		g_turns.original = g_reload.turns;
		g_turns.reloadReceived = g_reload.receivedAt;
	}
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
	if (g.exiting || g.session.Removed() || g.session.LastPlayer() || g.session.WaitMask() || g_session.freezeTick >= 0) {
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
		reload.turns.Follows(g.original, g.session.Excluded(), g.session.Abandoned()) && reload.turns.waitUsed == g.session.WaitUsed() &&
		reload.turns.Pending() == (g.session.WaitMask() & ~(1u << g_session.slot));
}

bool TurnWaitWantsWake()
{
	return g_waitWake.load();
}

bool TurnTeamWaiting()
{
	const auto &g = g_turns;
	return g.original.team && !g.teamWon && !g.failed && !g.exiting && !g.session.Removed() &&
		g.session.WaitMask() && TurnControlsTransport();
}

bool TurnDuelWaiting()
{
	const auto &g = g_turns;
	return g.duel.Active() && g.session.LastPlayer() && RejoinActiveDuel();
}

bool TurnDuelExpired()
{
	return g_turns.duel.Expired(GetTickCount64());
}

turns::ReturnStatus TurnReturnStatus(uint64_t peer, int slot)
{
	const auto &g = g_turns;
	const bool duel = TurnDuelWaiting();
	const bool waiting = duel || TurnTeamWaiting();
	if (g.exiting || g.failed || g.teamWon || g.session.Removed() || (g.session.LastPlayer() && !waiting) || TurnDuelExpired())
		return turns::ReturnStatus::Ended;
	if (!TurnControlsTransport() || !g.session.Started() || g.tick <= kFirstTurn || g.session.WaitingForDeparture())
		return turns::ReturnStatus::Wait;
	const auto game = static_cast<const char *>(g.game);
	bool ended = false;
	for (int i = 0; i < layout::kSettingsEntryCount; ++i) {
		if (Field<int>(layout::PlayerAt(game, i), layout::kPlayerState) == 3) ended = true;
	}
	auto roster = g.original;
	// Steam may have confirmed the exit after the lag cutoff. Only a
	// stopped duel can recover that seat without any active peers to migrate.
	if (!duel) roster.excluded |= g.session.Excluded();
	roster.abandoned |= g.session.Abandoned();
	return roster.Check(peer, slot, g.session.Mask(), g.session.Migrating() || g.session.Owner() != g.room.local, ended, waiting);
}

bool TurnBeginPausedReload(uint64_t peer, int slot)
{
	auto &g = g_turns;
	if (g_session.role != kHost || peer != g_session.peer || slot != g_session.slot ||
		TurnReturnStatus(peer, slot) != turns::ReturnStatus::Allow) return false;
	unsigned mask, owner;
	if (!TurnReadMembership(g.room, mask, owner) || owner != g.room.local ||
		mask != (g.session.Mask() | (1u << slot))) return false;
	if (TurnTeamWaiting()) {
		// Expiry can cross the final lobby check. Tell every survivor
		// before deciding whether there is still a match to restore.
		const auto now = GetTickCount64();
		if (!PumpTeamWait(now)) return false;
		const bool saving = g.session.RequestTeamSave(slot, now);
		SendAll();
		if (!saving) return false;
	} else if (!TurnDuelWaiting() || !g.duel.BeginReload(GetTickCount64())) return false;
	FreezeCurrentTurn();
	LogI("match", "%s reconnect accepted id=%llu seat=%d tick=%d", g.original.team ? "team" : "duel", g.room.match, slot, g_session.freezeTick);
	return true;
}

bool TurnPrepareReload(turns::ReturnRoster &roster)
{
	const auto &g = g_turns;
	if (!TurnControlsTransport() || !g_session.frozen ||
		TurnReturnStatus(g_session.peer, g_session.slot) != turns::ReturnStatus::Allow) return false;
	const auto player = layout::PlayerAt(static_cast<const char *>(g.game), g_session.slot);
	if (Field<int>(player, layout::kPlayerState) != layout::kStatePlaying) return false;
	roster = g.original;
	if (!TurnDuelWaiting()) roster.excluded |= g.session.Excluded();
	roster.abandoned |= g.session.Abandoned();
	if (roster.team) {
		unsigned mask, owner;
		if (!TurnReadMembership(g.room, mask, owner) || owner != g.room.local ||
			mask != (g.session.Mask() | (1u << g_session.slot))) return false;
		roster.waitUsed = g.session.WaitUsed();
		roster.waitLeftMs = {};
		const auto now = GetTickCount64();
		for (unsigned i = 0; i < turns::kSeats; ++i) {
			if ((g.session.WaitMask() & (1u << i)) && static_cast<int>(i) != g_session.slot)
				roster.waitLeftMs[i] = (std::max)(1u, g.session.WaitLeftMs(i, now));
		}
	}
	++roster.generation;
	return roster.Valid(g.session.Mask() | (1u << g_session.slot));
}

void TurnResumeAfterFreeze()
{
	auto &g = g_turns;
	if (!TurnControlsTransport() || !g.session.Started()) return;
	g.duel.CancelReload();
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
			g.original.reconnectPause = g.room.reconnectPause;
			g.original.team = turns::PlayingTeam(static_cast<const char *>(g.game),
				*reinterpret_cast<const char *const *>(addr::kGameSettings), g.original.Absent(0));
		}
		if (g.original.team) {
			g.room.teams = g.original.Absent(0);
			g.room.teamSide = g.original.team;
			g.room.waitUsed = g.original.waitUsed;
			g.room.waitLeftMs = g.original.waitLeftMs;
			if (g.reloadReceived) g.room.reloadElapsed = GetTickCount64() - g.reloadReceived;
		}
		const unsigned rival = g.original.DuelOpponent(g.room.local);
		if (rival < turns::kSeats && turns::IsPlayingDuel(static_cast<const char *>(g.game),
			*reinterpret_cast<const char *const *>(addr::kGameSettings), g.room.local, rival)) g.rival = rival;
		auto stream = g.room;
		stream.match = g.original.SessionId();
		if (!g.session.Start(stream, tick, GetTickCount64())) return Fail("invalid room");
		// Steam has already removed a departing player by the time we announce them.
		for (unsigned i = 0; i < turns::kSeats; ++i) {
			if (!g.original.players[i]) continue;
			const auto player = layout::PlayerAt(static_cast<const char *>(g.game), i);
			g.names[i] = layout::StringValue(player + layout::kPlayerName, 256);
			if (g.names[i].empty()) g.names[i] = TrFmt("Player %s", {std::to_string(i + 1)});
		}
		// Steam can still admit reserved players from an earlier generation.
		g.room.roster = g.original.players;
		if (g.original.generation)
			LogI("net", "coordinated turns: restarting after reload %u, active seats %u", g.original.generation, g.session.Mask());
		LogI("match", "session bound id=%llu local=%u host=%u generation=%u reconnect_pause=%d",
			g.room.match, g.room.local, g.room.host, g.original.generation, g.room.reconnectPause);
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
	telemetry::Generation(g.original.generation);
	// Read defeat at the same tick as the counters. The end screen and
	// player states at packet arrival may already belong to a later turn.
	const auto *game = static_cast<const char *>(g.game);
	g.defeated = g.teamSurrenders & g.session.Mask();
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
	if (g.original.team && !g.teamWon && !turns::StandingPlayers(static_cast<const char *>(g.game), g.room.teams)) {
		g.teamWon = true;
		g.session.TeamFinished();
		g_waitWake = false;
	}
	RecoverLocalTurn();
	if ((g.tick - kFirstTurn) % 250 == 0)
		LogI("net", "coordinated turns: tick %u, checked %u, local orders %u, scheduled %u", g.tick, g.session.Checked(), g.sent, g.applied);
	++g.tick;
}

namespace {
void FinishLastPlayer()
{
	auto &g = g_turns;
	g.recovering = false;
	g.held.clear();
	const auto now = GetTickCount64();
	const bool duel = g.rival < turns::kSeats;
	bool timeout = false;
	if (duel) {
		const bool started = g.duel.Active();
		const bool quit = (g.session.Abandoned() & (1u << g.rival)) != 0;
		const auto decision = g.duel.Resolve(now, RejoinActiveDuel(), g.surrendered == static_cast<int>(g.rival), quit, g.room.reconnectPause);
		if (decision == turns::DuelDecision::Wait) {
			g_waitWake = true;
			if (!started) LogI("match", "duel reconnect wait id=%llu seat=%u tick=%u seconds=%u",
				g.room.match, g.rival, g.tick, g.duel.SecondsLeft(now));
			return;
		}
		if (g_session.role == kHost) HostCancel("The game has ended");
		if (decision == turns::DuelDecision::PreserveResult) {
			g_waitWake = false;
			g.exiting = g.skipped = true;
			return;
		}
		timeout = decision == turns::DuelDecision::Timeout;
		if (decision == turns::DuelDecision::NoPause || decision == turns::DuelDecision::Abandoned)
			LogI("match", "duel ended by departure id=%llu seat=%u tick=%u voluntary=%d", g.room.match, g.rival, g.tick, quit);
	}
	// A late arrival or a cancelled transfer may still appear in Steam.
	// Membership validates the original lobby, match, identities and owner.
	unsigned mask, owner;
	const bool valid = TurnReadMembership(g.room, mask, owner) && owner == g.room.local &&
		(mask == (1u << g.room.local) || (timeout && mask == ((1u << g.room.local) | (1u << g.rival))));
	if (!valid && duel) {
		if (!g.invalidSince) g.invalidSince = now;
		if (now - g.invalidSince < 10000) return;
	}
	g_waitWake = false;
	g.exiting = g.skipped = true;
	if (!valid) {
		LogI("net", "coordinated turns: last player left or room changed before victory");
		return;
	}
	if (timeout) LogI("match", "duel reconnect expired id=%llu seat=%u tick=%u", g.room.match, g.rival, g.tick);
	NetDropLastPlayerVictory(g.game, g.room.local);
}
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
	const unsigned winner = TeamWinner();
	if (winner < turns::kSeats) {
		// Everyone has reached the same checkpoint and received the owner's
		// expiry. The last connected client still has to own the same room.
		if (g.session.LastPlayer()) {
			unsigned mask, owner;
			if (!TurnReadMembership(g.room, mask, owner) || owner != g.room.local) return;
		}
		if (g_session.role == kHost) HostCancel("The game has ended");
		void *expected = g.game;
		if (!NetDropTeamVictory(expected, winner) || g.game != expected || Game() != expected) return;
		g.teamWon = true;
		g_waitWake = false;
		LogI("match", "team victory by departure id=%llu winner=%u tick=%u active=%u waiting=%u",
			g.room.match, winner, g.tick, g.session.Mask(), g.session.WaitMask());
		g.session.TeamFinished();
	}
	if (g.session.LastPlayer()) {
		if (g.original.team) {
			if (g.session.WaitMask() && !g.teamWon) return;
			g.exiting = g.skipped = true;
			g.recovering = false;
			g.held.clear();
			g_waitWake = false;
		} else FinishLastPlayer();
	} else if (g.session.Removed()) {
		if (g.session.Isolated()) SendAll();
		else telemetry::Signal(telemetry::Lag);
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
			SaveTurnDesync(static_cast<int>(tick), DesyncContext(tick) + ", local exit after defeat", g.session.ComparedStates(), g.original.generation, true);
			ReportTransport(tick, 2);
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

bool RejoinConfirmQuit()
{
	auto &g = rejoin_impl::g_turns;
	if ((!RejoinActiveDuel() && !RejoinActiveTeams()) || RejoinReloading() || !g.session.Started()) return false;
	const unsigned local = g.room.local;
	const auto game = static_cast<const char *>(g.game);
	if (local >= turns::kSeats || (g.teamSurrenders & (1u << local)) ||
		layout::LocalPlayer(game) != layout::PlayerAt(game, local) ||
		Field<int>(layout::PlayerAt(game, local), layout::kPlayerState) != layout::kStatePlaying) return false;
	const auto notice = g.session.ConfirmQuit();
	if (!notice.empty()) {
		for (unsigned i = 0; i < turns::kSeats; ++i) {
			if (i != local && (g.session.Mask() & (1u << i))) rejoin_impl::TurnSend(g.room.roster[i], notice);
		}
	}
	LogI("match", "menu exit confirmed id=%llu seat=%u tick=%u generation=%u notice=%d",
		g.room.match, local, g.tick, g.original.generation, !notice.empty());
	return true;
}

int RejoinTurnMask()
{
	const auto &g = rejoin_impl::g_turns;
	if (!g.session.Started() || !rejoin_impl::TurnControlsTransport()) return -1;
	return static_cast<int>(g.session.Mask());
}

bool RejoinActiveDuel()
{
	const auto &g = rejoin_impl::g_turns;
	if (g.rival >= turns::kSeats || g.exiting || g.failed || g.surrendered >= 0 || g.session.Removed() ||
		g.session.Desynced() || !rejoin_impl::TurnControlsTransport()) return false;
	const auto game = static_cast<const char *>(g.game);
	return Field<int>(layout::PlayerAt(game, g.room.local), layout::kPlayerState) == layout::kStatePlaying &&
		Field<int>(layout::PlayerAt(game, g.rival), layout::kPlayerState) == layout::kStatePlaying;
}

void RejoinDuelSurrendered(int seat)
{
	auto &g = rejoin_impl::g_turns;
	if (RejoinActiveDuel() && (seat == static_cast<int>(g.room.local) || seat == static_cast<int>(g.rival)))
		g.surrendered = seat;
}

bool RejoinActiveTeams()
{
	const auto &g = rejoin_impl::g_turns;
	return g.original.team && !g.teamWon && !g.exiting && !g.failed && !g.session.Removed() &&
		rejoin_impl::TurnControlsTransport() && turns::StandingPlayers(static_cast<const char *>(g.game), g.room.teams);
}

void RejoinTeamSurrendered(int seat)
{
	auto &g = rejoin_impl::g_turns;
	if (RejoinActiveTeams() && seat >= 0 && seat < static_cast<int>(turns::kSeats))
		g.teamSurrenders |= 1u << seat;
}

std::vector<RejoinCountdown> RejoinCountdowns()
{
	const auto &g = rejoin_impl::g_turns;
	const auto now = GetTickCount64();
	if (rejoin_impl::TurnDuelWaiting())
		return {{g.names[g.rival], g.duel.SecondsLeft(now), g.duel.Reloading()}};
	std::vector<RejoinCountdown> waits;
	if (rejoin_impl::TurnTeamWaiting()) {
		for (unsigned i = 0; i < turns::kSeats; ++i) {
			const bool reloading = g.session.TeamSaveSlot() == static_cast<int>(i);
			if (!reloading && !(g.session.WaitMask() & (1u << i))) continue;
			waits.push_back({g.names[i], (g.session.WaitLeftMs(i, now) + 999) / 1000, reloading});
		}
	}
	return waits;
}

unsigned RejoinDepartedSeats()
{
	return rejoin_impl::g_departed.load();
}
