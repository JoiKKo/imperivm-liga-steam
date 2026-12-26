// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Imperivm Resurrected contributors
// Part of Imperivm Liga Steam. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#include "net/turnsession.h"

#include <algorithm>
#include <initializer_list>
#include <utility>

namespace turns {
namespace {
constexpr unsigned kTimeoutMs = 12000;
constexpr unsigned kActiveTimeoutMs = 2 * kWindow * kStepMs;
// Signed orders may keep arriving through the coordinator while two guests
// cannot reach each other. Keep at most 1 MiB of pending proofs per sender.
constexpr unsigned kMaxAwaiting = 16384;

std::string MismatchPrefix(unsigned tick)
{
	return "state mismatch on tick " + std::to_string(tick) + " in ";
}

Input AbortProof(const AbortInfo &info)
{
	// Reserve a command count outside the input domain so an order
	// signature can never stand in for a relayed cancellation.
	return {info.origin, info.tick, kMaxCommands + 1, info.reason, info.proof};
}

Input QuitProof(const QuitNotice &q)
{
	// No order, pause or cancellation can double as consent to abandon.
	return {q.seat, 0, kMaxCommands + 2, "quit", q.proof};
}
}

std::string Session::ConfirmQuit() const
{
	if (!running_ || Removed() || LastPlayer() || !error_.empty() || teamFinished_) return {};
	auto notice = QuitProof({room_.local, {}});
	if (!Sign(notice)) return {};
	Packet p;
	p.kind = Kind::Quit;
	p.lobby = room_.lobby;
	p.match = room_.match;
	p.mask = wireMask_;
	p.seat = room_.local;
	p.quits.push_back({room_.local, notice.proof});
	return Encode(p);
}

bool Session::VerifyQuit(const QuitNotice &q) const
{
	return q.seat < kSeats && (ready_ & (1u << q.seat)) && Verify(QuitProof(q));
}

bool Session::Start(const Room &room, unsigned tick, uint64_t now)
{
	*this = Session{};
	if (room.local >= kSeats || room.host >= kSeats || !room.roster[room.host] || !room.roster[room.local]) return Fail("invalid seats");
	room_ = room;
	first_ = tick;
	for (unsigned i = 0; i < kSeats; ++i) {
		if (room.roster[i]) mask_ |= 1u << i;
	}
	if (!receiver_.Start(mask_, tick)) return Fail("invalid roster");
	wireMask_ = mask_;
	nextState_.fill(tick);
	ready_ = 1u << room.local;
	costs_[room.local] = room.costs;
	last_ = progress_ = now;
	Packet hello;
	hello.reconnectPause = room.reconnectPause;
	if (room.teams) {
		hello.kind = Kind::TeamReady;
		hello.teams = room.teams;
		hello.teamSide = room.teamSide;
		hello.waitUsed = room.waitUsed;
		hello.waitLeftMs = room.waitLeftMs;
		for (unsigned i = 0; i < kSeats; ++i) {
			if (!room.waitLeftMs[i]) continue;
			waiting_ |= 1u << i;
			const auto left = room.waitLeftMs[i];
			waitUntil_[i] = now + (room.reloadElapsed >= left ? 0 : left - room.reloadElapsed);
		}
	}
	if (!CreateKey(hello.publicKey)) return Fail("cannot create match key");
	publicKeys_[room.local] = hello.publicKey;
	hello.roster = room.roster;
	hello.owner = room.host;
	hello.costs = room.costs;
	return Broadcast(std::move(hello));
}

void Session::Abort(const std::string &reason)
{
	Fail(reason);
}

bool Session::StateMismatch() const
{
	// A relay carries the original tick and reason, even if this peer
	// has already advanced or has yet to execute the disputed turn.
	return abortTick_ && error_.find(MismatchPrefix(abortTick_)) == 0 && error_.find(" (seats ") != std::string::npos;
}

bool Session::Fail(const std::string &reason, unsigned tick)
{
	if (Removed() || LastPlayer() || !error_.empty()) return false;
	AbortInfo info;
	info.origin = Started() ? room_.local : kSeats;
	info.tick = tick ? tick : receiver_.Next() - (inTick_ ? 1u : 0u);
	info.reason = ValidAbortReason(reason) ? reason : "session aborted";
	if (Started() && publicKeys_[room_.local] != Proof{}) {
		Input signedInfo = AbortProof(info);
		if (Sign(signedInfo)) info.proof = signedInfo.proof;
	}
	return Stop(std::move(info), Started() ? room_.local : kSeats);
}

bool Session::Stop(AbortInfo info, unsigned sender)
{
	error_ = info.reason;
	abortOrigin_ = info.origin;
	abortSender_ = sender;
	abortTick_ = info.tick;
	output_.clear();
	if (wireMask_) {
		Packet p;
		p.kind = Kind::Abort;
		p.abort = std::move(info);
		Broadcast(std::move(p));
	}
	return false;
}

bool Session::Broadcast(Packet p)
{
	p.lobby = room_.lobby;
	p.match = room_.match;
	p.mask = p.kind == Kind::Exclude ? mask_ : wireMask_;
	p.seat = room_.local;
	auto wire = Encode(p);
	if (wire.empty() || output_.size() >= kWindow * 2) return Fail("cannot encode turn message");
	output_.push_back(std::move(wire));
	return true;
}

unsigned Session::Recipients(const std::string &wire) const
{
	// The reliable exclusion notice must reach the retiring seats too.
	if (wire.size() >= 24 && static_cast<Kind>(wire[5]) == Kind::Exclude)
		return static_cast<uint8_t>(wire[7]);
	if (Isolated()) return mask_;
	return Removed() ? 0 : Destinations();
}

void Session::LeaveLocally()
{
	const unsigned bit = 1u << room_.local;
	excluded_ |= bit;
	mask_ &= ~bit;
	running_ = false;
	// A defeated peer can be the last to measure a turn. Flush its final
	// state (and the frame if it was coordinator) before going to the menu.
	if (!Isolated()) output_.clear();
}

bool Session::Exclude(const Packet &p)
{
	if (!running_ || p.seat != Coordinator() || p.mask != mask_ || p.oldest < first_ ||
		p.next != receiver_.Next() + frames_.size() || nextState_[p.seat] != p.next)
		return Fail("invalid exclusion boundary");
	const unsigned dropped = mask_ & ~p.remaining;
	if (!dropped || (p.remaining & mask_) != p.remaining || !(p.remaining & (1u << Coordinator())))
		return Fail("invalid exclusion roster");
	if (room_.local == Coordinator() && !queue_.Reduce(p.remaining)) return Fail("cannot reduce turn queue");
	excluded_ |= dropped;
	mask_ = p.remaining;
	// The coordinator executes this frame immediately. A guest may still
	// have older frames queued when the exclusion changes the winning side.
	exclusionTick_ = p.next;
	if (Removed()) {
		LeaveLocally();
		return true;
	}
	if (dropped & (1u << room_.host)) room_.host = Coordinator();
	observed_ = 0;
	// The coordinator can exclude a silent peer just as another player
	// freezes for that same departure. Retire only superseded votes.
	if (move_.frozen && !move_.Recovering()) {
		for (unsigned i = 0; i < kSeats; ++i) {
			if (!(dropped & (1u << i)) && (move_.votes[i] & mask_) != mask_) continue;
			move_.frozen &= ~(1u << i);
			move_.votes[i] = move_.at[i] = move_.owners[i] = 0;
			if (i == room_.local) move_.remaining = 0;
		}
	}
	for (unsigned i = 0; i < kSeats; ++i) {
		if (!(dropped & (1u << i))) continue;
		// Frames already published are immutable. They carry their own
		// signed copies, including any orders still in transit at the cut.
		inputs_[i].clear();
		awaitingDirect_[i].clear();
	}
	return ReviewChecks(mask_);
}

bool Session::CheckDeadline()
{
	// Only the coordinator decides, after the last receive pump and
	// immediately before the 129th outstanding turn would be published.
	const unsigned next = receiver_.Next();
	unsigned remaining = mask_;
	for (unsigned i = 0; i < kSeats; ++i) {
		if (i != room_.local && next > nextState_[i] && next - nextState_[i] >= kWindow)
			remaining &= ~(1u << i);
	}
	if (remaining == mask_) return true;
	Packet p;
	p.kind = Kind::Exclude;
	p.seat = room_.local;
	p.mask = mask_;
	p.remaining = remaining;
	p.next = next;
	p.oldest = next - kWindow;
	return Broadcast(p) && Exclude(p);
}

std::vector<std::string> Session::TakeOutput()
{
	std::vector<std::string> out;
	out.swap(output_);
	return out;
}

void Session::ResumeAfterReloadCancel(uint64_t now)
{
	teamSave_ = -1;
	waitStalledSince_ = 0;
	if (!running_ || Removed() || LastPlayer() || !error_.empty() || now < last_) return;
	// The reload wait counts toward neither the turn clock nor the grace
	// period for a departure that Steam must still confirm.
	last_ = progress_ = now;
	ForgetObservation();
}

bool Session::AdvanceClock(uint64_t now)
{
	if (now < last_) return Fail("local clock moved backwards");
	if (WaitMask() && !Migrating()) {
		// Only the owner can release the pause. A missing first state
		// after a reload must not keep everyone at zero indefinitely.
		bool counting = false;
		for (unsigned i = 0; i < kSeats; ++i) counting |= WaitLeftMs(i, now) != 0;
		if (counting || teamSave_ >= 0) waitStalledSince_ = 0;
		else if (!waitStalledSince_) waitStalledSince_ = now;
		else if (now - waitStalledSince_ > kActiveTimeoutMs) return Fail("team wait timeout");
		last_ = progress_ = now;
		return true;
	}
	// A guest can stall immediately after agreement, before applying
	// even the first frame. Its timeout must outlive the 128-turn window.
	const bool active = running_ && !Migrating() && (room_.local != Coordinator() || receiver_.Next() > first_);
	if (now - progress_ > (active ? kActiveTimeoutMs : kTimeoutMs)) {
		if (!active || room_.local == Coordinator()) return Fail("turn timeout");
		LeaveLocally();
		return true;
	}
	// A suspended game must not produce a burst of overdue frames on resume.
	time_ += std::min<uint64_t>(now - last_, kStepMs);
	last_ = now;
	return true;
}

bool Session::Receive(uint64_t peer, const std::string &wire, uint64_t now)
{
	if (Removed()) return true;
	if (LastPlayer()) {
		// A final notice can arrive after Steam reported the departure.
		// With no peers left it cannot change another survivor's decision.
		Packet late;
		if (!room_.reconnectPause || teamFinished_ || !peer || !Decode(wire, late) || late.kind != Kind::Quit ||
			late.lobby != room_.lobby || late.match != room_.match || late.seat == room_.local ||
			room_.roster[late.seat] != peer) return true;
		const unsigned bit = 1u << late.seat;
		if (!((abandoned_ | lastDefeated_ | desynced_) & bit) && VerifyQuit(late.quits.front())) {
			abandoned_ |= bit;
			excluded_ |= bit;
			waiting_ &= ~bit;
		}
		return true;
	}
	if (!Started() || !error_.empty()) return false;
	if (!peer || peer == room_.roster[room_.local] || std::find(room_.roster.begin(), room_.roster.end(), peer) == room_.roster.end()) return true;
	Packet p;
	if (!Decode(wire, p)) return Fail("invalid message");
	if (p.lobby != room_.lobby || p.match != room_.match) return true;
	if (room_.roster[p.seat] != peer) return Fail("sender does not match the room");
	// A menu exit also works while the turn clock is stopped. Keep the
	// notice as evidence until Steam confirms this seat really left.
	if (p.kind == Kind::Quit) {
		const auto &q = p.quits.front();
		if (quitProofs_[q.seat] == Proof{} && VerifyQuit(q)) quitProofs_[q.seat] = q.proof;
		return true;
	}
	if (!(mask_ & (1u << p.seat))) return true;
	// A delayed Resume from a departed peer may belong to the handoff
	// we just completed. Keep current-stream direct inputs until replay.
	if (Migrating() && !(move_.remaining & (1u << p.seat)) && (move_.Recovering() || p.mask != wireMask_)) return true;
	if (p.mask != (p.kind == Kind::Exclude ? mask_ : wireMask_)) {
		// A new turn can overtake a different peer's final Resume.
		if (p.mask != move_.remaining || !(move_.resumed & (1u << p.seat)) || move_.future.size() >= kWindow * kSeats)
			return Fail("unexpected turn roster");
		move_.future.push_back(std::move(p));
		return true;
	}
	return (p.kind == Kind::Abort || AdvanceClock(now)) && (Removed() || Accept(std::move(p), now));
}

bool Session::Confirm(unsigned seat, unsigned candidate, uint64_t now)
{
	// Steam orders messages per sender. A fast peer may confirm before the
	// last Ready from a different peer reaches us. Our own vote is mandatory.
	const unsigned bit = 1u << seat;
	if ((confirmed_ & bit) || (proposed_ != kSeats && proposed_ != candidate))
		return Fail("inconsistent coordinator confirmation");
	proposed_ = candidate;
	confirmed_ |= bit;
	if (confirmed_ != mask_) return true;
	if (election_.seat != proposed_) return Fail("coordinator disagreement");
	if (room_.local == election_.seat && !queue_.Start(mask_, receiver_.Next(), time_)) return Fail("cannot start turn queue");
	progress_ = now;
	running_ = true;
	return true;
}

bool Session::Accept(Packet p, uint64_t now)
{
	const unsigned bit = 1u << p.seat;
	if (p.kind == Kind::Abort) {
		const unsigned origin = p.abort.origin;
		if (origin == room_.local || !(Destinations() & (1u << origin)) || p.abort.tick < first_) return true;
		// Steam authenticates direct notices even if Ready could not be sent.
		// Only the original player's match key can authenticate a relay.
		if (origin != p.seat && (!(ready_ & (1u << origin)) || !Verify(AbortProof(p.abort)))) return true;
		return Stop(std::move(p.abort), p.seat);
	}
	if (p.kind == Kind::Ready || p.kind == Kind::TeamReady) {
		if ((ready_ & bit) || p.roster != room_.roster || p.owner != room_.host || p.teams != room_.teams ||
			p.teamSide != room_.teamSide || p.waitUsed != room_.waitUsed || p.waitLeftMs != room_.waitLeftMs ||
			p.reconnectPause != room_.reconnectPause)
			return Fail("inconsistent seat map or owner");
		costs_[p.seat] = p.costs;
		publicKeys_[p.seat] = p.publicKey;
		ready_ |= bit;
		if (ready_ != mask_) return true;
		election_ = Elect(mask_, room_.host, costs_);
		if (election_.seat >= kSeats) return Fail("invalid election");
		progress_ = now;
		Packet vote;
		vote.kind = Kind::Confirm;
		vote.coordinator = election_.seat;
		return Confirm(room_.local, election_.seat, now) && Broadcast(std::move(vote));
	}
	if (!(ready_ & bit)) return Fail("message before seat confirmation");
	if (p.kind == Kind::Confirm) return Confirm(p.seat, p.coordinator, now);
	if (!(confirmed_ & bit) || election_.seat >= kSeats) return Fail("message before coordinator confirmation");
	if (move_.resumed & bit) return Fail("old traffic after resume");
	switch (p.kind) {
	case Kind::Exclude:
		return Exclude(p);
	case Kind::Freeze:
	case Kind::Resume:
	case Kind::TeamResume:
		return Marker(p, now);
	case Kind::TeamExpiry:
	case Kind::TeamSave:
		return TeamControl(p, now);
	case Kind::Replay:
		return Replay(std::move(p));
	case Kind::Input: {
		if ((move_.frozen & bit) || nextState_[p.seat] == first_ || p.input.seat != p.seat ||
			p.input.sequence != ++sequences_[p.seat])
			return Fail("invalid input sequence or backlog");
		auto &pending = awaitingDirect_[p.seat];
		if (!pending.empty()) {
			if (pending.front() != p.input.proof || !Verify(p.input)) return Fail("conflicting late input");
			pending.pop_front();
			return true;
		}
		if (inputs_[p.seat].size() >= kWindow + kInputCredit) return Fail("direct input backlog");
		inputs_[p.seat].push_back(p.input);
		if (!Migrating() && room_.local == election_.seat && (!running_ || !queue_.Submit(std::move(p.input), time_))) return Fail("coordinator input queue");
		return true;
	}
	case Kind::Frame:
		if (move_.frozen & bit) return Fail("frame after freeze");
		if (Migrating() && !(move_.remaining & bit)) return true;
		if (p.seat != election_.seat || frames_.size() >= kWindow || p.frame.tick != receiver_.Next() + frames_.size() ||
			(p.frame.tick == first_ && !p.frame.inputs.empty()))
			return Fail("invalid frame source or tick");
		for (const Input &in : p.frame.inputs) {
			if (!(mask_ & (1u << in.seat))) return Fail("order after exclusion");
		}
		frames_.push_back(std::move(p.frame));
		return true;
	case Kind::State:
		if (room_.local == election_.seat && static_cast<unsigned>(p.state.tick) >= receiver_.Next())
			return Fail("state before the coordinator published its turn");
		return CheckState(p.seat, p.state, p.defeated);
	default:
		return Fail("unknown message");
	}
}

bool Session::HasInputCredit() const
{
	return running_ && !LastPlayer() && !Migrating() && !WaitMask() && !WaitingForDeparture() &&
		error_.empty() && inputs_[room_.local].size() < kInputCredit;
}

bool Session::Submit(Input input, uint64_t now)
{
	if (!running_ || LastPlayer() || Migrating() || WaitMask() || nextState_[room_.local] == first_ || !error_.empty() || !AdvanceClock(now) || Removed()) return false;
	Packet p;
	p.seat = room_.local;
	p.kind = Kind::Input;
	input.sequence = ++localSeq_;
	if (!Sign(input)) return Fail("cannot sign local batch");
	p.input = std::move(input);
	return Broadcast(p) && Accept(std::move(p), now);
}

bool Session::ConfirmInputs(const Frame &frame) const
{
	for (const Input &in : frame.inputs) {
		if (in.seat >= kSeats) return false;
		if (inputs_[in.seat].empty()) {
			if (in.seat == room_.local || !Verify(in) || awaitingDirect_[in.seat].size() >= kMaxAwaiting) return false;
			continue;
		}
		const Input &direct = inputs_[in.seat].front();
		if (in.sequence != direct.sequence || in.commands != direct.commands || in.packet != direct.packet || in.proof != direct.proof) return false;
	}
	return true;
}

bool Session::Next(uint64_t now, Frame &frame)
{
	if (!Started() || Removed() || LastPlayer() || !error_.empty() || !AdvanceClock(now) || !running_) return false;
	if (inTick_) return Fail("missing local state");
	if (Migrating()) {
		if (!Migrate(now)) return false;
		// Let the game resolve an abandoned side on the agreed checkpoint
		// before publishing the next frame, even on a repeated departure.
		if (room_.teams && !Migrating()) return false;
	}
	if (!Migrating() && WaitMask()) return false;
	// A peer may need to reach a disputed tick to cast its own vote.
	// Once isolated, the normal Steam departure drives the handoff,
	// including replay and a new election if the coordinator was defeated.
	if (!Migrating()) {
		if (WaitingForDeparture()) return false;
		for (const auto &entry : checks_) {
			if (entry.first >= receiver_.Next()) break;
			if (entry.second.split) return false;
		}
	}
	if (!Migrating() && election_.seat == room_.local && frames_.empty() && queue_.Due(time_)) {
		if (!CheckDeadline()) return false;
		Packet p;
		p.kind = Kind::Frame;
		if (!queue_.Pop(time_, p.frame) || !Broadcast(p)) return Fail("cannot close frame");
		frames_.push_back(std::move(p.frame));
	}
	if (frames_.empty()) return false;
	// A late direct copy must not stall a healthy peer. Verify the signed
	// batch carried in the frame and reconcile its direct copy on arrival.
	if (!ConfirmInputs(frames_.front()))
		return Fail(Migrating() ? "invalid proof for departed player" : "canonical frame differs from direct input");
	if (!receiver_.Accept(frames_.front())) return Fail("invalid frame sequence");
	frame = std::move(frames_.front());
	frames_.pop_front();
	Remember(frame);
	for (const Input &in : frame.inputs) {
		if (!inputs_[in.seat].empty()) inputs_[in.seat].pop_front();
		else if (Destinations() & (1u << in.seat)) awaitingDirect_[in.seat].push_back(in.proof);
	}
	progress_ = now;
	inTick_ = true;
	return true;
}

unsigned Session::DefeatVotes::Agreed(unsigned members) const
{
	// A departed peer's final packets can reach only some survivors.
	// Use precisely the same voters for defeat and snapshot comparison.
	unsigned agreed = ~0u;
	for (unsigned i = 0; i < kSeats; ++i) {
		if (members & (1u << i)) agreed &= masks[i];
	}
	return agreed;
}

bool Session::ResolveSplit(const Check &check, unsigned members, unsigned previouslyDefeated)
{
	const unsigned seen = check.seen & members;
	if (!(seen & (seen - 1))) return true;
	unsigned first = check.firstSeat;
	if (!(seen & (1u << first))) {
		first = 0;
		while (!(seen & (1u << first))) ++first;
	}
	const auto &a = check.states[first];
	unsigned other = 0;
	while (other < kSeats && (!(seen & (1u << other)) || SyncSnapshotDiff(a, check.states[other]).empty())) ++other;
	if (other == kSeats) return true;
	const auto &b = check.states[other];
	// Either side of the first disagreement can be the outlier. Only
	// consider seats all peers marked defeated on both consecutive turns.
	const unsigned defeated = check.defeated.Agreed(seen);
	const unsigned candidates = previouslyDefeated & defeated & ((1u << first) | (1u << other));
	unsigned isolated = 0;
	if (candidates && (seen != members || (members & ~defeated))) {
		for (unsigned i : {first, other}) {
			if (!(candidates & (1u << i))) continue;
			const auto &reference = i == first ? b : a;
			bool same = true;
			for (unsigned j = 0; j < kSeats; ++j) {
				if (i != j && (seen & (1u << j)) && !SyncSnapshotDiff(reference, check.states[j]).empty()) same = false;
			}
			if (same) isolated |= 1u << i;
		}
	}
	if (isolated && seen != members) return true;
	// Preserve every available sample, including matching seats, without waiting for missing votes or enlarging the abort.
	pair_ = {a, b};
	comparedStates_.clear();
	for (unsigned i = 0; i < kSeats; ++i) {
		if (seen & (1u << i)) comparedStates_ += "Seat " + std::to_string(i) + ": " + SyncSnapshotLine(check.states[i]) + "\r\n";
	}
	if (isolated && !(isolated & (isolated - 1))) {
		desynced_ |= isolated;
		desyncTick_ = static_cast<unsigned>(a.tick);
		if (Isolated()) LeaveLocally();
		// A later abort relayed to a survivor must not reuse this pair.
		else comparedStates_.clear();
		return true;
	}
	std::string why = MismatchPrefix(a.tick) + SyncSnapshotDiff(a, b) +
		" (seats " + std::to_string(first) + " and " + std::to_string(other);
	if (a.counters[5] != b.counters[5])
		why += ", netcmds " + std::to_string(a.counters[5]) + " and " + std::to_string(b.counters[5]);
	return Fail(why + ")", static_cast<unsigned>(a.tick));
}

bool Session::ReviewChecks(unsigned members)
{
	// FIFO per sender guarantees that the oldest pending turn is the
	// first one that can have all votes, even after a roster reduction.
	members &= ~desynced_;
	while (!checks_.empty() && members) {
		const auto &check = checks_.begin()->second;
		// At the retirement boundary a missing guest may still owe its
		// preceding vote. FIFO guarantees that every current voter has sent it.
		const unsigned voters = checks_.begin()->first == retiredBefore_ ? members & check.seen : members;
		if (check.split && !ResolveSplit(check, members, previousDefeats_.Agreed(voters))) return false;
		if (Removed() || (check.seen & members) != members) break;
		members &= ~desynced_;
		previousDefeats_ = check.defeated;
		++checked_;
		checks_.erase(checks_.begin());
	}
	return true;
}

bool Session::CheckState(unsigned seat, const SyncSnapshot &state, unsigned defeated)
{
	if (state.tick < 0 || static_cast<unsigned>(state.tick) != nextState_[seat]++) return Fail("state sequence");
	if (desynced_ & (1u << seat)) return true;
	const unsigned tick = static_cast<unsigned>(state.tick);
	if (tick < retiredBefore_) {
		if (tick + 1 == retiredBefore_) previousDefeats_.masks[seat] = defeated;
		return true;
	}
	if (checks_.size() >= kWindow + kInputCredit && !checks_.count(tick)) {
		// Only the coordinator can advance past the exclusion window, and
		// only after checking every remaining player. A guest can retire an
		// older matching sample without counting it as fully confirmed.
		const auto oldest = checks_.begin();
		const unsigned required = (1u << room_.local) | (1u << Coordinator());
		if (room_.local == Coordinator() || tick <= oldest->first || oldest->second.split || (oldest->second.seen & required) != required ||
			nextState_[Coordinator()] - oldest->first <= kWindow) return Fail("unconfirmed states");
		retiredBefore_ = oldest->first + 1;
		previousDefeats_ = oldest->second.defeated;
		checks_.erase(oldest);
	}
	auto &check = checks_[tick];
	if (!check.seen) check.firstSeat = seat;
	else if (!SyncSnapshotDiff(check.states[check.firstSeat], state).empty()) check.split = true;
	check.states[seat] = state;
	check.defeated.masks[seat] = defeated;
	check.seen |= 1u << seat;
	// A slow third seat can still owe the preceding tick. Its vote can
	// rule out a defeat, never create one. Reject a live split immediately.
	if (check.split && checks_.begin()->first < static_cast<unsigned>(state.tick)) {
		const auto previous = checks_.find(state.tick - 1);
		if (previous == checks_.end()) return Fail("missing preceding state");
		const unsigned members = mask_ & ~desynced_;
		return ResolveSplit(check, members, previous->second.defeated.Agreed(members & previous->second.seen));
	}
	return ReviewChecks(mask_);
}

bool Session::Record(const SyncSnapshot &state, unsigned defeated)
{
	if (Removed() || LastPlayer() || !error_.empty()) return false;
	if (!inTick_ || state.tick < 0 || static_cast<unsigned>(state.tick) != receiver_.Next() - 1) return Fail("wrong local state tick");
	inTick_ = false;
	Packet p;
	p.kind = Kind::State;
	p.state = state;
	p.state.mask = StateMask();
	p.defeated = lastDefeated_ = defeated & mask_;
	return CheckState(room_.local, p.state, p.defeated) && Broadcast(std::move(p));
}
}
