# Sync Plan In-Game Test Checklist (S35)

Every feature in Phases 0–6 is **on by default**, with no switch: it is tested in game on `develop` and verified via its 60-second `vimp.log` counter line. If it fails, it is fixed or removed. Each `HELLO_*` capability is negotiated with the player's game, so older games are served as before. The convars left below only tune a feature (a radius, a limit, a rate).

New to this? [SYNC-TESTING.md](SYNC-TESTING.md) is the same with bots, round by round, for anyone who can play.

## Quick look: everything a player does, side by side

`ensure synctest` on the server, `vimp-bot --synctest --server <ip>:7788`, then `/synctest` in game (on foot).
You are taken to a runway of the airport and fifteen bots line up in front of you, one lane each
(`server-data/resources/synctest/README.md`). Look for copies that slide, lag, snap, float, skip an animation or
stand in the wrong pose. It starts by itself 15 s after a player joins with the bots there
(`Config.autoStartAfter`), for unattended runs.

For an isolated test, use `vimp-bot --synctest --lanes shoot --server 127.0.0.1:7788`. Use the real game as
observer and run `/synctest`. Exactly one `sync-shoot` bot joins and runs the same timed sequence on every start.
`--lanes reload,teleport,turn` selects several lanes; the layout is independent of argument order. Use
`--list-lanes` for names, and leave `--lanes` off for the original fifteen lanes. To run the melee lane,
include its partner (`--lanes melee,shoot`); the same goes for `duel,victim`, `brawl,rival`, `grab,held` and
`gunner,driveby`. `--count` and `--names` do not apply in sync test mode.

`--fps 8` makes the bots send as a game at that many frames a second does (1 to 20, the frames not even): the client's
`sync: player` line says how many frames their copies were drawn past their newest pose (Q6).

### Without a game: PASS or FAIL for each lane

    vimp-server --bind 127.0.0.1:7788 --max 64
    vimp-bot --server 127.0.0.1:7788 --synctest --check

One more client joins, watches every lane (or those of `--lanes`) for a minute as another player's game would, and
says for each whether what arrived is what its bot set out to do: speeds, stances, shots in order and aimed, health
after each hit, seats, lights and so on (`bot/src/judge.rs`). It exits with 1 if any fails. All lanes and the
watcher need 51 places on the server. Run it without the `synctest`
resource, which sends `swim` to the sea, out of the watcher's sight. `cargo test -p vimp-bot --test lanes_observed` does the same in memory in seconds,
also with 30 % loss, outages and a player who joins late; `VIMP_SEEDS=100-160` tries more networks. Both check what the
protocol delivers. What the game draws from it still has to be looked at, with the table below.

For F2, run `--lanes run` and `--lanes sprint` separately. Watch both ends for at least a minute.
Check that the legs keep moving at 4 and 6.5 m/s, that the copy brakes near the marker and that it turns
before starting back. An on-foot bot moved more than 8 m by a new lineup sends `EVENT_TELEPORT` once (a scripted lane, `crouchshoot` to `jumpout`, from 1 m).
Keep that intentional reset separate from mid-leg movement. Check the per-second `placed` counts and
the cumulative `snaps` in the client log as well as the large placements in `tools/synctest_report.py`.
The `trimmed` count includes small corrections during a stride and while braking. Inspect the animation
even when the position error is small.

For F7, run `--lanes jump` alone and keep the bot in view. Check the `jump test:` lines for animation,
rise and horizontal travel on at least 12 jumps. Compare the rise with the bot's 0.55 m arc and check both
feet leave the ground without the copy running forward. Mark idle-camera intervals separately because the
game may stop animating the ped off screen. Use `--lanes runjump` separately for moving takeoffs.

`tools/synctest_report.py <vimp.log>` turns the log of a game that watched the bots into one row per lane: how far
each copy was from its pose, how far behind it was drawn, jumps played, getting out, shots shown, and how still each
parked car stood (`--since`/`--until` pick a time window, `--lanes` some lanes, `--csv` writes the table). Run it
before and after a change to compare. A server with `vimp_client_logs on` keeps every player's log, so the runs of
other players are read the same way. Its last column only says where to look. A bot's seconds in its seat count in
the car columns, not in the on-foot ones (the driver sits a metre from its pose on purpose).

| F17, X6 | none: `vimp-bot --scenario ride --server <ip:port>` | No game needed: one bot drives at 20 m/s, one stands and walks on the bed, one watches, with 0 to 200 ms of ping; it ends with `ride: ok`. In a game: one player stands on the bed or the roof of a car another one drives. A third player, and the driver, see them stay in their place, turning with it, and step off where they really do. `vimp.log` says `ride: we stand on vehicle N; sent` in one and `ride: player N stands on vehicle N` in the others. |
| F16 | none: `vimp-bot --scenario indoors --server <ip:port>` | No game needed: a bot goes in and out of a room, one watches and one joins meanwhile, with 0 to 200 ms of ping; it ends with `indoors: ok`. In a game: one player walks into a shop or a house and out again, twice, while the other watches from the door and then follows them in. They are always seen, inside and outside, lit as the place is. `vimp.log` says `indoors: we are in room 0x..` in one; in the other, only if the copy needed it, `indoors: player N .. put in` or `out`. |
| ID | Lane | What the observer must verify |
| --- | --- | --- |
| F1 | `turn` | The copy changes heading in place without translating or changing gait. |
| F1 | two players | One walks a few steps, stops and stands for 20 s, facing another way than they came; also just out of a car, and aiming. Their copy walks to the spot, stops and turns, and stays. The log says `settle:` and `off` stays under 0.4 m while `sent 0.0 m/s still`. |
| F2 | `gait` | The copy walks, runs, sprints and brakes to a stop in order (the bot speeds up and brakes as a player does) without sliding past the endpoints. |
| F3 | `stopturn` | It brakes to a stop at the same point, turns 180° in place, runs back and stops, then steps to the side and back (the strafe), without snapping. |
| F14 | `injured` | Limp appears on the injured leg and is cleared on the healthy leg. With a second player: they jump out of a fast car and heal; their copy walks as they do (`combat: ... its copy limped by itself`). |
| F15 | `teleport` | The copy alternates between the ends of the lane, with no intermediate path drawn. |
| C2 | `shoot` | Each scheduled shot in the clip produces one remote firing animation, flash and audible shot. |
| C8 | `reload` | It aims down its lane and fires a few rounds, lowers the pistol and reloads: the reload is visible (a copy with a full clip plays none, so the bot fires first). |
| D2 | `doors` | On a compatible model, each of the six slots opens and closes on its own. Observe a full 48 s loop after seating. With `--open-doors` the bot also moves the trunk of the cars within 12 m, and a door you move on its car stays as you left it. |
| D5 | `hazards` | Left indicator, right indicator and hazard lights blink on the right sides of the copy, and go off. Needs a model with indicator lights. |
| V5 | `burnout` | The car stands 4 s, then 8 s with the throttle against the brake: the driven wheels spin and smoke, and the car stays where it is. Stand within about 20 m. |
| D4 | `lights` | The parked copy cycles off → low beams → high beams → off (use a dark test site). A plane's and a helicopter's lights for flying need a second player: they take off, fly low, raise the gear, press the light button and land; the `veh lights: our aircraft` lines of their log and `the copy of an aircraft` of ours say which light changed. |
| D8 | `engine` | The parked copy matches the engine state through on, off and on again. |
| D10 (health/repair only) | `vehhealth` | The copy takes body and engine health separately and returns to full. Smoke/fire is a separate check. |
| D11 (door only) | `detach` | On a compatible model, door slot 0 detaches and is restored by repair. Dents and bumpers are not covered. |
| D12 | `tyrewindow` | On a compatible model, tyre slot 0 bursts, window slot 0 smashes (its glass falls: the copy is older than 5 s; `windows ... did not smash: removed` in `vimp.log` means this model has no such glass), and both return on repair. |
| C12 | `car` with `--hit-cars` | Sit at the wheel of a car of your own within 60 m of the `car` lane's bot: every 6 s it breaks one of your windows (and every other time a tyre) as a player who shot it would. In `vimp.log`, `veh hits: ours (vehicle N): windows 0x.. tyres 0x.. broken, engine -20/250 tank -0/250 by another player` (the engine in its first four hits, with PvP on) and then `veh state: ours ... sent` with them; others see them broken. Shoot a window of the bot's car: `veh hits: vehicle N: we broke windows ...` and the bot prints `hit: a player broke ...`. Then shoot the hood of the bot's car: the line says `engine -N/250` and the bot's VEHSTATE a lower engine. |
| C17 | none: `vimp-bot --scenario stun --server <ip:port>` | No game needed: one bot shoots another three times in two seconds, a third sees them go down once and get up 4 s later, with 0 to 200 ms of ping; it ends with `stun: ok`. In a game: shoot another player with the stun gun from less than 15 m. They fall, lie about 4 s and get up able to move; the shooter and a third player see the same. `vimp.log` says `stun: our stun gun reached player N` (or the usual `combat: hit player N`) in one and `stun: we go down`, or `stun: the game put us down by itself`, in the other. Try it also in a car (nothing happens) and killing them while down (they respawn standing). |
| X8 | none: `vimp-bot --scenario blast --server <ip:port>` | No game needed: one bot's grenade goes off by another and their car, a third sees both thrown and where they come to rest. In the game: a grenade by a player on foot and by a car with its driver in it, seen from both sides; again with the other player passive (nothing moves). |
| X2 | none: `vimp-bot --scenario ram --server <ip:port>` | No game needed: pairs of bots, one drives into the other's parked car at 10, 20 and 35 m/s, with 40 and 200 ms of ping. The `before` rounds must say the car was the driver's before the touch, and it ends with `ram: ok`; the `touch` rounds ask at the touch, to compare. The server logs `... is about to hit it (N m away, closing at N m/s)`. In a game: drive into another player's parked car; `vimp.log` says `push: our car is about to hit vehicle N ...` and the car is thrown in both games. |
| W13 | none: `vimp-bot --scenario props --server <ip:port>` | No game needed: bots that share three props, slide one 10 m, take one in the hand and put it down (L3), delete one, and leave, with 0 to 200 ms of ping; one joins later and one is an older game, which must be sent nothing. It ends with `props: ok`. In a game: a client script's `CreateObject('prop_bench_01a', x, y, z, true)`; the other player sees the bench there, solid; `vimp.log` says `props: #1 (0x..) shared` in one and `props: #1 of player N .. shown` in the other. |
| L3 | none: `vimp-bot --scenario props`, as W13 | In a game: a client script makes a prop with `isNetwork` true and attaches it to its player's hand: `local ped = PlayerPedId()`, then `AttachEntityToEntity(prop, ped, GetPedBoneIndex(ped, bone), 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, true, true, false, true, 1)`. The other player sees it in the same place of the hand, walking, driving and after the player respawns; `DetachEntity(prop, true, true)` leaves it on the ground in both. `vimp.log` of the other says `props: #1 of player N is held by N (bone ..)`. |
| D17 | `dirt` | Dirt goes from 0 to 7 to 15 to 0 (of 15) and mud from 0 to 5 to 15 to 0, without a model or paint change. |
| V4 | `carride` | Back at the near end, the copy starts getting out about 1.3 s before its bot is out (`MB_LEAVING`), not once it is out, and does not sit back down. |
| V10 | `park` | Its car, parked tilted as on a slight slope (pitch 0.064, roll -0.011 rad) with no one in it for 20 s, stands still on flat ground: no rocking, no creeping off and pulled back. In `vimp.log`, its `car N: off its pose` lines stay under 0.3 m and `rotation written` near 0 %. |
| V13 | none: `vimp-bot --scenario tow --server <ip:port>` | No game needed: a bot tows a trailer, one that touches it must not get it, another takes the wheel and gets it, with 0 to 200 ms of ping; it ends with `tow: ok`. In a game: back a truck into a trailer until it hooks, and drive. The other player sees the trailer behind it, turning with it, without shaking. Get out and let them drive: the trailer goes with them. Unhook it: it stays where it is for both. `vimp.log` says `tow: our truck N tows trailer M` in one and `tow: truck N tows trailer M` in the other. **Tow truck:** with one game, `vimp-bot --scenario hook --for <player> --car-model <a tow truck's>` drives one with a car on its hook near you, then leaves you the wheel. With two: hook a parked car and drive off, stop, turn. The other player sees it behind the truck with its nose up, also while it stands, and the truck's arm raised (not lowered). Change drivers: the car stays on the hook. Let it go: it lies flat on its wheels for both. Hook a car the other player sits in at the wheel: the truck lets go of it. `vimp.log` says `has vehicle M on its hook` in both; no `faulted` line. |
| K7 | `vimp-bot --scenario trains --server <ip:port>` (no game: a stand-in plays it) | With `set vimp_worldsync "on"`. With one game: start the same with `--for <player>` before the game joins; it writes down the game's trains, tells them back to it as a player with a lower id, and says how far off the game's own are. Needs two games, both near the same railway (within 1.5 km of each other). First with one player alone: trains appear by themselves within some minutes (`trains: our game has a train`), whole (no car missing), move, and stop at stations; nothing deletes them after 60 s. With two: `vimp.log` of the second to join says `ours go where player N's are`, then `train M put at ...`. Both see the train at the same place, moving and at a station, and it does not shake or turn around. The minute line says how far off it was (`off by`) and `given up 0`. Each player in turn: ride inside, stand on the roof; the train is never moved from under them. The first player leaves: the other's trains go on (`our own again`). In every log: no `faulted` line. |
| D18 | none: `vimp-bot --scenario fuel --server <ip:port>` | No game needed: a bot drives a car that burns petrol, another takes the wheel and starts with what was left, a third joins later and is told too, with 0 to 200 ms of ping; it ends with `fuel: ok`. In a game: in your own car a client script runs `SetVehicleFuelFraction(GetVehiclePedIsIn(PlayerPedId(), false), 0.2)`; the other player reads about 0.2 with `GetVehicleFuelState` on their copy, and still does once they drive it. `vimp.log` says `fuel: our vehicle N has 20.0 % in its tank; sent` in one and `fuel: vehicle N's tank set from ...` in the other. |
| L9 | `emote`, `pose`, `wave` | Three bots play the game's own animations: `emote` each for its length, `pose` until it stops them, `wave` on the upper body while it walks. Each begins and ends without a jump, repeats without a pause and ends when its bot ends it; the legs of `wave` walk. Without a game, `vimp-bot --scenario emote --server <ip:port>`: a bot plays a clip and then one that lasts until stopped, another hears of each and of its end, a third joins meanwhile and is told, with 0 to 200 ms of ping; it ends with `emote: ok`. In a game: the `/emote` command of docs/CLIENT-API.md (Emotes) on one player. The other sees the same animation, in place, begun about the ping later; `/stopemote`, a fall or walking off ends it for both, and the copy walks normally after. `vimp.log` says `emote: we play ...; sent` in one and `emote: player N's copy plays ...` in the other. |
| L9 | `hands` | The bot puts its hands up after 1 s and lowers them after 26 s, over and over. The copy's hands stay up all that time (the game's own task ends after 20 s) and come down with the bot's; hit it meanwhile and they go up again. With two players: a resource gives `TaskHandsUp(PlayerPedId(), 5000, 0, -1, 0)`. `vimp.log` says `activity: ours: hands up` in one and `puts its hands up` / `lowers its hands` in the other |
| W6, X7 | none: `vimp-bot --scenario objects --server <ip:port>` | No game needed: a bot knocks a cone away while another says it went elsewhere, with 0 to 200 ms of ping; it ends with `objects: ok`. In a game: drive through a row of cones and push a bin on foot. The other player sees each one go and stop where it stopped for you; so does one who joins after. Throw a grenade among bins and boxes 40 m away and shoot a can off a wall: they end in the same place for both. Come back from 500 m away: they are still there. `vimp.log` says `moved: we moved 0x... ; told` in one and counts them as `shown` in the other. |
| W7 | none: `vimp-bot --scenario objects --server <ip:port>` | No game needed: after the cone, the bot leaves a door open, one who joins later finds it so, and both hear when it is shut. In a game: walk through a door of a house or a shop, stand in it, let go. The other player sees it open and shut with you, without it flapping, and you can both push it right after. Leave one open and let someone join: it is open for them too. Drive up to a gate that opens for cars. Lock a door with `VimpBuildingDoor(entity, 'lock')` in one game only: it stays shut there. `vimp.log` says `doors: we left ... open; told` in one and `doors: ... open in another game` in the other; no `faulted` line. |
| I4 | `carry`, `carried` | `carry` walks 6 m down its lane and back with `carried` on it. The one carried goes with it step by step, without trailing, shaking or walking in the air, does not push it, and walks back to its own lane once let go. With two players: a client script on one runs `AttachEntityToEntity(PlayerPedId(), GetPlayerPed(GetPlayerFromServerId(id)), 0, 0.25, 0.1, 0.6, 0.0, 0.0, 0.0, false, false, false, true, 2)` and later `DetachEntity(PlayerPedId(), true, true)`; the same onto a car that drives. The carrier is not pushed or slowed. `vimp.log` says `held: a script attached us to N; sent` in one, and `held: player N (...) is on M` and `is let go` in the others; no `faulted` line. |
| F2, C1, C2 | `strafeshoot` | Steps from side to side at 1.4 m/s facing down its lane, a shot every half second, without turning to where it steps. |
| F5, C2 | `crouchshoot` | Shoots while crouched and while creeping forward; no shot is drawn standing up, and it stands up at the end. |
| F9 | `fall` | Put 6 m up, it falls and lands: the falling animation, no walking in the air. |
| F10 | `ragdoll` | Goes limp while it runs, slides, lies there, gets up and walks back. |
| F8 | `climb` | Climbs onto the roof of its own car, parked across the lane, walks to the edge and drops off. The bot stands 1.7 m up, the default car's roof: that of another `--car-model` may be higher or lower. |
| F13 | `cover` | Runs to its own car, parked across the lane, takes cover behind it, shoots over it, leaves it. `cover:` lines in `vimp.log` say whether the copy's took. |
| F11 | `swim` | Swims 12 m to and fro. It is in the water at `Config.water`, away from the other lanes: `/synctest water` takes you there. Without the resource, `--center` a place in the water. |
| F12 | `chute` | 60 m up: 2 s of free fall, the parachute opens, 5 m/s down, on foot at the ground. The copy wears a parachute in the free fall, hangs from the canopy until it lands, and has neither after. In the log: `its parachute is open (state N, ...)`, `hangs from its canopy`; `did not open` is a fault. |
| C4, C5, C6 | `duel`, `victim` | Do not judge the victim's clothes after it stands up: the bots say no OUTFIT. Two shots in the body, one in the head. The victim's health goes 164, 134, 104, 0; it lies dead 4 s and stands up again. There is no mark for a headshot in the protocol: it is a hit that takes all the health. |
| C7 | `brawl`, `rival` | Face to face at 1.1 m, blows both ways, then a knife. Only two moves a copy is known to play are sent. |
| C7 | `grab`, `held` | One drags the other 3 m and throws them down. The protocol has no grab: they are two players who move together, so the copies are not expected to hold each other. |
| C9 | `throw` | A grenade every 5 s: it raises its arm and throws, the grenade leaves its hand, and there is one blast (fire, sound) 12 m down the lane 1.5 s after the throw. The fire and smoke of a whole grenade, and nobody near it is hurt, knocked over or thrown. It lasts under a second: `explosions: #N's at ... shown` in `vimp.log` says when. |
| C1 | `swap` | Pistol, rifle, knife, empty hands, 1.5 s each, each in hand in time. |
| V5 | `drift` | Laps of 8 m radius, to the left of the first lane and beyond `driveby`, with the nose 0.5 rad further in than the path, wheels turned against it, 4 s of handbrake. |
| C11, V7, V8 | `driveby`, `gunner` | Laps of 12 m radius, just to the left of the first lane. The driver gets in on the left and the gunner on the right, without walking round the car. Both shoot out of it while it moves, each from its own seat, and stay in it. |
| V4, V9 | `jumpout` | Jumps out at speed and rolls; its car rolls on and stops; it walks there and gets in again. |

For parts tests, use a known four-door fixture with the expected hood, trunk, tyre and glass slots
(`--car-model` takes its existing VI:MP model key). A missing model part is inconclusive, not a failure.
Do not score vehicle damage graphics from health alone; do not score convertible roofs on a fixture without one.
The bots send the documented `VEHSTATE` node, verified against `client/vehstate.h` and its guarded
receiver in `client/vehsync.h`. The [door-open](https://gta6.gg/natives/0x5B98DBEDAAF31C6D/) and
[dirt-level](https://gta6.gg/natives/0x116EA2F58A73CB9F/) catalog entries are corroboration, not
proof of fixture support or of the effect working in the game.

These bots emit replication stimuli, not a game-level verdict. Record the observer clip with game audio and the
same-run client and server logs before marking an in-game result. A stimulus missing from the sender log makes
that interval inconclusive, not a pass.

## K1 — Motorbikes and bicycles

With two players, ride both a motorbike and a bicycle through left and right bends, switch lean,
brake to a stop and move off. Repeat near the observer and far enough away for the vehicle to
stop simulating between updates. Cross a kerb, then lift the front wheel on clear pavement.
Watch from the side for a flickering lean, tyres dipping into the road or a jump as the rider
comes back. Compare the two recordings with the logs from that run. Separate assisted steps
('carried') from full resets ('put back at once'). Record any seat change or collision separately.
Repeat with variable latency so the newest pose crosses 100 and 150 ms in both directions.
Look for a pitch step and for the nose swinging as the copy leans in or straightens up.
Cross the prediction limit in a bend and while a distant bike is still being carried.
Check for a jump across the remaining gap and an extra hop by the copy on the kerb.
Check wheelies, stoppies and pedalling on both clients.
Ride fast over rough ground, kerbs and small jumps for a minute. The rider's copy must stay on the bike; look for
"seat keep:" lines in the watcher's log, which say when it came off. Then fall off on purpose: the copy must fall too.
Sit in a car on fire without getting out: the copy must stay in as well, until its player leaves or it blows up.

## Freeroam: a resource's scripted camera

1. Start freeroam from a save with an opening shot. Confirm the first story-script termination releases
   the camera and player normally (look for `freeroam: script cameras off, player tasks cleared` once in `vimp.log`).
2. Then activate a resource camera **once**, not on every tick. Keep it on for 15 seconds while the story
   restarts. Compare against the same save and resource on the previous client. There should be no flicker or
   cut back to gameplay. Stop the resource camera and verify the gameplay camera returns normally.
3. Repeat without a camera resource: the opening shot should not stick or return. Record the save/build,
   clip and client log. If story threads did not restart, the repeated-termination case is inconclusive.

## Chat moderation

With two players, the `admin` and `chat` resources, and ACE rights for a moderator, verify `/mute` blocks the
target's ordinary chat while commands, voice and another player's chat still work. Verify `/unmute` restores chat.
Reconnect the target and verify its chat mute is gone. Repeat with an older compatible client. Custom resource
communication is not covered.

## Phase 0 — Network Transport & Scheduling (N1–N12)

| Id | `server.cfg` convar | Default | How to test | Pass criteria |
| --- | --- | --- | --- | --- |
| N1 | always on (`NET_BATCH`) | on | Join with 2+ players, inspect `net:` / `vimp-netbench` | Multi-item `REL_BATCH` & piggybacked ACKs; zero stalls |
| N2 | always on (retransmit timer, fast retransmit) | on | Test over lossy internet / `vimp-netbench --profile bad` | Lower event p99 and join time; zero stuck items |
| N3 | always on (`NET_QUANT`) | on | 2+ players driving & walking | ~29% lower `down_kbps`, no position jitter |
| N4 | removed (snapshot delta measured worse, see `docs/NETBENCH-PHASE0.md`) | - | - | - |
| N5 | always on; `set vimp_net_budget_kbps 256` tunes it | `512` | 32–64 bots + NPCs | Bandwidth stays near budget; near players stay smooth |
| N9 | `set vimp_delay_max_ms 700` | `400` | High-jitter/loss client | Lower `past_newest_%` and vehicle error |
| N10 | removed (congestion control measured worse, see `docs/NETBENCH-PHASE0.md`) | - | - | - |
| N11 | `set vimp_max_dgram_bytes 1200` | `1200` | Default MTU | No fragmentation |
| N12 | always on (`NET_TOKEN`) | on | Normal play + spoofed UDP packet | `spoof_dropped` increments on forged packet; normal play unaffected |

## Phase 1 — Cheap & Visible (S1–S8)

| Id | `server.cfg` convar | Default | 60 s log prefix | In-game test |
| --- | --- | --- | --- | --- |
| S1 | `set vimp_npc_outfit_ref 1` | `0` | `npcs:` | Already in develop; verify NPC copies match original clothes |
| S1b | `set vimp_player_outfit_ref 1` (off by default: `0`) | `1` | `outfit:` | Two players on NPC models (`SetPlayerModel`): each sees the other fully dressed, `outfit: player N: dressed from its outfit asset`; change clothes and the copy follows |
| S2/S3 | `set vimp_world on` | `on` | `world:` | Already in develop; verify `worldtime` and `worldweather` sync |
| S4 | always on | on | `objects:` | Break a street object; second player joins late and sees it broken. Walking around with nothing broken, the 60 s `objects:` line shows `sent 0` and the other game breaks nothing on its own. Walk 300 m away and back: the object is still broken |
| S5 | always on | on | `activity:` | A resource starts a scenario on the player (`TaskStartScenarioInPlaceHash`); the copy plays it where it stands and stops when the player leaves it. In a local build configured with CMake `-DVIMP_EXPERIMENTAL_HANDHELD_PHONE=ON` on both clients (off by default in release builds), open the phone on foot, change to camera, then close it. Watch from a second client, including re-entering scope with the phone already out, driving or dying while open, and clients without the experiment. Only the remote hand/pose should change, never the observer’s phone screen. The model and pose check cannot distinguish a replacement with both the identical model and identical pose |
| S6 | always on | on | `veh polish:` | Honk, toggle indicators, engine on remote car copy |
| D6 | always on | on | `veh polish:` | The driver honks: a short tap, then a long press. The others hear the copy's horn for as long as it is held (`ours: horn pressed` on the driver's side) |
| D15 | always on | on | `veh polish:` | In a convertible: lower the roof, then raise it. The others see the copy's roof go down and up (`roof lowered`, `roof raised`); a player who comes later sees it as it is. The driver's log says the roof states read (`convertible roof state`): 1 and 3 while it moves are what to confirm |
| D9 | always on | on | `veh polish:` | Drive with a radio station on, change it, turn it off and get out: next to the car the others hear the same station within a second, and nothing once it is off (`copy of vehicle N: radio on as its driver's (station X)`, `radio off`). A passenger hears the driver's station. Then one of the others takes the wheel: they can change the station and turn it off as in any car. |
| D12 | always on | on | `veh state:` | In your own car a client script runs `RollDownWindow(GetVehiclePedIsIn(PlayerPedId(), false), 0)`, then `RollUpWindow` the same. The others see the copy's window go down and up (`windows 0x01 rolled down`, `rolled up`), with no broken glass and its dents still there. With it down, shoot another window: only that one breaks. |
| D11 | always on | on | `veh polish:` | Hit a wall head on, then backwards, until a bumper comes off, and scrape a mirror off: the others see each fall from the car within a second (`copy of vehicle N: parts 0x0001 off as its owner's (1 taken off here)`). Someone who comes near later sees the car without them, with none lying beside it (`made so`). Repair the car: they are back in every game. |
| D14 | always on | on | `veh polish:` | Set a car on fire (shoot its tank, or a molotov) with its driver in it, then let it burn out or put it out. The others see the copy burn as long as the car does (`on fire as its driver's`, `fire out as its driver's`), and see it blow up with it. Check that the flames look like a car fire, not a small one: the intensity (1.0) is not confirmed |
| D1 (plate text) | HELLO_PLATES | on | `plates:` | A creates a Thrax with a plate and drives it. Compare the rendered text and getter on B. Change it on A, leave range on B, return and take the wheel. C joins late. All three should read the last value. Set another plate from the server, try changing it on B (false), then hand back to A. Check both parked and moving copies after preset application. Repeat with a second car of the same model and with a client without plate support. |
| D17 | always on | on | `veh polish:` | Drive a clean car off-road until it is dirty, then wash it. The others see the copy as dirty and as clean |
| D7 | always on | on | `veh polish:` | In a police car: siren on, then lights alone (sound off), then off. The others see and hear the copy's siren the same (`siren on with sound`, `on, lights alone`, `off`) |
| S7 | always on | on | `veh polish:` | Switch radio station as driver; verify station synced |
| S8 | always on | on | `veh polish:` | Lock/unlock doors, open hood/trunk; verify copy matches |

## Phase 2 — NPC Behavior & Handover (S9–S12)

> People and traffic (phases 2 and 3) need `set vimp_worldsync on`: it is off by default, and then nothing is shared.

| Id | `server.cfg` convar | Default | 60 s log prefix | In-game test |
| --- | --- | --- | --- | --- |
| S9 | `set vimp_worldsync on` | off | `npcs:` | Knock down or scare a shared NPC; remote copy reacts. With one player: `vimp-bot --synctest --lanes walk --center x,y,z --hit-people` hurts the people and animals within 60 m of there in turn, every 4 s; those near you must run, and the game must not stop |
| S10 | `set vimp_npc_handover on` | `off` | `npcs:` | Owner walks away or disconnects; nearby player takes over NPC without respawn |
| S11 | `set vimp_worldsync on` | off | `npcs:` | Two players walk into same crowd; verify no double-spawned identical peds |
| N2 | `set vimp_worldsync on` | off | `npcs:` | Two players, far apart, each with people around: walk together. The player with the higher id sees their own people go and the other's take their place (`npcs: player N shares people too and has the lower id`); count the people within 50 m on both screens: the same people, not twice as many. Walk apart again: each game fills its own area |
| S12 | `set vimp_worldsync on` | off | `npcs:` | NPC seated in shared vehicle appears seated in remote copy |

## Phase 3 — Shared Traffic (S13–S16)

> Handing people and cars over (S10, S12, S16) is not available for now, and its convars are ignored. With
> `vimp_worldsync` on, one game makes the cars where two players meet (T7).

| Id | `server.cfg` convar | Default | 60 s log prefix | In-game test |
| --- | --- | --- | --- | --- |
| S13 | `set vimp_worldsync on` (`set vimp_traffic_max 12`, `set vimp_traffic_radius 150` tune it) | off | `traffic:` | Driven ambient traffic shared up to `vimp_traffic_max`; its driver is seated in the copy when the driver is among the people shared (`vimp_npc_max`) |
| S14/S15 | `set vimp_worldsync on` (`set vimp_parked_max 16` tunes it) | off | `traffic:` | Parked cars shared up to `vimp_parked_max`; entering one matches existing entity |
| T3 | `set vimp_worldsync on` | off | `traffic:` | A gets into a parked car near B and drives off: B sees one car leave, none stays behind (`traffic: we got into parked car N we shared`). B gets into a parked car of A's: the server logs `a player's car now, no longer traffic`; B walks off and A, near it, takes it over like any player's car |
| T1/T2 | `set vimp_worldsync on` | off | `veh state: the street's` | At night A and B look at the same traffic car and the same parked car: same paint, same lights. B shoots a window and a tyre of a car A shares: they break in A's game, and A's log says `veh state: the street's vehicle N sent` |
| T7 | `set vimp_worldsync on` | off | `traffic:` | Two players, far apart, walk together on a street with parked cars and traffic. The higher id sees its own cars go and the other's take their place (`traffic: player N shares cars too and has the lower id`); no two cars on the same parking spot, no car twice on the road. Walk apart again: each game fills its own area |
| S16 | `set vimp_traffic_handover on` | `off` | `traffic:` | Owner drives away; nearby player takes over traffic vehicle |

## Phase 4 — Police & Crime (S17–S21)

| Id | `server.cfg` convar | Default | 60 s log prefix | In-game test |
| --- | --- | --- | --- | --- |
| S17/S20/S21 | always on | on | `crime:` | Gain wanted stars (`NODE_WANTED`): the others see as many on your name tag, one more as you get it, and none at once when you lose the police or die. Trigger car alarm / robbery / register loot; late joiner sees state, double-loot blocked |
| S18/S19/N9 | `set vimp_worldsync on` | off | `npcs:`, `shot:` | A provokes an armed person on a street B also sees: in B's game the copy raises its weapon and fires at who it fights, with flash and sound. Note whether B, standing in the line of fire, loses health |

## D1 — Vehicle tuning

1. Use two clients on the same game build. Check for `tuning: negotiated vehicle equipment`
   on both. Spawn a shared Banshee and wait for its owner to receive an equipment echo.
2. Fit a GT Wing, front splitter and multi-layer paint. Check the observer's geometry and
   `tuning: vehicle ... verified` message. Change the wing again, then remove it. Only the
   intended differences should remain, including the layers fitted by the game.
3. Keep the vehicle, change drivers, edit again and verify the former driver's copy. Leave
   streaming range and return. Reconnect while the vehicle is retained. A fresh copy must
   receive the latest kit without opening a shop. Test a second vehicle model alongside it.
4. With a visible dent and a broken window or tyre, repeat the stream-in. Check the base
   vehicle, tuning, deformation, then remaining damage. Check the plate and repeat after repair.
5. Connect an older peer. It must still receive the existing preset/paint state without
   tuning blobs. Check that a different routing bucket never receives the vehicle's equipment.
6. Click through 20 rims quickly in a menu: at most 3 changes a second, the last one stays, no crash.
7. From a server script call `SetVehicleTuningParts` with a wing, first with a driver, then on a parked
   car. Both players see it and `GetVehicleTuningParts` lists it. Take the wheel right after a call: the
   new driver's game fits it. Ask for an item of another model: the log says it was not fitted.

## Phase 5 — Player & Vehicle Polish (S22–S31)

| Id | `server.cfg` convar | Default | 60 s log prefix | In-game test |
| --- | --- | --- | --- | --- |
| S22 | always on | on | `polish:` | Reload weapon; remote copy plays reload |
| C16 | always on | on | `armour took` | Put on body armour, then let another player shoot you a few times. Your health does not drop until the armour is spent (`combat: hurt by player N: our armour took X of Y`); without armour every hit reaches your health as before |
| C5 | always on | on | `react:` | With three players: one shoots or punches another while you watch. The victim's copy cries out and flinches from the shooter's side (`react: ... cries, flinches`). Your own hits are not doubled: the copy you hit shows the game's own reaction, and no `react:` line follows |
| C7 | none | on | `melee: player` | Let another player punch you: you see their copy throw the same blows; your health drops only by their real hits; if their copy grabs you it lets go at once (`melee: we are grabbed`); with 60 health or less it only faces you |
| S23 | always on | on | `polish:` | Aim from a car; the copy leans out and aims at the same point (`TASK_DRIVE_BY`), stops when the player does, stays seated. Its shots are seen and heard from the car (`shot: ... fires from its car`) |
| L6–L8 | always on | on | `gear:` | The copy carries the player's weapons on its body; binoculars raised and a lit flashlight show; holding B on foot points |
| L12 | none (always on) | `on` | `look:` | Stand still and turn the camera left and right: the copy turns its head that way (not while aiming, in a vehicle, or with the camera behind you) |
| L14 | always on | on | `grime:` | Swim or stand in the rain, then get out: the other player sees your copy soaked, and drying as you do. Get hurt until your clothes show blood: your copy shows blood too (`grime: player N is bloody`); respawn or wash it off and the copy's blood goes. Run until your shirt is dark with sweat: your copy's is too (`its copy's sweat set to`). Dirt is not shared yet |
| L15 | always on | on | `unseen:` | In a resource: `SetEntityVisible(PlayerPedId(), false)`: the other player no longer sees you, the weapon in your hand or on your back, your name or your blip; with `true` all of it is back. `SetEntityAlpha(PlayerPedId(), 100, false)`: you are see-through for both; `ResetEntityAlpha` ends it. Hide, and let someone join: hidden for them too. Get in and out of a car and change character while hidden. The same calls on the car you drive: it goes and comes back for both; let the other player take its wheel while it is hidden, and show it from there. |
| W2 | always on | on | `grime:` | Walk into the fire of your own molotov: the other player sees you burn within a second, and stop burning when you do. `vimp.log` of the other says `grime: player N: its copy is set on fire` and `put out`. Without a game: `vimp-bot --scenario fire --server <ip:port>` ends with `fire: ok`. |
| W3 | always on | on | `effects:` | With the `/smoke` command of docs/CLIENT-API.md ("Particle effects") and an asset and effect of the game: the other player sees it on you and it goes with you, also who joins while it is there, and it ends for all when yours does (`effects: we have 1 looped ones going`, on the other `effects: player N's ... started`). `did not start` there: the effect is not in that asset. |
| F15 | always on | on | `teleport:` | Teleport (script, respawn): the copy appears there without sliding the way |
| R7 | always on | on | server log: `leave: ... left` | On a server with a resource page (`vimp-speedometer`), stand near the other player and close the game with Alt+F4, then from the Task Manager: each time your copy goes within a second or two and the server says `left`, not `timed out`. |
| F16 | always on | on | `slowmo:` | Caps Lock (the special ability), Shift or the weapon wheel never slow the game down in a session; the log says which button the game read (`Caps Lock down: ...`) and the keys down when the world slowed |
| #120 | `vimp_big_map_key`, `vimp_map_reveal` | not set: M, and no fog in a new game | `map:` | In a new game M opens the whole map with no fog, and M again closes it (`map: asked to close`, and no `map: still open` after it). `set vimp_big_map_key K` moves it to K, `none` turns it off. With `--save` the player's own fog stays. Measure the frame rate as the map opens |
| V6 | `set vimp_car_predict_ms 300` to tune it (`0`..`500`) | `300` | `car N: drawn` | Two players drive side by side at speed, then one pulls ahead, takes a bend and brakes hard. On each screen the other car is where its driver sees it (side by side is side by side, not a car length behind) and moves smoothly, with no lurch when a pose comes: `car N: drawn ... ms past its newest pose, ... ms behind the present` says about 0 ms behind on a normal line, and its steps eased in stay under a metre or two. Over a bad line (or a lost second) the car brakes to a stop, then is eased to where it is, not thrown there |
| S24–S26 | always on | on | `polish:` | Ride bike, boat, heli/plane with 2 players |
| F10 | always on | on | `stance:` | Get knocked down (a car, a blow, a fall that ragdolls you): the copy falls too and gets up when you do, where you are (`goes down (ragdoll)`, `is down`, `gets up`, `got up with the game's animation`). Out of a fast car it slides beside you (`slid for a while: ... pulled along`). It gets up beside you, not some metres off (`got up ...: 0.x m off now, y m glided`) |
| F9 | always on | on | `fall:` / `stance:` | Walk or run off a ledge or a roof (one storey, then higher): the copy falls from where you are and lands on its feet or rolls with you, not lying down (`falls: ...`, `its copy falls itself`, `lands (... s falling)`); if you ragdoll, it goes down with you. Your own log says `motion: ours falls` when your game tells the fall |
| S27 / D11 | always on | on | `deformation:` / `polish:` | [Test dents across ownership changes and reconnects](#vehicle-deformation-d11). Check detached parts separately. |
| S28 | always on | on | `polish:` | Held props / hair / overlays synced |
| S29 | always on | on | `polish:` | Drop under 30 % health; the copy walks injured (native unchecked: a fault turns it off and logs it) |
| F17 | none (always on) | `on` | `ladder:` | Climb a ladder up and down: the copy climbs it with the ladder animation, not walking in the air or jumping up it |
| F11 | always on | on | `dive:` / `stance:` | Swim, then dive and swim under water, stop, come up: the copy dives where you are, at your depth, swims or floats still with you (`dives: MotionState_Diving_*`, `its copy is under water, diving`), and treads water when you surface |
| S30 | always on | on | `polish:` / `boom:` | Throw grenade; projectile and explosion seen by both |
| S31 | always on | on | `polish:` / `stance:` | Jump: the copy free falls (`TASK_SKY_DIVE`); open the chute: it opens its own (`TASK_PARACHUTE`); it lands and walks again |
| F13 | always on | on | `cover:` | Take cover behind a wall and a car, move along it, aim and shoot from it, leave it: the copy takes cover where you did, comes up with its weapon while you aim or fire (`cover: ... aims from cover ...: its copy comes up`) and goes back down after. `cover:` says whether your own cover ran task 413 and whether the copy's took |
| L11 | always on | on | `voice: player N talks` | With the `voice` resource, two players face each other and one talks: the other sees the copy's mouth move while the voice is heard, and stop when it ends. Talk again with the copy respawned (die, rejoin). A `facial mood faulted` line means it turned itself off |

### Lines a player says (W11, N11)

With A and B within 20 m of each other:

1. A jumps, climbs a wall and takes a car from its driver: B hears A's copy grunt or speak at each, in the voice of its
   model, and once, not twice. `vimp.log` of B has a `speech: player ... says context` line for each.
2. A walks 60 m away and does it again: B hears nothing.
3. With shared people (`vimp_worldsync` on), B hears the ones A's game runs talk as they pass.

### What a server script does to a player

With a resource whose commands call these on the server, for the player who types them:

1. `SetEntityCoords(ped, x, y, z)` 20 m away: you are there at once. 3 km away: you are there, still for 1.5 s, and do
   not fall through the ground. From a car: note whether you leave it. The others see you at the new place.
2. `SetEntityHeading(ped, 0.0)` turns you.
3. `FreezeEntityPosition(ped, true)`: you cannot walk, also after `SetPlayerModel`; `false`, or leaving the server, frees
   you.
4. `SetPlayerWantedLevel(id, 3)`: 3 stars. Then `1`: they go and 1 comes back within a second or two. Then
   `ClearPlayerWantedLevel(id)`: none. `vimp.log` has an `order:` line for each.
5. `SetEntityCoords(GetVehiclePedIsIn(ped), x, y, z)` at the wheel with a passenger, 20 m and 3 km away: both go with
   the car, it does not fall through the ground, and it drives on after 1.5 s. With no one in it, 1 km away: it is there,
   on its wheels, when you arrive. `SetEntityHeading` turns it.
6. `GiveWeaponToPed(ped, weapon, 60)` with a `WEAPONSPEC_...` name: it is in the weapon wheel with 60 rounds, and the
   others see it once it is in your hand. The same from a `playerJoining` handler: you have it once you are in the
   game. `RemoveWeaponFromPed(ped, weapon)` takes it from the wheel and the hand, in the others' games too.
7. With body armour on and damaged, `SetPedArmour(ped, 100)`: the bar is full, and `0` empties it. With none on, nothing
   changes. `vimp.log` says how many pieces are worn.

### Vehicle deformation (D11)

1. Connect A and B without a damage or garage resource. Drive a car so it has a network ID. Park a second
   car of the same model nearby. Have A dent one corner of the first car. B should see the same corner change
   and the second car stay intact. Leave both still and check that unchanged geometry stops sending.
2. Move B out of streaming range. Have A dent a different corner. Bring B back and check both dents.
   Repeat with B reconnecting and with a late joiner. A player in another routing bucket should receive no update.
3. Give B the wheel. The dents should survive the handover. Have B add another dent and check it on A's screen.
   Let both players disconnect after the update reaches the server. Keep the server running. Rejoin within the
   vehicle retention window and return to the same car. Its shape should return without any script.
4. Delete the vehicle and create a fresh one of the same model. No previous dent should carry over.
   Check that a peer without `HELLO_DEFORMATION` can still drive and see the ordinary vehicle state.
5. Test a garage separately. Save `GetVehicleDeformationData` before shutting down the server. After restarting,
   restore those bytes once with `SetVehicleDeformationData` on a fresh vehicle of the same model and verify the
   result on another client. Try a truncated record, a different model and a vehicle controlled by another player.
   Each rejected write should leave the target unchanged.

## Phase 6 — Stability & Diagnostics (S32–S34)

- **S32**: `cargo test -p vimp-server --test sim soak_one_hour_keeps_counters_bounded` passes (1 simulated hour, bounded queues & tables).
- **S33**: 32- and 64-player runs verified in `docs/NETBENCH-PHASE0.md`.
- **S34**: Set `set vimp_sync_scoreboard on` in `server.cfg` and press **F4** in game (`scoreboard_key` in `vimp.ini`, default `F4`) to log a live `scoreboard(F4):` summary of RTT, remotes, vehicles, NPCs, traffic, objects, and crime state.

### R6 — Scripted visibility ranges

With the default range, place A and B 550 m apart in the same bucket. Log `playerEnteredScope` and
`playerLeftScope` on the server. Run each call separately, waiting for the scope change before the next.

1. `SetPlayerCullingRadius(a, 700.0)` brings B into A's scope only.
2. `SetEntityDistanceCullingRadius(GetPlayerPed(b), 150.0)` takes B out again.
3. Reset B's entity radius to `0.0` and check that B returns to A's scope.
4. Reset A's player radius to `0.0` and check that B leaves. A stays outside B's scope throughout.

## Phase 7 — Global Player Map Blips (S35)

Keep the feature off unless the server intentionally shares every live player's position with every participating
client. With two players and `ensure playerblips`, set `Config.Global = true` in `resources/playerblips/config.lua` and `restart playerblips`; put the players farther apart than
`vimp_range` and verify each sees a coordinate blip for the other. Walk into and back out of range and verify the
marker changes between the coordinate blip and the nearby-copy blip without duplication. Kill/respawn, disconnect,
and stop/restart `playerblips`; verify dead, stale, departed, and disabled-resource markers disappear. Check
`vimp.log` for the 60-second `blips: global summary` counters and zero errors. Repeat with an older client: it must
not receive `GLOBAL_BLIPS` datagrams. This game-level test remains required before enabling the convar by default.

### Game events for scripts (`gameEventTriggered`)

With A, B and C near each other, run in every game a resource that prints `name` and `json.encode(args)` in a
`gameEventTriggered` handler ([CLIENT-API.md](CLIENT-API.md#game-events)).

1. A shoots B once: A, B and C each print one `CEventNetworkEntityDamage` with B's ped, A's ped, `[6]` 0 and the weapon.
2. A kills B: `[6]` is 1 once in each game, with A as the attacker. The same with fists (`[12]` 1) and with a car (`[7]` 0).
3. B falls to their death: B prints it, and A and C print one with attacker `-1`.
4. A hits and kills a person near them, first one A's game runs, then one B's game runs: A is the attacker both times.
5. B gets into a vehicle as the driver, then as a passenger: each game prints one `CEventNetworkPlayerEnteredVehicle`.
6. `vimp.log` has a `gameevents: told of` line within a minute, with 0 faults. Stop the resource: no more lines.
