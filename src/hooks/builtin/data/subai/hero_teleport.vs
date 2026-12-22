@game-file-sha256 824a22ae4b47eb123d96eacd287dd78c36a412b4d0c03a8086f5c64fa7f5b61a
@after Hero this;
ObjList atEntrance, convoy;
Unit soldier;
int pending, previousPending, remaining, bestDistance, stalled;
@after ptGoto.SetLen(len);
	ptGoto.Rot(angle);
@replace .army().SetCommand("enter", tel); //the army enters
@replace while(!.GotoEnter(pt, 0, 1000, false, 2500));
	stalled = 0;
	bestDistance = .DistTo(pt);
	while (!.GotoEnter(pt, 0, 1000, false, 2500)) {
		if (.DistTo(pt) < bestDistance) {
			bestDistance = .DistTo(pt);
			stalled = 0;
		} else stalled += 1;
		if (stalled >= 8) {
			.SetEntering(false);
			.AddCommand(true, "move", tel.GetExitPoint(this, pt));
			return;
		}
		Sleep(250);
	}
@after tel.settlement.AddUnit(this);
	previousPending = -1;
	bestDistance = 0;
	stalled = 0;
@after bReady = true;
		.army().ClearDead();
		atEntrance = tel.settlement.Units();
		if (!atEntrance.Contains(this)) {
			.SetEntering(false);
			return;
		}
		// The entrance is shared. Only move this hero's current soldiers, even if another army arrives.
		convoy.Clear();
		pending = 0;
		remaining = 0;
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
				if (soldier.command != "enter" || stalled == 20)
					soldier.SetCommand("enter", tel);
				if (stalled >= 40)
@replace Sleep(500);
		if (!bReady) {
			if (stalled >= 40) {
				// Regroup on the entrance side instead of splitting the army across the map.
				.army.SetCommand("idle");
				.SetEntering(false);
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
@replace for(i = 0; i < .army().count; i += 1)
	for (i = 0; i < convoy.count; i += 1)
@replace tel.destination.settlement.AddUnit(.army()[i].AsUnit);
		tel.destination.settlement.AddUnit(convoy[i].AsUnit);
