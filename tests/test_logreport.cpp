// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 THIONG
// Part of Imperivm Liga Steam. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#include "check.h"

#include <algorithm>
#include <string>

#include "core/logreport.h"
#include "core/reportdiag.h"

namespace {

std::string UserName()
{
	char user[256] = {};
	DWORD size = sizeof(user);
	GetUserNameA(user, &size);
	return user;
}

bool Listed(const ReportResult &r, const std::string &name)
{
	return std::any_of(r.files.begin(), r.files.end(), [&](const ReportFile &f) { return f.name == name; });
}

bool Extract(const std::string &zip, const std::string &dest)
{
	char system32[MAX_PATH];
	GetSystemDirectoryA(system32, MAX_PATH);
	CreateDirectoryA(dest.c_str(), nullptr);
	const std::string command = "\"\"" + std::string(system32) + "\\tar.exe\" -x -f \"" + zip + "\" -C \"" + dest + "\"\"";
	return std::system(command.c_str()) == 0;
}

bool Has(const std::string &text, const std::string &part)
{
	return text.find(part) != std::string::npos;
}

void Report(const std::string &dir)
{
	const std::string game = dir + "\\report";
	test::RemoveTree(game);
	const LogPaths p = MakeLogPaths(game);
	const std::string user = UserName();

	test::WriteFile(p.current, "[10:00:00.000] I steam: online ready as Thiong (76561198012345678), from 83.45.12.9, in C:\\Users\\" + user + "\\x\r\n");
	test::WriteFile(p.crashed, "[09:00:00.000] I match: Maria dropped, 76561198000000001 at 5.6.7.8\r\n");
	test::WriteFile(p.previousCrash, "[08:00:00.000] W crash: C++ exception thrown in a.dll\r\n");
	test::WriteFile(p.Numbered(1), "[08:00:00.000] I lobby: Rafa joined, again 76561198012345678\r\n");
	test::WriteFile(p.Numbered(3), "too old\r\n");
	test::WriteFile(game + "\\imperivm-mod.ini", "[Debug]\r\nLogFiles=0\r\n[Online]\r\nName=Maria\r\nApiKey=secret-value\r\n[League]\r\nToken=private-token\r\n");
	test::WriteFile(game + "\\Profiles\\Rafa\\profile.xml", "<p/>");
	test::WriteFile(p.logsDir + "\\Maria-12.00.00-5.6.7.8\\vx.log", "crash of Maria at 5.6.7.8\r\nLast savegame loaded: Profiles/Rafa/x.snr\r\n");
	test::WriteFile(p.logsDir + "\\Thiong-01.00.00\\desync.txt", "desync of Thiong\r\n");
	test::WriteFile(p.logsDir + "\\comp_out.txt", "Now compiling 'a.vs'\r\n");
	test::WriteFile(p.modDir + "\\rejoin\\turns.txt", "Origin: seat 5 (player 6, Steam 76561198000000001)\r\nOriginal tick: 1616\r\nReason: turn timeout\r\nSender: seat 2\r\n");
	test::WriteFile(p.modDir + "\\rejoin\\desync.txt", "earlier comparison");
	test::SetFileTimeValue(p.modDir + "\\rejoin\\desync.txt", 132000000000000000ull);
	test::SetFileTimeValue(p.modDir + "\\rejoin\\turns.txt", 132000000000000000ull);
	for (const char *trace : {"host.txt", "return.txt", "return-before.txt", "moves.txt"}) test::WriteFile(p.modDir + "\\rejoin\\" + trace, "trace");
	test::WriteFile(p.modDir + "\\rejoin\\personal.txt", "private");
	test::WriteFile(p.modDir + "\\rejoin\\threads.txt", "threads of Thiong\r\n");
	test::WriteFile(p.modDir + "\\rejoin\\objects-host.bin", "binary");

	ReportInput input;
	input.currentLog = p.current;
	input.info = "Mod version: 0.0.1\r\nWindows: test\r\n";
	input.ownName = "Thiong";
	input.otherNames = {"Maria"};
	const ReportResult r = ReportCreate(p, input);
	CHECK(r.ok);
	CHECK(r.error.empty());
	CHECK(Listed(r, "logs\\imperivm-mod.log"));
	CHECK(Listed(r, "logs\\imperivm-mod.crashed.log"));
	CHECK(Listed(r, "logs\\imperivm-mod.crashed.1.log"));
	CHECK(Listed(r, "logs\\imperivm-mod.1.log"));
	CHECK(!Listed(r, "logs\\imperivm-mod.3.log"));
	CHECK(Listed(r, "settings\\imperivm-mod.ini"));
	CHECK(Listed(r, "game\\vx.log"));
	CHECK(Listed(r, "game\\desync.txt"));
	CHECK(Listed(r, "game\\comp_out.txt"));
	CHECK(Listed(r, "rejoin\\threads.txt"));
	CHECK(Listed(r, "rejoin\\turns.txt"));
	CHECK(Listed(r, "rejoin\\desync.txt"));
	CHECK(!Listed(r, "rejoin\\personal.txt"));
	CHECK(std::any_of(r.files.begin(), r.files.end(), [](const ReportFile &f) {
		return f.name == "rejoin\\turns.txt" && f.modified == 132000000000000000ull;
	}));
	CHECK(!Listed(r, "rejoin\\objects-host.bin"));
	CHECK(r.path.compare(0, ReportFolder(p).size() + 1, ReportFolder(p) + "\\") == 0);
	CHECK(test::Exists(r.path));
	CHECK(r.zipped);
	if (!r.zipped) return;
	CHECK(r.path.size() > 4 && r.path.compare(r.path.size() - 4, 4, ".zip") == 0);
	CHECK(!test::Exists(r.path.substr(0, r.path.size() - 4)));

	const std::string out = dir + "\\extracted";
	test::RemoveTree(out);
	CHECK(Extract(r.path, out));
	const std::string log = test::ReadFile(out + "\\logs\\imperivm-mod.log");
	CHECK(Has(log, "online ready as <you> (<steamid1>), from <ip1>, in C:\\Users\\<user>\\x"));
	CHECK(!Has(log, "Thiong"));
	CHECK(!Has(log, "76561198012345678"));
	CHECK(!Has(log, "83.45.12.9"));
	const std::string crashed = test::ReadFile(out + "\\logs\\imperivm-mod.crashed.log");
	CHECK(Has(crashed, "<player1> dropped, <steamid2> at <ip2>"));
	const std::string older = test::ReadFile(out + "\\logs\\imperivm-mod.1.log");
	CHECK(Has(older, "<profile1> joined, again <steamid1>"));
	CHECK(Has(test::ReadFile(out + "\\settings\\imperivm-mod.ini"), "Name=<player1>"));
	CHECK(Has(test::ReadFile(out + "\\settings\\imperivm-mod.ini"), "ApiKey=<hidden>"));
	CHECK(!Has(test::ReadFile(out + "\\settings\\imperivm-mod.ini"), "secret-value"));
	CHECK(!Has(test::ReadFile(out + "\\settings\\imperivm-mod.ini"), "private-token"));
	CHECK(Has(test::ReadFile(out + "\\game\\vx.log"), "crash of <player1> at <ip2>"));
	CHECK(Has(test::ReadFile(out + "\\game\\vx.log"), "Profiles/<profile1>/x.snr"));
	CHECK(Has(test::ReadFile(out + "\\game\\desync.txt"), "desync of <you>"));
	CHECK(Has(test::ReadFile(out + "\\game\\comp_out.txt"), "Now compiling 'a.vs'"));
	CHECK(Has(test::ReadFile(out + "\\rejoin\\threads.txt"), "threads of <you>"));
	const std::string turns = test::ReadFile(out + "\\rejoin\\turns.txt");
	CHECK(Has(turns, "Origin: seat 5 (player 6, Steam <steamid2>)"));
	CHECK(Has(turns, "Original tick: 1616\r\nReason: turn timeout\r\nSender: seat 2"));
	CHECK(!Has(turns, "76561198000000001"));
	const std::string info = test::ReadFile(out + "\\report-info.txt");
	CHECK(Has(info, "Mod version: 0.0.1"));
	CHECK(Has(info, "Privacy"));
	CHECK(Has(info, "logs\\imperivm-mod.log"));
	CHECK(Has(info, "current session, modified "));
	CHECK(Has(info, "last unclean session, modified "));
	CHECK(Has(info, "previous session, modified "));
	CHECK(Has(info, "last cancellation, modified "));
	CHECK(Has(info, "was not sent anywhere"));
	Json index;
	const auto diagnosis = test::ReadFile(out + "\\diagnosis.json");
	CHECK(Json::Parse(diagnosis, index));
	CHECK_EQ(index.GetInt("schema"), 1);
	CHECK(!Has(diagnosis, "7656119800") && !Has(diagnosis, "Maria") && !Has(diagnosis, "private-token"));
	CHECK(!test::ReadFile(out + "\\00-summary.txt").empty());
	test::RemoveTree(out);
}

void Pruning(const std::string &dir)
{
	const std::string game = dir + "\\prune";
	test::RemoveTree(game);
	const LogPaths p = MakeLogPaths(game);
	for (int day = 1; day <= 7; day++) test::WriteFile(ReportFolder(p) + "\\imperivm-report-2020010" + std::to_string(day) + "-000000.zip", "old");
	test::WriteFile(ReportFolder(p) + "\\notes.txt", "mine");

	ReportInput input;
	input.currentLog = p.current;
	const ReportResult r = ReportCreate(p, input);
	CHECK(r.ok);
	CHECK(test::Exists(r.path));
	CHECK(test::Exists(ReportFolder(p) + "\\notes.txt"));
	int kept = 0;
	WIN32_FIND_DATAA fd;
	HANDLE h = FindFirstFileA((ReportFolder(p) + "\\imperivm-report-*").c_str(), &fd);
	if (h != INVALID_HANDLE_VALUE) {
		do kept++;
		while (FindNextFileA(h, &fd));
		FindClose(h);
	}
	CHECK_EQ(kept, kReportsKept);
	CHECK(!test::Exists(ReportFolder(p) + "\\imperivm-report-20200101-000000.zip"));
	CHECK(!test::Exists(ReportFolder(p) + "\\imperivm-report-20200103-000000.zip"));
	CHECK(test::Exists(ReportFolder(p) + "\\imperivm-report-20200107-000000.zip"));
	CHECK(test::Exists(ReportFolder(p) + "\\imperivm-report-20200104-000000.zip"));
}

void Collisions(const std::string &dir)
{
	const LogPaths p = MakeLogPaths(dir + "\\collisions");
	const std::string prefix = ReportFolder(p) + "\\imperivm-report-";
	test::WriteFile(prefix + "00000000-000000\\notes.txt", "keep");
	test::WriteFile(prefix + "00000000-000000-mine.zip", "personal");
	test::WriteFile(prefix + "20191231-235959.zip", "old");
	for (int i = 1; i < 5; ++i) test::WriteFile(prefix + "20191231-235959-00" + std::to_string(i) + ".zip", "old");
	ReportInput input;
	input.info = "First";
	const auto a = ReportCreate(p, input);
	CHECK(a.zipped);
	CHECK(!test::Exists(prefix + "20191231-235959.zip"));
	CHECK(test::Exists(prefix + "20191231-235959-001.zip"));
	const std::string first = test::ReadFile(a.path);
	input.info = "Second";
	const auto b = ReportCreate(p, input);
	CHECK(b.zipped);
	CHECK(b.path != a.path);
	CHECK(!first.empty() && test::ReadFile(a.path) == first);
	CHECK(!test::Exists(prefix + "20191231-235959-001.zip"));
	CHECK(test::ReadFile(prefix + "00000000-000000\\notes.txt") == "keep");
	CHECK(test::ReadFile(prefix + "00000000-000000-mine.zip") == "personal");
}

void BlockedFolder(const std::string &dir)
{
	const LogPaths p = MakeLogPaths(dir + "\\blocked");
	test::WriteFile(ReportFolder(p), "keep");
	const auto r = ReportCreate(p, {});
	CHECK(!r.ok && !r.error.empty());
	CHECK(test::ReadFile(ReportFolder(p)) == "keep");
}

void Diagnose()
{
	const std::string before = "[23:59:55.145] I session: started 2026-12-23 23:59:55 (UTC+01:00)\r\n"
		"[23:59:56.000] I match: session start id=1734567890123 local=0 host=0 mode=normal turns=1 version=1.3.0 build=0123456789ab\r\n"
		"[23:59:57.000] I match: session bound id=1734567890123 local=0 host=0 generation=1\r\n"
		"[00:00:00.000] I clock: date is now 2026-12-24\r\n";
	const std::string stop = "[00:47:27.551] E net: coordinated turns stopped at tick 19122 after 19101 checked states: "
		"origin seat 2 (player 3, Steam <steamid11>), original tick 19121, sender seat 2 (player 3, Steam <steamid11>), reason turn timeout\r\n";
	const std::string side = "Match start (ms): 1734567890123\r\nOrigin: seat 2\r\nOriginal tick: 19121\r\nReason: turn timeout\r\n"
		"Sender: seat 2\r\nLocal: seat 0\r\nLocal tick: 19122\r\nChecked states: 19101\r\nHost seat: 1\r\nReload generation: 1\r\n";
	ReportDiagnosis reports;
	reports.Add("logs\\imperivm-mod.log", "[01:00:00.000] W match: desync risk: a shared timer\n"
		"[01:00:00.005] I ui: notice DESYNC at tick 44\n[01:00:00.020] W crash: C++ exception thrown in test\n", 9);
	CHECK(reports.Index().Get("incidents")->arr.empty());
	reports.Add("logs\\imperivm-mod.crashed.log", "[12:45:00.000] I session: started 2026-12-17 12:45:00 (UTC+01:00)\n"
		"[12:45:01.000] F crash#384: CRASH c0000005 at 01234567 (game.dll+1234)\n"
		"[12:45:01.000] F crash#384: CRASH registers: values\n[12:45:01.000] F crash#384: CRASH stack: values\n"
		"[12:45:02.000] F crash#384: CRASH c0000005 at 01234567 (game.dll+1234)\n[12:45:02.000] F crash: CRASH \n", 7);
	reports.Add("logs\\imperivm-mod.1.log", before +
		"[00:47:27.550] E match: session failure id=1734567890123 local=0 tick=19121 kind=turns generation=1\n" + stop, 7);
	reports.Add("rejoin\\turns.txt", side, 7);
	const auto index = reports.Index();
	const auto &events = index.Get("incidents")->arr;
	CHECK_EQ(events.size(), 3u);
	if (events.size() != 3) return;
	const auto &first = events[0];
	CHECK_EQ(first.GetString("kind"), "turns");
	CHECK_EQ(first.GetString("match_ms"), "1734567890123");
	CHECK_EQ(first.GetString("time"), "2026-12-24 00:47:27.551");
	CHECK_EQ(first.GetString("build"), "0123456789ab");
	CHECK_EQ(first.GetInt("line"), 6);
	CHECK_EQ(first.GetInt("tick"), 19121);
	CHECK_EQ(first.GetInt("local_tick"), 19122);
	CHECK_EQ(first.GetInt("origin_seat"), 2);
	CHECK_EQ(first.GetInt("sender_seat"), 2);
	CHECK_EQ(first.GetInt("host_seat"), 1);
	CHECK_EQ(first.GetString("confirmation"), "rejoin/turns.txt");
	CHECK_EQ(events[1].GetInt("occurrences"), 2);
	CHECK_EQ(events[2].GetString("kind"), "unclean");
	CHECK(!Has(ReportDiagnosis::Summary(index), "steamid"));
	ReportDiagnosis legacy;
	legacy.Add("logs\\imperivm-mod.log", stop, 1);
	legacy.Add("rejoin\\turns.txt", side, 2);
	CHECK_EQ(legacy.Index().Get("incidents")->arr.at(0).GetString("match_ms"), "1734567890123");
	legacy.Add("rejoin\\turns.txt", "Match start (ms): 1111\nOriginal tick: 9\nReason: turn timeout\n", 4);
	const auto stale = legacy.Index();
	CHECK(!stale.Get("incidents")->arr.at(0).Get("match_ms"));
	CHECK_EQ(stale.Get("unlinked_cancellation")->GetString("match_ms"), "1111");
	ReportDiagnosis native;
	native.Add("logs\\imperivm-mod.log", before + "[00:00:10.000] E match: DESYNC at tick 60: my fingerprint 00000001\n"
		"[00:00:10.005] E match: DESYNC: first difference with <player1> at tick 58: slots\n"
		"[00:00:10.006] E match: DESYNC: first difference with <player2> at tick 56: threads\n"
		"[00:00:20.000] I match: session end id=1734567890123\n[00:00:22.000] E crash#2: HANG: wait\n", 1);
	const auto detected = native.Index();
	CHECK(!detected.Get("incidents")->arr.at(0).Get("match_ms"));
	CHECK_EQ(detected.Get("incidents")->arr.at(1).GetInt("first_difference_tick"), 56);
	CHECK_EQ(detected.Get("incidents")->arr.at(1).GetString("difference"), "threads");
	ReportDiagnosis remote;
	remote.Add("logs\\imperivm-mod.log", before + "[00:01:00.000] E match: DESYNC: first difference with <player1> at tick 58: slots\n", 1);
	CHECK(remote.Index().Get("incidents")->arr.at(0).GetBool("peer_only"));
}

void NothingToReport(const std::string &dir)
{
	const std::string game = dir + "\\empty";
	test::RemoveTree(game);
	const LogPaths p = MakeLogPaths(game);
	ReportInput input;
	input.info = "Mod version: 0.0.1";
	const ReportResult r = ReportCreate(p, input);
	CHECK(r.ok);
	CHECK(test::Exists(r.path));
	CHECK_EQ(r.files.size(), static_cast<size_t>(2));
	CHECK(Listed(r, "00-summary.txt"));
	CHECK(Listed(r, "diagnosis.json"));
}

}

int main()
{
	const std::string dir = test::TempDir("logreport");
	Report(dir);
	Pruning(dir);
	Collisions(dir);
	BlockedFolder(dir);
	Diagnose();
	NothingToReport(dir);
	test::RemoveTree(dir);
	return test::Summary("logreport");
}
