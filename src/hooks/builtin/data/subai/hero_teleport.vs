@game-file-sha256 824a22ae4b47eb123d96eacd287dd78c36a412b4d0c03a8086f5c64fa7f5b61a
@after Hero this;
ObjList atEntrance, convoy;
Unit soldier;
int pending, previousPending, remaining, bestDistance, stalled;
int caveRules;
bool heroAtEntrance;
@after ptGoto.SetLen(len);
	ptGoto.Rot(angle);
@replace if (.FormPathLeft
		if (.FormPathLeft <= .FormRadius * 2 + 300)
@replace if (.DistTo(tel)
		if (.DistTo(pt) <= .FormRadius * 2 + 300)
@replace .FormKeepMoving (500);
		.FormKeepMoving(200);
@replace .FormSetupAndMoveTo(pt, 100, 0, false);
	caveRules = Mod_CaveRules();
	if (caveRules < 3) {
		.FormSetupAndMoveTo(pt, 100, 0, false);
		while (.HasPath) {
			if (.FormPathLeft < .FormRadius + 150) break;
			if (.DistTo(tel) < .FormRadius) break;
			.FormKeepMoving(500);
		}
	} else if (.DistTo(pt) > .FormRadius * 2 + 300) {
		// At the mouth a line formation sends the outer ranks past the entrance.
		.FormSetupAndMoveTo(pt, 100, 0, false);
@replace .army().SetCommand("enter", tel); //the army enters
	}
	// Select the cave order after patching the stock loop.
@replace while(!.GotoEnter(pt, 0, 1000, false, 2500));
		stalled = 0;
		bestDistance = .DistTo(pt);
		while (!.GotoEnter(pt, 0, 1000, false, 2500)) {
			if (.DistTo(pt) < bestDistance) {
				bestDistance = .DistTo(pt);
				stalled = 0;
			} else stalled += 1;
			if (stalled >= 8) {
				if (caveRules == 3) break;
				.SetEntering(false);
				.AddCommand(true, "move", tel.GetExitPoint(this, pt));
				return;
			}
			Sleep(250);
		}
@replace tel.settlement.AddUnit(this);
		if (stalled < 8)
			tel.settlement.AddUnit(this);
		if (caveRules == 3 && (stalled >= 8 || !tel.settlement.Units().Contains(this))) {
			.army().ClearDead();
			for (i = 0; i < .army().count; i += 1) {
				soldier = .army()[i].AsUnit;
				if (!soldier.IsValid) continue;
				if (!soldier.IsAlive || soldier.hero != this || soldier.InHolder) continue;
				if (soldier.command == "moveenter") {
					soldier.SetEntering(false);
					soldier.SetCommand("idle");
				}
			}
			.SetEntering(false);
			.AddCommand(true, "move", tel.GetExitPoint(this, pt));
			return;
		}
		previousPending = -1;
		bestDistance = 0;
		stalled = 0;
@after bReady = true;
			.army().ClearDead();
			atEntrance = tel.settlement.Units();
			if (caveRules == 2 && !atEntrance.Contains(this)) {
				.SetEntering(false);
				return;
			}
			// The entrance is shared. Only move this hero's current soldiers, even if another army arrives.
			convoy.Clear();
			pending = 0;
			remaining = 0;
			if (!atEntrance.Contains(this))
				bReady = false;
			else {
@replace //if (.army()[i].command == "enter")
				soldier = .army()[i].AsUnit;
				if (!soldier.IsValid) continue;
				if (!soldier.IsAlive || soldier.hero != this) continue;
@replace if (!.army()[i].AsUnit.InHolder)
				if (atEntrance.Contains(soldier))
					convoy.Add(soldier);
				else
@replace .army().SetCommand("enter", tel);
					pending += 1;
					remaining += soldier.DistTo(pt);
					// Reissuing enter cancels pathfinding. Allow one retry after ten seconds without progress.
					if ((caveRules == 2 || stalled < 40) && (soldier.command != "enter" || stalled == 20))
						soldier.SetCommand("enter", tel);
					if (stalled >= 40)
@replace Sleep(500);
			}
			if (!bReady) {
				if (stalled >= 40 || !atEntrance.Contains(this)) {
					if (caveRules == 2) {
						.army.SetCommand("idle");
						.SetEntering(false);
						.AddCommand(true, "move", tel.GetExitPoint(this, pt));
						return;
					}
					// Cancelling enter skips the last SetEntering(false) in unit_enter.
					for (i = 0; i < .army().count; i += 1) {
						soldier = .army()[i].AsUnit;
						if (!soldier.IsValid) continue;
						if (!soldier.IsAlive || soldier.hero != this) continue;
						if (soldier.InHolder && !atEntrance.Contains(soldier)) continue;
						if (soldier.command == "enter" || soldier.command == "moveenter") {
							soldier.SetEntering(false);
							soldier.SetCommand("idle");
						}
					}
					.SetEntering(false);
					if (atEntrance.Contains(this))
						.AddCommand(true, "move", tel.GetExitPoint(this, pt));
					return;
				}
				if (pending != previousPending || remaining < bestDistance) {
					previousPending = pending;
					bestDistance = remaining;
					stalled = 0;
				} else stalled += 1;
				Sleep(500);
			}
@replace // Select the cave order after patching the stock loop.
	if (caveRules == 1) {
		// Old replays waited for the soldiers before the hero approached.
		.army.SetCommand("enter", tel);
		heroAtEntrance = false;
		bReady = false;
		while (!bReady) {
			bReady = true;
			.army().ClearDead();
			atEntrance = tel.settlement.Units();
			for (i = 0; i < .army().count; i += 1) {
				soldier = .army()[i].AsUnit;
				if (!atEntrance.Contains(soldier)) {
					bReady = false;
					if (soldier.command == "enter") continue;
					soldier.SetCommand("enter", tel);
					break;
				}
			}
			if (!bReady) Sleep(500);
			else if (!heroAtEntrance) {
				heroAtEntrance = .GotoEnter(pt, 0, 1000, false, 2500);
				bReady = false;
			}
		}
		convoy.AddList(.army());
		tel.settlement.AddUnit(this);
	} else {
		// moveenter ends the formation order without putting anyone inside before the hero.
		if (caveRules == 3) {
			.army().ClearDead();
			for (i = 0; i < .army().count; i += 1) {
				soldier = .army()[i].AsUnit;
				if (!soldier.IsValid) continue;
				if (!soldier.IsAlive || soldier.hero != this || soldier.InHolder) continue;
				soldier.SetCommand("moveenter", pt);
			}
		}
@before tel.destination.settlement.AddUnit(this);
	}
@replace for(i = 0; i < .army().count; i += 1)
	for (i = 0; i < convoy.count; i += 1)
@replace tel.destination.settlement.AddUnit(.army()[i].AsUnit);
		tel.destination.settlement.AddUnit(convoy[i].AsUnit);
