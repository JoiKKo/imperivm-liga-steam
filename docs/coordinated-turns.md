# Coordinated turns in Steam matches

New public, password-protected and friends-only Steam rooms start with **Coordinated turns** enabled for normal matches. The host can turn them off on the **Game** tab before pressing Ready. Guests see the same setting and must confirm again after a change. The room waits for each participant to receive the new setting before starting. Matches need at least two human players and identical builds. The Steam owner keeps the room, settings and start controls. The group elects a player to schedule turns without transferring ownership or reconnecting. Once the coordinated session is running, the group can survive a departure when at least two humans remain. A disagreement or a timeout can still end the match.

## Build and run

The release script (`build.bat`) and fresh CMake configurations include the switch by default. For a comparison build, developers can pass `-DIMPERIVM_COORDINATED_TURNS=OFF` to CMake in a separate build directory. To build the default DLL, use a Visual Studio x86 developer prompt with the usual dependencies and the Steamworks SDK.

```bat
cmake -S . -B build/turns -G Ninja -DCMAKE_BUILD_TYPE=Release -DIMPERIVM_BUILD_TESTS=OFF -DIMPERIVM_STEAM_LEAGUE=ON -DSTEAMWORKS_SDK="%STEAMWORKS_SDK%"
cmake --build build/turns --target winmm
```

## Before turn 20

The native game still starts the match. In a Steam player lobby each numbered peer sends a one-byte pulse when a route appears, about every 30 seconds in the room and about once per second during countdown. Failed sends can retry after one second. A pulse has no VNet port header. It never counts as a game packet, changes a state vote or resets the silence timer. The pulses stop when the lobby starts playing.

The first multiplayer update skips optional unit graphics. Subsequent outer updates yield after four loads or 4 ms of work, whichever comes first. The engine can take longer inside a single load. The terrain uses its 6 ms background budget while the loading screen is up. Single-player games keep the full preload.

During the initial pause, a returning human still marked connected in their original seat can receive the existing retry response for up to 30 seconds after the transport was created. This ends at turn 20 or earlier when coordination takes over. The host checks the original lobby, membership, player identity and seat. This does not resume a paused game or admit anyone automatically.

To check the startup path, keep three players in the room for four minutes. Repeat with the broadcast enabled and disabled. Check for the first native packets, confirm that no interface exceptions appear during cursor capture, and verify turn 20 on every PC. Test the retry during the initial pause and after its deadline. Keep the game and build identical on all PCs.

## Testing on separate PCs

1. Distribute one identical build of `winmm.dll` to the testers. Compare its SHA-256 on all PCs. Close the game, back up each existing DLL outside the game directory and copy the test DLL next to `gbr.exe`. Leave the Steam runtime, profiles and installed content in place.
2. Launch through Steam with identical gameplay mods and simulation settings. Create a fresh **Password protected**, **Public** or **Friends only** game. Enable spectators in the Game tab. Use eight human players in two teams of four. Give an additional observer the same DLL and content. For the password test, join from the room list. A direct Steam invitation can skip the password prompt. Check that the wrong password is refused, then join with the right one.
3. Check that the switch starts on for everyone. Have a guest press Ready. Turn off **Coordinated turns** and check that the guest sees the change and needs to press Ready again. Ask a guest to leave the room and rejoin. The switch must stay off. Switch it on again and verify that the host cannot start until everyone has the latest setting. Leave the group in the same room for about ten seconds after the last join to collect samples. Start normally. Do not transfer the host. Check that the original creator retains control, nobody disappears and rejoins, and all PCs show the same owner and coordinator in the activation notice after loading. There is no separate lobby vote or mandatory delay.
4. Issue commands around the activation notice and compare results across the eight players. Have the observer join, watch the same actions after the configured delay and leave. Check that the player roster and coordinator remain stable. Repeat with viewers allowed but nobody watching, then with spectators disabled. Try 500 ms round-trip time on the owner and then just one guest. Changing latency after activation never triggers a new election.
5. After activation issue commands together, then have the coordinator leave. Verify a short synchronization pause, the notice naming the new coordinator, uninterrupted lobby membership and continued command execution on the remaining PCs. Repeat in fresh matches with a guest leaving, an owner who does not coordinate leaving, and an owner who also coordinates leaving. Compare using the menu to quit with closing the game window. Surrender alone may leave the player in the lobby.
6. With five players, have three leave in quick succession while the first handoff is waiting. Check that the two remaining players can keep playing. Repeat with the coordinator among the departing players.
7. With at least two people still playing, have a guest who left use **Return to game**. Try once during the handoff and once after it. Verify that everyone reloads the same save, sees the same turn coordinator and can issue orders. Check that only the returning player regains their army. Repeat with a second returning player and with an owner who does not coordinate. Cancel a return during the transfer and verify that play resumes.
8. Keep playing for at least 30 minutes. Test all three room types. Preserve logs before restarting. Close the game and restore the original DLL on each PC after testing.

## Diagnostics

The player log records `spectator lobby enabled` or `disabled`, the reported viewer count and delay at activation. A separate observer lobby can exist with zero viewers. If the game keeps the original transport, check the reason next to `keeping native transport`. Match `final native tick 20` with the activation line. The remote mask and the mask of nonempty batches are local seat bitsets. A mismatch at tick 21 includes the compared seats and, when different, their `netcmds` values. Neither seat can be identified as the cause from a comparison alone.

Under `Logs/imperivm/imperivm-mod.log`, find the access mode, measured link count, lobby history status and `coordinated turns active: tick 20, 120 ms`. The startup message `preview: ready` only confirms that hooks were installed. Compare `owner seat`, `coordinator seat` (both zero-based) and `election reason` across the group. Compare the local `membership` values before and after election **on each PC separately**. They are local generation numbers, not shared IDs. A stable generation alone cannot prove transport continuity. Watch the room and record any disconnect or new join.

Expect `migration started` on each survivor, then `migration complete` with the same tick, seat mask, Steam owner and coordinator. The duration in the log starts at the local freeze, after Steam notification and the grace interval. Compare checked states and scheduled orders at matching ticks. Check for `coordinated turns stopped`, `BAD COMMAND` and `DESYNC`. Remove personal information before sharing logs.

## Election

The game thread samples existing Steam peer statistics about once a second in the lobby. Each peer keeps up to ten samples per remote identity. A different owner, roster, local player, room, membership generation or long polling gap invalidates the history. At handoff a connected peer can use current statistics when matching history is absent or older than 30 seconds. No additional lobby probes or external service are required.

Each observation uses ping in milliseconds and adds 5 ms per percentage point of estimated quality deficit when available. The cost is the rounded mean of these values plus the mean absolute change in consecutive valid pings. Zero denotes an unknown cost. For each pair, use the larger of the reported costs, or the only available one. A candidate's score is the sum of its links plus its worst link again. The lowest score wins, with ties between alternatives broken by lowest active native seat. Retain the Steam owner if there are fewer than three players, any pair lacks data in both directions, the owner ties for best, or the improvement is less than five times the player count in score units.

## Protocol

The simulation signature carries `ct=16128` and the wire version is 16. Earlier previews are incompatible. Use the same build throughout the group. The game starts with its normal networking. At tick 20 on the map every machine binds Steam peers to native human seats, checks the room owner, match timestamp, DLL build and rules, then broadcasts its seat map, owner, per-match public key and costs in `Ready`. Each peer calculates the result independently and broadcasts `Confirm`. Messages from different senders can arrive in different orders. Each receiver requires matching confirmations from the full roster before applying the first coordinated turn. Only the elected seat can publish frames. The first frame is empty. Local commands collected during agreement wait until that frame has been checked locally.

The original transport queues commands one turn ahead. Step 19 already staged its own commands and sent the batches for 20. At step 20, keep the native receive mask through the last remote packet decode. Clear it in the existing sync hash callback before the native sender builds step 21. This preserves commands issued around activation exactly once. The hash for 21 reflects commands that ran during 20.

Each participant sends each command batch directly to every other participant using the existing reliable share channel and the previously unused report message ID. The coordinator timestamps arrivals on its own clock and closes a frame at 120 ms intervals. It takes at most one available batch per seat per turn, in seat order. Late batches retain their sequence and wait for the next available frame. Each receiver checks the scheduled bytes against the direct copy. If the frame arrives first, a valid signature from the original seat allows immediate processing. The late direct copy is checked against the proof and consumed exactly once. Steam retries saturated sends independently per peer.

After agreement the native wait mask is cleared for this game. Each participant checks the game clock, speed, turn duration and all eight native sync counters by tick across the active roster. This replaces the original peer barrier for that session. The game thread polls for frames without sleeping. A mismatched state, invalid packet, exhausted message buffer or failed migration can still stop the coordinated match. A unilateral return to native lockstep would risk divergent histories.

If a direct link between guests stalls, both guests can keep playing while the coordinator receives their states and orders. Each guest keeps up to 16,384 pending signatures per sender and verifies late copies in order. The coordinator still checks every active seat and enforces the 128-turn deadline. A guest can discard an old comparison only after its own state and the coordinator's agree, the coordinator has advanced past that deadline and there is no unresolved split. Discarded samples do not increase the guest's confirmed count. Sequence gaps, conflicting late orders and mismatches still trigger the usual checks.

## Pauses, departures and cancellation reports

After a confirmed departure, check for one chat line naming the player and a **(left)** label on that player's F4 row. If two players use the same name, the chat line includes the seat number. Check the same label in diplomacy, statistics and the private chat target. A player excluded for lag gets a separate explanation. A successful return clears only that player's label. Cancelling a return keeps it. The labels are for display only and never become part of the saved names.

The handoff keeps the two pending native pause flags. After that, a request to pause or resume travels as a signed control batch even when its sender has no orders. Peers apply the requested state at the same tick through the game's pause logic. Repeated requests for the same state have no further effect. Network turns continue while the simulation is paused. Test both a host and a guest pausing, a different player resuming after 30 seconds, and a pause around activation.

The league reads connected seats from the running session once coordinated turns take over. Steam must show only the local player as a member and owner of the same match for a full second. An active human duel or a balanced team match then applies its reconnect rules below. Other matches keep the last-player victory check. Test the host and a guest as the final survivor. Repeat with a defeated observer and with the results screen already open. Neither case should change the outcome.

For a cancellation, compare `rejoin/turns.txt` in the players' problem reports. Match the start timestamp first. The summary describes the latest cancellation, which can belong to an earlier match. `Origin` identifies the seat that detected the problem. `Sender` identifies the peer that delivered the notice. Relays preserve the original tick, reason and signature. A player who loses connectivity before receiving the notice may only have a local error. The log also records pause and resume requests separately from the cancellation.

A defeated participant can leave a coordinated match without cancelling it for everyone. Each state packet includes the native defeated seats for that exact tick. All machines must agree that the same seat had already lost on the preceding checked turn and remains defeated. That seat alone must have a different snapshot, with every other seat in agreement and at least one survivor still not marked defeated. A machine behind the disputed tick can reach it to supply its sample. Other machines wait for the missing samples.

The isolated player sends the last state, records the local mismatch in `rejoin/desync.txt` and returns to the menu. The remaining players wait for the Steam departure and use the normal handoff, even if the departing player was the coordinator. Test a guest and the host with outstanding orders, a slow third peer and a single remaining player. A split between active players, an unconfirmed defeat or an ambiguous split still ends the match as a desync. The league preserves victories already declared by the game and skips inferring a winner from who stayed connected. A local defeat screen is insufficient evidence of a match victory.

For these cancellations, check the match timestamp, reload generation and original tick before comparing files. The detecting peer keeps all the snapshots already received for that turn in `rejoin/turns.txt` and `rejoin/desync.txt`. Every peer processing the cancellation saves its recent snapshots in `rejoin/desync.txt` and the retained movement and timer events from the preceding 40 ticks through the disputed tick in `rejoin/moves.txt`. A peer can receive the notice before reaching that tick or after its history has expired. The summary labels the native turn and player states as observations at cancellation time. The native game's own `game/desync.txt` can belong to an earlier game.

Run `tools\compare-reports.ps1 -Path first.zip,second.zip -MoveTick 8069` with the disputed turn number. This compares the recorded sequence of movements, removals and timers for that turn. It shows the first differing retained event and the preceding one. An older trace without a match identifier provides counts only. Missing or truncated events can also explain a difference. The first recorded difference alone cannot establish cause.

## Local recovery and exclusion

All participants still simulate the game. A slow coordinator can therefore affect the whole group.

- When another published frame is already queued, only that guest can advance its next local deadline by 60 ms. During catch-up this build reduces the background terrain preparation budget from 6 ms to 1 ms. The camera, object visibility and input still update on every outer game tick. It executes every native simulation step in order. The coordinator keeps its 120 ms interval throughout recovery.
- Just before closing a frame, the coordinator compares the next tick to each guest's oldest unconfirmed state. If 128 are pending, the new frame would create the 129th. A confirmation received before this decision can still save the seat. The limit covers 15.36 seconds of simulated turn intervals. A small persistent processing deficit can take much longer to accumulate.
- The coordinator sends a reliable `Exclude` marker to the previous participants, including the retiring peer, ahead of the next frame. It identifies the remaining seats, next tick and oldest missing tick. Receivers require the elected sender and the boundary of the ordered frame stream. Independent routes can give different local views of how far behind a player is. The coordinator's view decides.
- Drop uncommitted inputs from excluded seats and keep every published frame. Pending checks still require every remaining participant. The excluded player returns to the menu without sending a match-wide abort. The others keep their queues, history, sequence numbers and next deadline. They ignore later traffic from the retired seat and filter it from Steam membership even while its exit is pending.
- The wire roster for normal messages remains stable until a regular migration. This lets a third participant's state cross an exclusion notice without requiring a barrier. A simultaneous unrelated departure, an unavailable coordinator or a real simulation mismatch remains outside the lag recovery guarantee.

To test, compare six identical installs with a 30 ms baseline. Temporarily slow one guest, restore its speed and check for `local recovery`. Repeat with sustained load that cannot be recovered. The guest should log `local exit`. Survivors should agree on `exclusion` and the new mask, continue receiving turns without a migration pause, and agree on every common tick after the cutoff. Compare individual clocks and orders in addition to the message trace. Repeat over real Steam links before deployment.

## Spectators

The player lobby can advertise a separate Steam lobby for the broadcast. Only members of the player lobby with native seats participate in elections, orders, state checks and handoffs. Opening, replacing or closing the broadcast leaves that roster intact. The original host feeds viewers from the game's replay. Viewing, seeking and delayed playback retain the existing spectator implementation. The broadcaster and players still share network capacity. If the broadcaster leaves, viewers may lose the stream even if play continues. A coordinator change alone does not move the broadcast.

Playback checks for changes to passable tiles on every simulation step, including fast-forward and catch-up. The viewer reconstructs exploration from the replay for the selected player. Three consecutive position mismatches produce one viewer warning. The log still records the first mismatch and the totals for all eight counters.

For a live check, have two human players scout separate areas, change a route through a gate, jump between armies and alternate the ground view and the full map. Join late on a third PC. Compare each POV at the same **game clock**, including a rewind and a change of playback speed. Repeat with shared sight on and off and with different map modes on the player and viewer. Check that the neutral view returns when following ends. Inspect the viewer log for `the replay no longer matches the game` and the final bucket counts.

## In-game handoff after an ordinary departure

1. Every 250 ms each client independently checks the original lobby and match, the remaining Steam identities and the published owner. The existing Steam owner update can take time to settle. A stable smaller roster for one second starts the handoff. Filter out seats previously excluded at the turn limit before considering a normal departure. Each seat keeps its original number.
2. Each survivor stops at a tick boundary, holds newly issued commands and publishes a `Freeze` after its previous inputs and state checks on the reliable channel. All survivors must agree on the smaller roster, its owner and the coordinator. Keep the incumbent if present. Otherwise run the original election on the surviving seats using their agreed pre-match costs and the current Steam owner.
3. Use the highest next tick executed by a survivor, breaking ties by lowest seat. This seat sends the missing suffix of its last 128 executed frames in `Replay`. Each peer compares overlapping frames and executes only missing ones through the usual command pump. An unpublished or unexecuted proposal cannot advance the group.
4. The sender signs each input once with an ephemeral Windows CNG ECDSA P-256 key and SHA-256. The signed data binds the lobby, match, Steam identity, seat, sequence, command count and original bytes. If a departing sender vanished midway through a broadcast, a receiver missing its direct copy can verify the replay against that sender's initial public key. Private keys stay in memory.
5. Every survivor sends `Resume` after reaching the agreed tick. Require identical histories, all surviving state checks and uninterrupted sequence numbers. The strictly smaller mask identifies the new group. A new message may overtake another peer's final confirmation and is held until agreement. Ignore delayed traffic from retired identities. Rebuild the coordinator's queue from the remaining direct batches, retaining their original sequences. Discard unapplied orders from departed seats. Reset the next deadline to 120 ms ahead.

While waiting for the initial agreement, each survivor can confirm a further departure after the same grace period. A revised vote can only remove seats at the original frozen tick. Replay still requires every survivor to agree on the final group.

If another player leaves during replay or before sending the last `Resume`, wait for a stable smaller roster. Every remaining player must confirm the same tick, history and states. Complete the original handoff first because some peers may have already received every confirmation. Immediately start the next handoff for the smaller roster. A delayed confirmation from the departed player can then be ignored. If a 128-turn exclusion crosses a `Freeze`, retire the votes superseded by the exclusion.

## Returning to the match

### Disconnects and confirmed exits

**Game → Pause on disconnect** starts off in every new room. The host can enable it before going Ready with coordinated turns enabled. Guests must acknowledge the room revision. The turn handshake and shared reload also check the setting. Manual pauses work independently.

In a human duel or a balanced match of two to four humans per side, confirming **Quit** sends a signed notice to the other players. The notice only takes effect when Steam confirms the departure. During a team handoff, the surviving players share notices in the Freeze votes so they can agree even if the only witness leaves during Resume. A confirmed exit gives up the seat for the rest of the match and never starts a wait. Cancelling the dialog has no effect. If no valid notice reaches the survivors, including after a crash or a network failure, they treat the departure as a disconnect.

With the option off, verify that a disconnect gives the remaining player victory in a duel and that team play resumes after handoff if both sides have active players. A disconnected player can still request a reload while the team match and their army remain active. Test confirming Quit, cancelling it, surrendering and losing connectivity separately with both settings. Check the match log for `reconnect_pause`, `menu exit confirmed` and `voluntary departure`.

### Two human opponents with the pause enabled

The original roster must have exactly two human opponents and no other contenders. Once Steam confirms a disconnect, the survivor stops advancing turns and shows a 120-second countdown measured by the monotonic system clock. The disconnected player's army stays available. Executing a surrender ends the duel through the usual game rules. A larger match reduced to two players never acquires the countdown.

The owner verifies the original Steam account and seat. The returning player must enter the same lobby before the deadline. The owner's invitation for a protected room applies only to the same match and reserved account. The already stopped survivor saves immediately without queuing a command for a future turn. A return accepted before the deadline can finish loading afterwards. Cancelling before the shared load is committed restores the original deadline. A successful load starts a new turn stream. A later disconnect gets a fresh countdown.

Test on two PCs with the same DLL. Close each player's game in turn, including while paused. Check that the clock and armies stop, return through Steam and verify both armies accept orders after loading. Repeat with a password and with the survivor's window minimized while waiting. Cancel a transfer and check that the countdown has not restarted. In separate matches, let the clock expire and surrender normally. Check that each gives one victory and that only the timeout case waits two minutes. Compare the log entries `duel reconnect wait`, `duel reconnect accepted` and `duel reconnect expired` with the match ID and seat.

### Two teams of two, three or four human players with the pause enabled

The original seats and the team of the lowest seat identify both sides throughout the match. After a confirmed handoff, the first disconnect of each active player starts a personal 120-second wait at the agreed turn. The local clocks drive the displayed countdowns. The Steam owner sends the expiry to all survivors before turns resume. Another disconnect starts a separate deadline. Surrendered, defeated and formally excluded seats do not start a wait.

The shared save carries the teams, the seats that have already used their pause and the remaining time for other absent players. Loading counts towards the other deadlines. A returning player can reclaim the same army again while the match continues, without a second automatic pause. A team still has a contender while a standing player is present or has time left to return. Once only one side has contenders, a connected standing player on that side wins for the team.

Try a first departure, a successful reload and a second departure by the same player in each team size. Test two overlapping waits with the owner leaving second. Bring the first player back, verify the second timer continues, then let it expire. Repeat with all opponents disconnected and with a defeated observer still present. Check the match log for `team reconnect` and `team victory by departure`. Confirm that a live opponent with time left prevents victory and that neither AI matches nor free-for-all matches acquire these waits.

### Shared reload

The Steam owner checks the original player and seat after the handoff. During an automatic pause the owner orders the save at the current checkpoint. Outside a pause the owner orders a stop through the coordinated turn stream. Each remaining player checks the stop tick, the original roster and the new active seats before confirming the shared save. Everyone reloads together, even when hot rejoin is enabled. The new session uses a fresh identifier so messages from the previous session cannot affect it.

The original player can take their army back while it is still in play. Defeat, surrender, exclusion for excessive lag and an ended match prevent a return. A refusal displays the reason sent by the host. A cancellation before the group commits to loading lets the remaining players resume.

The returning player can cancel until acknowledging the coordinated save. The host may send the load command as soon as the last acknowledgement arrives. Before that command, peers watch for the original host leaving, including while waiting for the first save chunk. They require a consistent room with a new owner and the old host absent for three seconds before abandoning the transfer. Losing the host while the final load command is being distributed remains a risk.

## Repeating the eight-player simulations

The regular test suite runs a short smoke test. After `tools\run-tests.bat`, run the full scenarios in PowerShell with:

```powershell
1..20 | ForEach-Object {
    & .\build\tests\test_turnhours.exe --hour $_
    if ($LASTEXITCODE -ne 0) { throw "Scenario $_ failed" }
}
```

Each seed runs eight sessions to one hour of active simulated time. The test varies the slow seat, round-trip delay (500 to 1500 ms), traffic and timing. It exercises simultaneous pause requests, owner and coordinator changes, three rapid departures, cancelled transfers, host loss before loading, eight successful returns and temporary stalls. Each sender-to-recipient link delivers messages in order, with jitter and occasional extra delays.

The test uses the turn protocol and a synthetic world with numbered commands. It compares all surviving worlds before each reload and all eight at the end. New orders stop 3.5 seconds before requesting a return and remain off during the transfer. Unapplied orders from departing players are counted separately. Successful reloads copy the agreed world into new sessions. Steam membership, the save transfer and native gameplay are simulated.

Each passing line reports the seed, slow seat (zero-based), nominal RTT in ms, active and elapsed milliseconds, turns, pause cycles, exits, roster settlements, returns, interrupted returns, issued orders, applied orders, retired orders, message deliveries, latency spikes, replay packets and final world digest.

## Scope

Steam represents password-protected rooms as public rooms with a separate access check. The existing join and invitation rules remain in force. If the local player is the only human and the game expects no remote players, the session keeps the original transport, including when playing against AI. A momentarily incomplete Steam roster alone cannot trigger that decision.

Ranked matches, tournaments, unlisted rooms, manually loaded saves, viewing clients, ongoing content sync and LAN games stay on their original paths. The handoff requires a running session and at least two remaining human players. It cannot restore an ended match, add new players, force Steam to detect a silent network outage, or override the game's victory conditions. A departure during replay, a prolonged stall, contradictory membership, an invalid signature or a gap beyond the replay window can stop the game. The coordinator has a scheduling advantage. A slow owner can still delay native startup. Session checks and native packet length checks do not validate every gameplay action.

Run `tools\run-tests.bat` from a clean test build. Run `build\tests\test_turnmigration.exe --matrix` for 608 additional combinations of leaving seat, slow seat, timing and in-flight delivery. The sampling, election, turn queue, binary protocol and multi-peer tests use simulated time and need no live Steam account. Before wider rollout, test a real Steam match on separate PCs with the same DLL, including uneven latency, stalls, simultaneous commands, pauses, surrender and disconnects. Repeat with the option off to check existing networking.
