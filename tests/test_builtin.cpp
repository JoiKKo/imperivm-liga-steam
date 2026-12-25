// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 THIONG
// Part of Imperivm Liga Steam. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#include "check.h"

#include <string>
#include <vector>

#include "hooks/builtin_data.h"
#include "hooks/gamestate.h"
#include "mods/patchxml.h"
#include "mods/savelib.h"

namespace {

void AppliesAnywhere()
{
	int count = 0;
	const BuiltinText *texts = BuiltinPatchTexts(count);
	CHECK(count >= 3);
	int anywhere = 0;
	for (int i = 0; i < count; i++) {
		if (texts[i].gameFileSha256) continue;
		anywhere++;
		// The XML patches are tried on the files they change, below.
		const std::string path = texts[i].path;
		if (path.size() > 4 && path.compare(path.size() - 4, 4, ".xml") == 0) continue;
		std::string data;
		std::vector<std::string> errors;
		CHECK(PatchIniText(data, texts[i].text, errors));
		CHECK(errors.empty());
		std::string again = data;
		errors.clear();
		PatchIniText(again, texts[i].text, errors);
		CHECK(errors.empty());
		CHECK_EQ(again, data);
	}
	CHECK(anywhere >= 2);
}

const BuiltinText *Find(const char *path)
{
	int count = 0;
	const BuiltinText *texts = BuiltinPatchTexts(count);
	for (int i = 0; i < count; i++) {
		if (std::string(texts[i].path) == path) return &texts[i];
	}
	return nullptr;
}

void AwardsWarriorTalesToASurvivingAlly()
{
	const BuiltinText *fix = Find("data/subai/military_ondie.vs");
	CHECK(fix && fix->gameFileSha256);
	if (!fix || !fix->gameFileSha256) return;
	CHECK_EQ(std::string(fix->gameFileSha256), "0e9c43683a81481b063d5f6ad9bff6767ba5727c39775122516659096f8f29de");
	const std::string before = "if (.IsEnemy(u)) continue;\nif (u.AsHero().IsValid())continue;\n";
	const std::string after = "u.SetLevel(u.inherentlevel + exp);\nbreak;\n";
	std::string data = before + "if (.race==Gaul) continue;\n" + after;
	std::vector<std::string> errors;
	CHECK(PatchScriptText(data, fix->text, errors));
	CHECK(errors.empty());
	CHECK_EQ(data, before + "\tif (u == this || !u.IsAlive()) continue;\n" + after);
}

void AddsThePingNotifications()
{
	const BuiltinText *fix = Find("data/vxnotifications.xml");
	CHECK(fix != nullptr);
	if (!fix) return;
	CHECK(fix->gameFileSha256 == nullptr);
	std::string data = "<notifications>\r\n<notification\r\n\t\t\tid=\"location message\"\r\n\t\t\tcategory  = \"none\"\r\n\t\t\t/>\r\n</notifications>\r\n";
	std::vector<std::string> errors;
	CHECK(PatchXmlText(data, fix->text, errors));
	CHECK(errors.empty());
	CHECK(data.find("id=\"location message\"") != std::string::npos);
	for (const char *id : {"mod ping attack", "mod ping danger"}) CHECK(data.find(std::string("id=\"") + id + "\"") != std::string::npos);
	CHECK(data.find("UI/Icons/Notifications/battle.rle") != std::string::npos);
	CHECK(data.find("UI/Icons/Notifications/flag_red.rle") != std::string::npos);
}

void FixesOnlyTheGameGaulTactic()
{
	const BuiltinText *fix = Find("data/ai/ts_gaultactic.vs");
	CHECK(fix != nullptr);
	if (!fix) return;
	CHECK(fix->gameFileSha256 != nullptr);
	if (!fix->gameFileSha256) return;
	const std::string sha = fix->gameFileSha256;
	CHECK_EQ(sha.size(), static_cast<size_t>(64));
	CHECK(sha.find_first_not_of("0123456789abcdef") == std::string::npos);
	std::string data = "\tbool bHorseshoe = false;\r\n\tint nIncPop = 0;\r\n\twhile(!bHorseshoe || olDruids.count<nDruids || nIncPop<2)\r\n\t{\r\n";
	std::vector<std::string> errors;
	CHECK(PatchScriptText(data, fix->text, errors));
	CHECK(errors.empty());
	CHECK_EQ(data, std::string("\tbool bHorseshoe = false;\r\n\tint nIncPop = 0;\r\n\twhile(!bHorseshoe || nIncPop<2)\r\n\t{\r\n"));
}

void HeroWaitsInsideForItsOwnArmy()
{
	CHECK(Find("data/subai/unit_teleport.vs") == nullptr);
	CHECK(Find("data/subai/teleport_force_exit.vs") == nullptr);
	const BuiltinText *fix = Find("data/subai/hero_teleport.vs");
	CHECK(fix && fix->gameFileSha256);
	if (!fix || !fix->gameFileSha256) return;
	CHECK_EQ(std::string(fix->gameFileSha256), "824a22ae4b47eb123d96eacd287dd78c36a412b4d0c03a8086f5c64fa7f5b61a");
	CHECK(ReplayCopyRank(true, true, false, false) > ReplayCopyRank(true, false, true, true));
	CHECK(ReplayCopyRank(true, true, false, false) > ReplayCopyRank(false, false, true, true));
	CHECK(ReplayCopyRank(false, false, true, false) > ReplayCopyRank(false, false, false, true));
	CHECK(ReplayCopyRank(true, true, true, true) > ReplayCopyRank(true, true, true, false));
	CHECK(RecordedCaveRules(0, false) == CaveRules::ArmyFirst);
	CHECK(RecordedCaveRules(0, true) == CaveRules::HeroFirst);
	CHECK(RecordedCaveRules(1, true) == CaveRules::ArmyFirst);
	CHECK(RecordedCaveRules(2, false) == CaveRules::HeroFirst);
	CHECK(RecordedCaveRules(3, false) == CaveRules::Direct);
	CHECK(RecordedCaveRules(3, true) == CaveRules::Direct);

	const std::string approach = "while(!.GotoEnter(pt, 0, 1000, false, 2500));\r\n";
	const std::string solo = "// solo\r\n" + approach + "ptGoto.SetLen(len);\r\nptGoto.Rot(angle);\r\n";
	std::string data = "Hero this;\r\nptGoto.SetLen(len);\r\n.FormSetupAndMoveTo(pt, 100, 0, false);\r\nwhile (.HasPath)\r\n{\r\n"
		"if (.FormPathLeft  < .FormRadius  + 150)\r\nbreak;\r\nif (.DistTo(tel) < .FormRadius)\r\nbreak;\r\n.FormKeepMoving (500);\r\n}\r\n"
		".army().SetCommand(\"enter\", tel); //the army enters\r\n" + approach +
		"tel.settlement.AddUnit(this);\r\nbReady = true;\r\nfor (i = 0; i < .army().count; i += 1)\r\n{\r\n//if (.army()[i].command == \"enter\")\r\n"
		"if (!.army()[i].AsUnit.InHolder)\r\n{\r\nbReady = false;\r\n.army().SetCommand(\"enter\", tel);\r\nbreak;\r\n}\r\n"
		"}\r\nSleep(500);\r\ntel.destination.settlement.AddUnit(this);\r\n"
		"for(i = 0; i < .army().count; i += 1)\r\ntel.destination.settlement.AddUnit(.army()[i].AsUnit);\r\n" + solo;
	std::vector<std::string> errors;
	std::string incomplete = data;
	incomplete.erase(incomplete.find(".FormKeepMoving"), 1);
	// Removing only the dot still leaves the other anchors. Reject the entire built-in.
	const std::string original = incomplete;
	CHECK(!PatchScriptText(incomplete, fix->text, errors, true));
	CHECK(!errors.empty() && incomplete == original);
	errors.clear();
	CHECK(PatchScriptText(data, fix->text, errors, true));
	CHECK(errors.empty());
	const size_t approachArmy = data.find("while (!.GotoEnter(pt, 0, 1000, false, 2500)) {");
	const size_t distance = data.find("if (.DistTo(pt) > .FormRadius * 2 + 300) {");
	const size_t rules = data.find("caveRules = Mod_CaveRules();");
	const size_t oldFormation = data.find(".FormSetupAndMoveTo(");
	const size_t oldLimit = data.find("if (.FormPathLeft < .FormRadius + 150)");
	CHECK(rules < oldFormation && oldFormation < oldLimit && oldLimit < distance);
	const size_t formation = data.find(".FormSetupAndMoveTo(", distance);
	const size_t leave = data.find("if (.FormPathLeft <= .FormRadius * 2 + 300)");
	const size_t mouth = data.find("if (.DistTo(pt) <= .FormRadius * 2 + 300)");
	const size_t advance = data.find("soldier.SetCommand(\"moveenter\", pt);");
	CHECK(distance < formation && formation < leave && leave < mouth && mouth < advance && advance < approachArmy);
	CHECK(data.find("soldier.hero != this || soldier.InHolder", mouth) < advance);
	CHECK(data.find(".FormKeepMoving(200);", mouth) < advance);
	CHECK(data.find("ptGoto.SetLen(len);\r\n\tptGoto.Rot(angle);") < approachArmy);
	CHECK(data.find(".army().SetCommand(\"enter\"") == std::string::npos);
	const size_t armyFirst = data.find("if (caveRules == 1)");
	const size_t order = data.find(".army.SetCommand(\"enter\"");
	const size_t waitArmy = data.find("if (!bReady) Sleep(500);");
	const size_t waitHero = data.find("heroAtEntrance = .GotoEnter(");
	const size_t joined = data.find("convoy.AddList(.army());");
	const size_t oldEnter = data.find("tel.settlement.AddUnit(this)");
	CHECK(mouth < armyFirst && armyFirst < order && order < waitArmy && waitArmy < waitHero);
	CHECK(waitHero < joined && joined < oldEnter && oldEnter < data.find("if (caveRules == 3)") && oldEnter < advance);
	CHECK(data.find(".army.SetCommand(\"enter\"", order + 1) == std::string::npos);
	const size_t enter = data.find("tel.settlement.AddUnit(this)", approachArmy);
	const size_t entrance = data.find("atEntrance = tel.settlement.Units()", enter);
	const size_t snapshot = data.find("convoy.Clear()");
	const size_t alive = data.find("!soldier.IsAlive || soldier.hero != this", snapshot);
	const size_t arrived = data.find("if (atEntrance.Contains(soldier))");
	const size_t copy = data.find("convoy.Add(soldier)");
	const size_t command = data.find("soldier.SetCommand(\"enter\", tel)", copy);
	const size_t blocked = data.find("if (stalled >= 8)");
	const size_t cancel = data.find("if (soldier.command == \"moveenter\")", blocked);
	const size_t reset = data.find("soldier.SetEntering(false);", cancel);
	CHECK(blocked < cancel && cancel < reset && reset < data.find("soldier.SetCommand(\"idle\");", reset));
	const size_t accepted = data.find("if (stalled < 8)");
	const size_t rejected = data.find("if (caveRules == 3 && (stalled >= 8 || !tel.settlement.Units().Contains(this)))");
	CHECK(approachArmy < blocked && blocked < accepted && accepted < enter && enter < rejected && rejected < cancel);
	CHECK(data.find("soldier.SetCommand(\"idle\");", reset) < data.find("return;", reset) && data.find("return;", reset) < entrance);
	CHECK(enter < entrance && entrance < snapshot);
	CHECK(snapshot < data.find("!atEntrance.Contains(this)", snapshot) && data.find("!atEntrance.Contains(this)", snapshot) < alive);
	CHECK(snapshot < alive && alive < arrived && arrived < copy && copy < command);
	CHECK(data.find("soldier.command != \"enter\" || stalled == 20") < command);
	const size_t timeout = data.find("if (stalled >= 40)\r\nbreak;");
	const size_t release = data.find("soldier.SetEntering(false);", timeout);
	const size_t regroup = data.find(".AddCommand(true, \"move\", tel.GetExitPoint(this, pt))", release);
	CHECK(timeout < release && release < data.find("soldier.SetCommand(\"idle\");", release));
	CHECK(data.find("soldier.SetCommand(\"idle\");", release) < regroup);
	const size_t heroFirst = data.find("if (caveRules == 2)", timeout);
	const size_t stopArmy = data.find(".army.SetCommand(\"idle\")");
	CHECK(timeout < heroFirst && heroFirst < stopArmy && stopArmy < data.find("return;", stopArmy) && data.find("return;", stopArmy) < release);
	const size_t progress = data.find("pending != previousPending || remaining < bestDistance");
	const size_t wait = data.find("Sleep(500);", progress);
	CHECK(command < timeout && timeout < regroup && regroup < progress && progress < wait);
	CHECK(data.find("return;", regroup) < progress && data.find("stalled = 0;", progress) < wait);
	const size_t exit = data.find("tel.destination.settlement.AddUnit(this)");
	const size_t iterate = data.find("i < convoy.count");
	const size_t troops = data.find("tel.destination.settlement.AddUnit(convoy[i].AsUnit)");
	CHECK(wait < exit && exit < iterate && iterate < troops && troops != std::string::npos);
	CHECK(data.find("Sleep(", exit) == std::string::npos && data.find(".army", exit) == std::string::npos);
	CHECK_EQ(data.substr(data.size() - solo.size()), solo);
}

void UsesTheRoomRuleForOriginalAttachment()
{
	const BuiltinText *fix = Find("data/subai/unit_attach.vs");
	CHECK(fix && fix->gameFileSha256);
	if (!fix || !fix->gameFileSha256) return;
	CHECK_EQ(std::string(fix->gameFileSha256), "13383873d42866d0c39abb514b792309e4d5f4ceef295bd503935bab0ec61982");

	std::string source = "if (!hero.IsAlive()) return;\r\n", expected = source;
	for (int i = 0; i < 8; ++i) {
		const std::string restriction = " && unitRestriction" + std::to_string(i) + ") return;\r\n";
		source += "if (EnvReadInt(\"modo\") == 1 && IsMultiplayer()" + restriction;
		expected += "if (EnvReadInt(\"IR_RoomAttachmentLocked\") == 1" + restriction;
	}
	source += "if (IsMultiplayer()) OtherCommand();\r\n";
	expected += "if (IsMultiplayer()) OtherCommand();\r\n";

	std::string data = source;
	std::vector<std::string> errors;
	CHECK(!PatchScriptText(data, fix->text, errors));
	CHECK(!errors.empty());
	CHECK_EQ(data, source);
	errors.clear();
	CHECK(PatchScriptText(data, fix->text, errors, true));
	CHECK(errors.empty());
	CHECK_EQ(data, expected);
}

void FixesPathOfTheDeadInCommunityMod12()
{
	const BuiltinText *fix = Find("data/subai/unit_on_kill.vs");
	CHECK(fix && fix->gameFileSha256);
	if (!fix || !fix->gameFileSha256) return;
	CHECK_EQ(std::string(fix->gameFileSha256), "f9568fb8ef2f21dbd79878827c8945cccde9b52fa2e4c344fb9e9a1654151074");
	const std::string firstTier = "EnvReadString(.player, \"Path of the dead I\") == \"researched\"";
	const std::string higherTiers = "\tif (eligibleForThird) u.SetLevel(12);\n\telse if (eligibleForSecond) u.SetLevel(8);\n";
	std::string data = "if (" + firstTier + ") {\n" + higherTiers + "\telse if(level < 4)\n\t\tu.SetLevel(4);\n}\n";
	std::vector<std::string> errors;
	CHECK(PatchScriptText(data, fix->text, errors));
	CHECK(errors.empty());
	const std::string expected = "if (u.inherentlevel < 12) {\n" + higherTiers +
		"\telse if(level < 4 && " + firstTier + ")\n\t\tu.SetLevel(4);\n}\n";
	CHECK(data.find(expected) != std::string::npos);
	CHECK(data.find(firstTier) == data.rfind(firstTier));
}

void HonorsFandTrainingInCapturedArenas()
{
	const BuiltinText *arena = Find("data/subai/arena_behavior.vs");
	const BuiltinText *finish = Find("data/subai/onfinish_research.vs");
	CHECK(arena && arena->gameFileSha256 && finish && finish->gameFileSha256);
	if (!arena || !arena->gameFileSha256 || !finish || !finish->gameFileSha256) return;
	CHECK_EQ(std::string(arena->gameFileSha256), "2beedbd677309454d1915cc385dc7958d3873fb2e8ce03bf1def130ef2917ac2");
	CHECK_EQ(std::string(finish->gameFileSha256), "38bd73fbc606f19a77abbbe860899d6089bb29d6edcc923baa334bda137dfca0");
	const std::string local = "level = EnvReadInt(.settlement, \"levels/\" + class);";
	const std::string train = "newunit.SetLevel(level);";
	std::string recruitment = local + "\n" + train + "\n";
	std::vector<std::string> errors;
	CHECK(PatchScriptText(recruitment, arena->text, errors));
	CHECK(errors.empty());
	CHECK(recruitment.find(local) == 0);
	const size_t unit = recruitment.find("if (class == \"GTridentWarrior\") {");
	CHECK(unit != std::string::npos);
	for (int tier = 1; tier <= 3; ++tier) {
		const std::string level = std::to_string(6 + tier * 6);
		const std::string check = "level < " + level + " && EnvReadString(.player, \"TridentWarrierExp" +
			std::to_string(tier) + "\") == \"researched\") level = " + level + ";";
		const size_t at = recruitment.find(check);
		CHECK(unit < at && at < recruitment.find(train));
	}
	const std::string write = "EnvWriteString(.settlement, name, value);";
	std::string result = write + "\n";
	CHECK(PatchScriptText(result, finish->text, errors));
	CHECK(errors.empty());
	CHECK_EQ(result, "\t\tif (name == \"levels/GTridentWarrior\" && EnvReadInt(.settlement, name) > Str2Int(value)) continue;\n" + write + "\n");
}

void KeepsTheActiveGamesResearchMenu()
{
	for (const char *path : {"data/subai/antic.vs", "data/subai/verify_research.vs", "data/subai/research.vs", "data/commands/arena.xml"}) {
		CHECK(Find(path) == nullptr);
	}
}

void KeepsTheMenuOfAPack()
{
	const BuiltinText *menu = Find("menuini/mainmenu.ini");
	CHECK(menu != nullptr);
	if (!menu) return;
	std::string data = "[MainMenu Objects]\nCaption\nUpdateBtn\nVersion\n\n[UpdateBtn]\nTemplate = %TmplIni%, ImgButton200\nText = News\nId = 0x1041\n\n"
					   "[Version]\nText = Some Mod 1.0\nId = 0x1022\n";
	std::vector<std::string> errors;
	CHECK(PatchIniText(data, menu->text, errors));
	CHECK(errors.empty());
	CHECK(data.find("Text = Additional content") != std::string::npos);
	CHECK(data.find("Text = News") == std::string::npos);
	CHECK(data.find("Text = Some Mod 1.0") != std::string::npos);
	CHECK(data.find("Caption\nUpdateBtn\nVersion") != std::string::npos);
}

}

int main()
{
	AppliesAnywhere();
	FixesOnlyTheGameGaulTactic();
	HeroWaitsInsideForItsOwnArmy();
	UsesTheRoomRuleForOriginalAttachment();
	FixesPathOfTheDeadInCommunityMod12();
	HonorsFandTrainingInCapturedArenas();
	KeepsTheActiveGamesResearchMenu();
	AddsThePingNotifications();
	AwardsWarriorTalesToASurvivingAlly();
	KeepsTheMenuOfAPack();
	return test::Summary("builtin");
}
