// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Imperivm Liga Steam contributors
// Part of Imperivm Liga Steam. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#include "core/reportdiag.h"

#include <algorithm>
#include <charconv>
#include <string_view>

#include "i18n/tr.h"

namespace {
using View = std::string_view;

bool Starts(View s, View prefix)
{
	return s.substr(0, prefix.size()) == prefix;
}

View After(View s, View key)
{
	const auto at = s.find(key);
	return at == View::npos ? View{} : s.substr(at + key.size());
}

std::string Text(View s, size_t limit = 240)
{
	std::string out(s.substr(0, limit));
	for (char &c : out) if (c < ' ' || c > '~') c = '?';
	return out;
}

std::string Token(View s)
{
	return Text(s.substr(0, s.find_first_of(" ,\r\n")), 48);
}

void Number(Json &j, const char *key, View s, unsigned max = 0xffffffffu)
{
	unsigned n = 0;
	if (s.empty()) return;
	const auto result = std::from_chars(s.data(), s.data() + s.size(), n);
	if (result.ec == std::errc{} && n <= max) j.Set(key, Json::MakeNumber(n));
}

void SetMatch(Json &j, View id)
{
	const auto value = Token(id);
	if (!value.empty() && value != "0" && value.size() <= 15 && value.find_first_not_of("0123456789") == std::string::npos)
		j.Set("match_ms", Json::MakeString(value));
}

Json Cancellation(const std::string &text)
{
	Json j = Json::MakeObject();
	SetMatch(j, After(text, "Match start (ms): "));
	Number(j, "tick", After(text, "Original tick: "));
	Number(j, "local_tick", After(text, "Local tick: "));
	Number(j, "local_seat", After(text, "Local: seat "), 7);
	Number(j, "origin_seat", After(text, "Origin: seat "), 7);
	Number(j, "sender_seat", After(text, "Sender: seat "), 7);
	Number(j, "checked", After(text, "Checked states: "));
	Number(j, "generation", After(text, "Reload generation: "));
	Number(j, "host_seat", After(text, "Host seat: "), 7);
	Number(j, "coordinator_seat", After(text, "Coordinator seat: "), 7);
	const auto reason = After(text, "Reason: ");
	j.Set("reason", Json::MakeString(Text(reason.substr(0, reason.find_first_of("\r\n")))));
	return j;
}

// The latest sidecar can predate every log in the report. An older client logged no
// match id, so require a matching original tick, local tick, state count and reason.
bool SameCancellation(const Json &event, const Json &side)
{
	if (event.GetString("kind") != "turns" || !side.Get("match_ms") || side.GetString("reason").empty() ||
		event.GetString("reason") != side.GetString("reason")) return false;
	for (const auto key : {"tick", "local_tick", "checked"}) {
		if (!side.Get(key) || event.GetInt64(key, -1) != side.GetInt64(key)) return false;
	}
	if (event.Get("match_ms") && event.GetString("match_ms") != side.GetString("match_ms")) return false;
	for (const auto key : {"generation", "local_seat", "origin_seat", "sender_seat"}) {
		if (event.Get(key) && side.Get(key) && event.GetInt(key) != side.GetInt(key)) return false;
	}
	return true;
}

struct Line {
	View time, channel, message;
	char level = 0;

	bool Parse(View s)
	{
		// [hh:mm:ss.mmm] L channel[#thread]: message
		if (s.size() < 20 || s[0] != '[' || s[3] != ':' || s[6] != ':' || s[9] != '.' ||
			s.substr(13, 2) != "] " || s[16] != ' ') return false;
		const auto end = s.find(": ", 17);
		if (end == View::npos || end > 64) return false;
		time = s.substr(1, 12);
		level = s[15];
		channel = s.substr(17, end - 17);
		channel = channel.substr(0, channel.find('#'));
		message = s.substr(end + 2);
		return true;
	}
};

void SetSession(Json &context, View message)
{
	const auto id = After(message, " id=");
	if (Token(id) != context.GetString("match_ms") && (Token(id) != "0" || !Starts(message, "session failure ")))
		context = Json::MakeObject();
	SetMatch(context, id);
	Number(context, "local_seat", After(message, " local="), 7);
	Number(context, "host_seat", After(message, " host="), 7);
	Number(context, "generation", After(message, " generation="));
	for (const auto key : {"mode", "version", "build"}) {
		const auto value = Token(After(message, std::string(" ") + key + "="));
		if (!value.empty()) context.Set(key, Json::MakeString(value));
	}
}

void DescribeStop(Json &e, View message)
{
	Number(e, "local_tick", After(message, "stopped at tick "));
	Number(e, "checked", After(message, " after "));
	Number(e, "origin_seat", After(message, "origin seat "), 7);
	Number(e, "sender_seat", After(message, "sender seat "), 7);
	Number(e, "tick", After(message, "original tick "));
	const auto reason = After(message, ", reason ");
	e.Set("reason", Json::MakeString(Text(reason.empty() ? After(message, "checked states: ") : reason)));
	if (!e.Get("tick")) Number(e, "tick", After(message, "state mismatch on tick "));
}

std::string KindLabel(const std::string &kind)
{
	if (kind == "turns") return Tr("Coordinated turns stopped");
	if (kind == "desync") return Tr("Game state mismatch");
	if (kind == "isolated") return Tr("Individual desync after defeat");
	if (kind == "lag") return Tr("Player removed for falling behind");
	if (kind == "exception") return Tr("Exception recorded");
	if (kind == "hang") return Tr("Main thread stalled");
	return Tr("Previous session ended unexpectedly");
}
}

void ReportDiagnosis::Add(const std::string &name, const std::string &clean, unsigned long long modified)
{
	if (name == "rejoin\\turns.txt") {
		cancellation_ = Cancellation(clean);
		return;
	}
	if (!Starts(name, "logs\\")) return;
	sessions_.emplace_back();
	auto &session = sessions_.back();
	session.modified = modified;
	auto &stats = session.stats;
	auto &events = session.incidents;
	std::string path = name;
	std::replace(path.begin(), path.end(), '\\', '/');
	stats.Set("source", Json::MakeString(path));
	Json context = Json::MakeObject();
	std::string date;
	unsigned line = 0, errors = 0, warnings = 0;
	View rest(clean);
	while (!rest.empty()) {
		++line;
		const size_t end = rest.find('\n');
		auto row = rest.substr(0, end);
		rest = end == View::npos ? View{} : rest.substr(end + 1);
		if (!row.empty() && row.back() == '\r') row.remove_suffix(1);
		Line l;
		if (!l.Parse(row)) continue;
		const auto m = l.message;
		if (l.level == 'W') ++warnings;
		if (l.level == 'E' || l.level == 'F') {
			if (!errors++) {
				stats.Set("first_error_line", Json::MakeNumber(line));
				stats.Set("first_error_channel", Json::MakeString(Text(l.channel)));
			}
		}
		if (l.channel == "session" && Starts(m, "started ")) {
			date = Token(After(m, "started "));
			stats.Set("started", Json::MakeString(Text(m.substr(8), 36)));
		}
		if (l.channel == "clock" && Starts(m, "date is now ")) date = Token(After(m, "date is now "));
		if (l.channel == "session" && Starts(m, "Imperivm Liga Steam "))
			stats.Set("version", Json::MakeString(Token(After(m, "Imperivm Liga Steam "))));
		if (l.channel == "boot" && Starts(m, "mod build ")) stats.Set("build", Json::MakeString(Token(After(m, "mod build "))));
		if (l.channel == "session" && Starts(m, "ended cleanly after ")) stats.Set("clean_exit", Json::MakeBool(true));
		if (l.channel == "session" && Starts(m, "the previous session DID NOT END CLEANLY")) {
			stats.Set("previous_unclean", Json::MakeBool(true));
			continue;
		}
		if (l.channel == "match" && Starts(m, "session end id=")) {
			context = Json::MakeObject();
			continue;
		}
		const bool marker = l.channel == "match" && Starts(m, "session failure id=");
		if (l.channel == "match" && (Starts(m, "session start id=") || Starts(m, "session bound id=") || marker)) {
			SetSession(context, m);
			if (!marker) continue;
		}

		const bool stop = l.channel == "net" && l.level == 'E' && Starts(m, "coordinated turns stopped at tick ");
		const bool native = l.channel == "match" && l.level == 'E' && Starts(m, "DESYNC at tick ");
		const bool isolated = l.channel == "net" && Starts(m, "coordinated turns: local desync after defeat on tick ");
		const bool peer = l.channel == "match" && l.level == 'E' && Starts(m, "DESYNC: first difference with ") &&
			m.rfind(" at tick ") != View::npos;
		std::string kind;
		if (marker) {
			kind = Token(After(m, " kind="));
			if (kind != "turns" && kind != "desync" && kind != "isolated" && kind != "lag") continue;
		}
		else if (stop) kind = "turns";
		else if (native || peer) kind = "desync";
		else if (isolated) kind = "isolated";
		else if (l.channel == "crash" && l.level == 'F' && m.size() >= 26 && Starts(m, "CRASH ") && m.substr(14, 4) == " at ") kind = "exception";
		else if (l.channel == "crash" && l.level == 'E' && Starts(m, "HANG: ")) kind = "hang";
		else continue;

		// A fatal exception can repeat for every access within one instruction.
		if (kind == "exception" && !events.empty() && events.back().GetString("kind") == kind &&
			events.back().GetString("match_ms") == context.GetString("match_ms") &&
			Starts(events.back().GetString("reason"), m.substr(0, 26))) {
			auto &e = events.back();
			e.Set("occurrences", Json::MakeNumber(e.GetInt("occurrences", 1) + 1));
			e.Set("last_line", Json::MakeNumber(line));
			continue;
		}
		// Some peers only see the first differing snapshot, without a local DESYNC.
		if (peer) {
			const auto diff = m.substr(m.rfind(" at tick ") + 9);
			Json first;
			Number(first, "tick", diff);
			if (!first.Get("tick")) continue;
			const bool attach = !events.empty() && events.back().GetString("kind") == kind &&
				events.back().GetString("match_ms") == context.GetString("match_ms") &&
				line - events.back().GetInt("line") < 2048;
			if (!attach) {
				if (events.size() == 12) events.erase(events.begin());
				events.push_back(context);
				Json &remote = events.back();
				remote.Set("kind", Json::MakeString(kind));
				remote.Set("source", Json::MakeString(path));
				remote.Set("line", Json::MakeNumber(line));
				remote.Set("time", Json::MakeString((date.empty() ? "" : date + " ") + Text(l.time)));
				remote.Set("peer_only", Json::MakeBool(true));
			}
			auto &last = events.back();
			if (first.GetInt64("tick") < last.GetInt64("first_difference_tick", 0x100000000ll)) {
				last.Set("first_difference_tick", *first.Get("tick"));
				last.Set("difference_line", Json::MakeNumber(line));
				last.Set("difference", Json::MakeString(Text(After(diff, ": "))));
			}
			continue;
		}
		// The logger may flush its context buffer between the marker and the detailed error.
		const bool detail = (stop || native || isolated) && !events.empty() && events.back().GetString("kind") == kind &&
			events.back().Get("marker_line") && !events.back().Get("reason") &&
			events.back().GetString("match_ms") == context.GetString("match_ms") && line - events.back().GetInt("marker_line") < 2048;
		if (!detail) {
			if (events.size() == 12) events.erase(events.begin());
			events.push_back(context);
		}
		Json &e = events.back();
		e.Set("kind", Json::MakeString(kind));
		e.Set("source", Json::MakeString(path));
		e.Set("line", Json::MakeNumber(line));
		e.Set("time", Json::MakeString((date.empty() ? "" : date + " ") + Text(l.time)));
		for (const auto key : {"version", "build"}) if (!e.Get(key) && stats.Get(key)) e.Set(key, *stats.Get(key));
		if (marker) {
			e.Set("marker_line", Json::MakeNumber(line));
			Number(e, "tick", After(m, " tick="));
		}
		else if (stop) DescribeStop(e, m);
		else if (native || isolated) {
			Number(e, "tick", After(m, native ? "at tick " : "on tick "));
			if (isolated) Number(e, "local_seat", After(m, ", seat "), 7);
			e.Set("reason", Json::MakeString(Text(m.substr(0, m.find(". Fingerprints then:")))));
		}
		else e.Set("reason", Json::MakeString(Text(m)));
	}
	stats.Set("errors", Json::MakeNumber(errors));
	stats.Set("warnings", Json::MakeNumber(warnings));
}

Json ReportDiagnosis::Index() const
{
	Json root = Json::MakeObject(), runs = Json::MakeArray(), incidents = Json::MakeArray();
	root.Set("schema", Json::MakeNumber(1));
	std::vector<const Session *> order;
	for (const auto &s : sessions_) order.push_back(&s);
	// ZIP tools may give every file the extraction time, including a much older .crashed.log.
	std::stable_sort(order.begin(), order.end(), [](const Session *a, const Session *b) {
		if (a->modified != b->modified) return a->modified > b->modified;
		return a->stats.GetString("started") > b->stats.GetString("started");
	});
	for (const auto *s : order) {
		runs.arr.push_back(s->stats);
		for (auto it = s->incidents.rbegin(); it != s->incidents.rend(); ++it) incidents.arr.push_back(*it);
		if (Starts(s->stats.GetString("source"), "logs/imperivm-mod.crashed.") && !s->stats.GetBool("clean_exit")) {
			Json unclean = Json::MakeObject();
			unclean.Set("kind", Json::MakeString("unclean"));
			unclean.Set("source", *s->stats.Get("source"));
			if (s->stats.Get("started")) unclean.Set("session_start", *s->stats.Get("started"));
			incidents.arr.push_back(unclean);
		}
	}
	Json *match = nullptr;
	for (auto &e : incidents.arr) {
		if (!SameCancellation(e, cancellation_)) continue;
		if (match) {
			match = nullptr;
			break;
		}
		match = &e;
	}
	if (match) {
		// turns.txt records the owner at cancellation, which can change after the start marker.
		for (const auto &value : cancellation_.obj) {
			if (value.first == "host_seat" || !match->Get(value.first)) match->Set(value.first, value.second);
		}
		match->Set("confirmation", Json::MakeString("rejoin/turns.txt"));
	}
	else if (cancellation_.Get("match_ms") && cancellation_.Get("tick")) {
		// Keep a cancellation whose log has rotated away separate from the dated incidents.
		auto &separate = root.Set("unlinked_cancellation", cancellation_);
		separate.Set("kind", Json::MakeString("turns"));
		separate.Set("source", Json::MakeString("rejoin/turns.txt"));
	}
	root.Set("incidents", incidents);
	root.Set("sessions", runs);
	return root;
}

std::string ReportDiagnosis::Summary(const Json &index)
{
	std::string out = Tr("Incident summary") + "\r\n";
	out += Tr("The newest records appear first. Older files may describe a different match.") + "\r\n";
	out += Tr("Compare the match ID and original turn across reports. The reporting player may not have caused the problem.") + "\r\n";
	out += Tr("Players are numbered from 1. Technical seat numbers start at 0.") + "\r\n";
	const auto &events = index.Get("incidents")->arr;
	if (events.empty()) out += "\r\n" + Tr("No specific incident was identified in the available logs.") + "\r\n";
	auto field = [&](const std::string &name, const std::string &value) {
		if (!value.empty()) out += "  " + name + "    " + value + "\r\n";
	};
	for (const auto &e : events) {
		out += "\r\n" + KindLabel(e.GetString("kind")) + "    " + e.GetString("time", e.GetString("session_start")) + "\r\n";
		field(Tr("Match ID"), e.GetString("match_ms"));
		if (e.Get("generation")) field(Tr("Reload number"), e.GetIdText("generation"));
		if (e.Get("version")) field(Tr("Mod version"), e.GetString("version") + "  " + e.GetString("build"));
		field(Tr("Original turn"), e.GetIdText("tick"));
		field(Tr("Local turn"), e.GetIdText("local_tick"));
		const auto player = [&](const char *key) { return e.Get(key) ? std::to_string(1 + e.GetInt(key)) : std::string(); };
		field(Tr("Local player number"), player("local_seat"));
		field(Tr("Reported by player"), player("origin_seat"));
		field(Tr("Relayed by player"), player("sender_seat"));
		field(Tr("First different turn"), e.GetIdText("first_difference_tick"));
		field(Tr("Recorded details"), e.GetString("reason"));
		if (e.Get("occurrences")) field(Tr("Occurrences"), e.GetIdText("occurrences"));
		field(Tr("Differences"), e.GetString("difference"));
		field(Tr("Evidence"), e.GetString("source") + (e.Get("line") ? "  " + TrFmt("line %s", {e.GetIdText("line")}) : ""));
	}
	if (const auto *other = index.Get("unlinked_cancellation")) {
		out += "\r\n" + Tr("Separate cancellation with no matching log") + "    rejoin/turns.txt\r\n";
		field(Tr("Match ID"), other->GetString("match_ms"));
		field(Tr("Original turn"), other->GetIdText("tick"));
		field(Tr("Recorded details"), other->GetString("reason"));
	}
	out += "\r\n" + Tr("Log overview") + "\r\n";
	for (const auto &run : index.Get("sessions")->arr) {
		out += run.GetString("source") + "  " + run.GetString("started") + "  " + run.GetString("version") + "\r\n";
		out += "  " + TrFmt("Errors %s, warnings %s", {run.GetIdText("errors"), run.GetIdText("warnings")}) + "\r\n";
		if (run.Get("first_error_line")) field(Tr("First logged error"), run.GetString("first_error_channel") + "  " +
			TrFmt("line %s", {run.GetIdText("first_error_line")}));
	}
	return out;
}
