// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Imperivm Resurrected contributors
// Part of Imperivm Liga Steam. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#include "net/turnsession.h"

#include <algorithm>
#include <utility>

namespace turns {
namespace {
constexpr unsigned kTimeoutMs = 12000;
constexpr unsigned kActiveTimeoutMs = 2 * kWindow * kStepMs;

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
	return Removed() ? 0 : Destinations();
}

void Session::LeaveLocally()
{
	const unsigned bit = 1u << room_.local;
	excluded_ |= bit;
	mask_ &= ~bit;
	running_ = false;
	output_.clear();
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
	for (auto it = checks_.begin(); it != checks_.end();) {
		if ((it->second.seen & mask_) == mask_) {
			++checked_;
			it = checks_.erase(it);
		} else ++it;
	}
	return true;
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
	if (!running_ || Removed() || LastPlayer() || !error_.empty() || now < last_) return;
	// The reload wait counts toward neither the turn clock nor the grace
	// period for a departure that Steam must still confirm.
	last_ = progress_ = now;
	ForgetObservation();
}

bool Session::AdvanceClock(uint64_t now)
{
	if (now < last_) return Fail("local clock moved backwards");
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
	if (Removed() || LastPlayer()) return true;
	if (!Started() || !error_.empty()) return false;
	if (!peer || peer == room_.roster[room_.local] || std::find(room_.roster.begin(), room_.roster.end(), peer) == room_.roster.end()) return true;
	Packet p;
	if (!Decode(wire, p)) return Fail("invalid message");
	if (p.lobby != room_.lobby || p.match != room_.match) return true;
	if (room_.roster[p.seat] != peer) return Fail("sender does not match the room");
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
	if (p.kind == Kind::Ready) {
		if ((ready_ & bit) || p.roster != room_.roster || p.owner != room_.host) return Fail("inconsistent seat map or owner");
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
		return Marker(p, now);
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
		return CheckState(p.seat, p.state);
	default:
		return Fail("unknown message");
	}
}

bool Session::HasInputCredit() const
{
	return running_ && !LastPlayer() && !Migrating() && error_.empty() && inputs_[room_.local].size() < kInputCredit;
}

bool Session::Submit(Input input, uint64_t now)
{
	if (!running_ || LastPlayer() || Migrating() || nextState_[room_.local] == first_ || !error_.empty() || !AdvanceClock(now) || Removed()) return false;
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
			if (in.seat == room_.local || !Verify(in) || awaitingDirect_[in.seat].size() >= kWindow) return false;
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
	if (Migrating() && !Migrate(now)) return false;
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

bool Session::CheckState(unsigned seat, const SyncSnapshot &state)
{
	if (state.tick < 0 || static_cast<unsigned>(state.tick) != nextState_[seat]++) return Fail("state sequence");
	auto &check = checks_[state.tick];
	// Other senders can overtake the coordinator's roster notification.
	if (checks_.size() > kWindow + kInputCredit) return Fail("unconfirmed states");
	if (!check.seen) {
		check.state = state;
		check.firstSeat = seat;
	} else {
		const std::string diff = SyncSnapshotDiff(check.state, state);
		if (!diff.empty()) {
			// The two compared states need not include this machine. Keep
			// both locally without changing the bounded abort message.
			comparedStates_ = "Seat " + std::to_string(check.firstSeat) + ": " + SyncSnapshotLine(check.state) +
				"\r\nSeat " + std::to_string(seat) + ": " + SyncSnapshotLine(state) + "\r\n";
			std::string why = MismatchPrefix(state.tick) + diff +
				" (seats " + std::to_string(check.firstSeat) + " and " + std::to_string(seat);
			if (check.state.counters[5] != state.counters[5])
				why += ", netcmds " + std::to_string(check.state.counters[5]) + " and " + std::to_string(state.counters[5]);
			return Fail(why + ")", static_cast<unsigned>(state.tick));
		}
	}
	check.seen |= 1u << seat;
	if ((check.seen & mask_) == mask_) {
		++checked_;
		checks_.erase(state.tick);
	}
	return true;
}

bool Session::Record(const SyncSnapshot &state)
{
	if (Removed() || LastPlayer() || !error_.empty()) return false;
	if (!inTick_ || state.tick < 0 || static_cast<unsigned>(state.tick) != receiver_.Next() - 1) return Fail("wrong local state tick");
	inTick_ = false;
	Packet p;
	p.kind = Kind::State;
	p.state = state;
	p.state.mask = StateMask();
	return CheckState(room_.local, p.state) && Broadcast(std::move(p));
}
}
