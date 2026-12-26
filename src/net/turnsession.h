// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Imperivm Resurrected contributors
// Part of Imperivm Liga Steam. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#pragma once
#include <array>
#include <cstdint>
#include <deque>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "core/syncdiag.h"
#include "net/turnelection.h"
#include "net/turnqueue.h"
#include "net/turnwire.h"

namespace turns {
struct Room {
	uint64_t lobby = 0, match = 0;
	// The initial Steam owner. Session tracks ownership changes independently.
	unsigned local = 0, host = 0;
	std::array<uint64_t, kSeats> roster{};
	LinkCosts costs{};
	// All original seats of a balanced team match, including absent seats.
	unsigned teams = 0, teamSide = 0, waitUsed = 0;
	std::array<unsigned, kSeats> waitLeftMs{};
	uint64_t reloadElapsed = 0;
	bool reconnectPause = false;
};

class Session {
public:
	bool Start(const Room &room, unsigned tick, uint64_t now);
	bool Receive(uint64_t peer, const std::string &wire, uint64_t now);
	bool Observe(unsigned mask, unsigned owner, uint64_t now);
	void ForgetObservation() { observed_ = 0; }
	void ResumeAfterReloadCancel(uint64_t now);
	std::string ConfirmQuit() const;
	unsigned Abandoned() const { return abandoned_; }
	unsigned WaitMask() const { return receiver_.Next() > first_ ? waiting_ : 0; }
	unsigned WaitUsed() const { return room_.waitUsed; }
	bool TeamCheckpoint() const { return !inTick_ && receiver_.Next() > exclusionTick_; }
	unsigned WaitLeftMs(unsigned seat, uint64_t now) const;
	unsigned TeamExpired() const { return room_.teams & ~(mask_ | waiting_); }
	int TeamSaveSlot() const { return WaitMask() && !Migrating() ? teamSave_ : -1; }
	bool RequestTeamSave(unsigned slot, uint64_t now);
	bool PollTeamWait(uint64_t now);
	void TeamFinished();
	bool LastPlayer() const { return lastPlayer_; }
	bool Migrating() const { return (move_.frozen & (1u << room_.local)) != 0; }
	unsigned Mask() const { return mask_; }
	unsigned StateMask() const { return wireMask_; }
	unsigned Destinations() const { return Migrating() ? move_.remaining : mask_; }
	unsigned Recipients(const std::string &wire) const;
	unsigned Excluded() const { return excluded_; }
	unsigned Desynced() const { return desynced_; }
	unsigned DesyncTick() const { return desyncTick_; }
	bool Isolated() const { return (desynced_ & (1u << room_.local)) != 0; }
	bool WaitingForDeparture() const { return (desynced_ & mask_) != 0; }
	bool Removed() const { return (excluded_ & (1u << room_.local)) != 0; }
	unsigned QueuedFrames() const { return static_cast<unsigned>(frames_.size()); }
	bool HasInputCredit() const;
	unsigned Owner() const { return room_.host; }
	bool Submit(Input input, uint64_t now);
	// A false return without a failure means the game should poll again.
	bool Next(uint64_t now, Frame &frame);
	bool Record(const SyncSnapshot &state, unsigned defeated = 0);
	void Abort(const std::string &reason);
	const std::string &Error() const { return error_; }
	unsigned AbortOrigin() const { return abortOrigin_; }
	unsigned AbortSender() const { return abortSender_; }
	unsigned AbortTick() const { return abortTick_; }
	bool StateMismatch() const;
	const std::string &ComparedStates() const { return comparedStates_; }
	const SyncSnapshot *ComparedPair() const { return comparedStates_.empty() ? nullptr : pair_.data(); }
	unsigned Checked() const { return checked_; }
	unsigned Coordinator() const { return election_.seat; }
	const char *ElectionReason() const { return election_.reason; }
	bool Started() const { return mask_ != 0; }
	std::vector<std::string> TakeOutput();

private:
	struct DefeatVotes {
		std::array<unsigned, kSeats> masks{};
		unsigned Agreed(unsigned members) const;
	};
	struct Check {
		std::array<SyncSnapshot, kSeats> states{};
		DefeatVotes defeated;
		unsigned seen = 0, firstSeat = 0;
		bool split = false;
	};
	bool Fail(const std::string &reason, unsigned tick = 0);
	bool Stop(AbortInfo info, unsigned sender);
	bool Broadcast(Packet packet);
	bool Accept(Packet packet, uint64_t now);
	bool Confirm(unsigned seat, unsigned candidate, uint64_t now);
	bool CheckState(unsigned seat, const SyncSnapshot &state, unsigned defeated);
	bool ReviewChecks(unsigned members);
	bool ResolveSplit(const Check &check, unsigned members, unsigned previouslyDefeated);
	bool CheckDeadline();
	bool Exclude(const Packet &p);
	void LeaveLocally();
	bool AdvanceClock(uint64_t now);
	void WaitForDepartures(unsigned dropped, unsigned defeated, unsigned voluntary, uint64_t now);
	bool VerifyQuit(const QuitNotice &q) const;
	bool OwnsWait() const;
	bool TeamControl(const Packet &p, uint64_t now);
	bool ConfirmInputs(const Frame &frame) const;
	struct Migration {
		unsigned remaining = 0, owner = 0, frozen = 0, resumed = 0;
		Election election;
		std::array<unsigned, kSeats> at{}, votes{}, owners{};
		std::array<unsigned, kSeats> waiting{}, quits{};
		unsigned source = kSeats, target = 0, cursor = 0, sender = kSeats;
		bool Recovering() const { return source != kSeats || sender != kSeats || resumed; }
		uint64_t digest = 0;
		unsigned end = 0;
		std::deque<Frame> replay;
		std::deque<Packet> future;
	};
	bool Marker(const Packet &p, uint64_t now);
	bool Replay(Packet p);
	bool Migrate(uint64_t now);
	bool FinishMigration(uint64_t now, unsigned present);
	void Remember(const Frame &frame);
	bool CreateKey(Proof &publicKey);
	bool Sign(Input &in) const;
	bool Verify(const Input &in) const;
	struct Keys;
	std::shared_ptr<Keys> keys_;
	std::array<Proof, kSeats> publicKeys_{};

	Migration move_;
	std::deque<Frame> history_;
	uint64_t digest_ = 14695981039346656037ull;
	unsigned observed_ = 0, owner_ = 0;
	uint64_t since_ = 0;

	Room room_;
	CostTable costs_{};
	Election election_;
	unsigned proposed_ = kSeats, confirmed_ = 0;
	// Input/state packets from a third peer can overtake an exclusion.
	// Keep their wire roster stable until the next ordinary migration.
	unsigned wireMask_ = 0, excluded_ = 0;
	std::array<Proof, kSeats> quitProofs_{};
	unsigned abandoned_ = 0;
	unsigned mask_ = 0, ready_ = 0, localSeq_ = 0, checked_ = 0, first_ = 0;
	uint64_t time_ = 0, last_ = 0, progress_ = 0;
	bool running_ = false, inTick_ = false;
	bool lastPlayer_ = false, teamFinished_ = false;
	unsigned waiting_ = 0, lastDefeated_ = 0, exclusionTick_ = 0;
	uint64_t waitStalledSince_ = 0;
	int teamSave_ = -1;
	std::array<uint64_t, kSeats> waitUntil_{};
	TurnQueue queue_;
	Receiver receiver_;
	std::array<std::deque<Input>, kSeats> inputs_;
	std::array<std::deque<Proof>, kSeats> awaitingDirect_;
	std::array<unsigned, kSeats> sequences_{}, nextState_{};
	std::deque<Frame> frames_;
	std::map<unsigned, Check> checks_;
	unsigned retiredBefore_ = 0;
	DefeatVotes previousDefeats_;
	unsigned desynced_ = 0, desyncTick_ = 0;
	std::vector<std::string> output_;
	unsigned abortOrigin_ = kSeats, abortSender_ = kSeats, abortTick_ = 0;
	std::string error_, comparedStates_;
	std::array<SyncSnapshot, 2> pair_{};
};
}
