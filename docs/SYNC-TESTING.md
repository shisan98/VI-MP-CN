# Test the sync yourself

Anyone who can play VI:MP can help with this, without writing code. The question is always the same: **does what one
player does look the same on another player's screen?** The other player is a bot that repeats one action (part A and
B) or a friend (part C). A **copy** is another player's character or car as your game draws it.

Every situation has an ID (F7, C2, V1...) and a state in [SYNC-STATUS.md](SYNC-STATUS.md), the list behind
[vimp.app/status](https://vimp.app/status). The ones marked *Untested* and *Partial* need eyes the most.

You do not have to do everything: **one round, well looked at, is a useful report.**

- [Get ready](#get-ready)
- [Part A: without the game](#part-a-without-the-game)
- [Part B: in the game, with bots](#part-b-in-the-game-with-bots)
- [Part C: with another person](#part-c-with-another-person)
- [What to write down](#what-to-write-down)
- [Send your results](#send-your-results)
- [With an AI assistant](#with-an-ai-assistant)

## Get ready

1. Take the `VI-MP-v<version>-windows-x64.zip` of the newest beta from
   [Releases](https://github.com/VI-MP/VI-MP/releases) and unzip it in a new folder. It has everything this page
   uses. No `server\sync-test.cfg` in it? That version is too old (0.3.9-beta.2 and before): take a newer one.
2. Open `vimp.exe` once and finish the quick setup ([PLAYING.md](PLAYING.md)). Back up your saves.
3. Run `.\vimp.exe config auto_update notify`, so the version does not change halfway (`auto` puts it back): the game,
   the server and the bots must be the same one.
4. Run the commands on this page in PowerShell, from the folder of `vimp.exe`.

The server of this page listens on `127.0.0.1`: only your own PC can join, and it is not in the public list. Do not
run the bots against someone else's server.

## Part A: without the game

Two minutes, and it needs no game. It checks that the data arrives, not how it looks.

Terminal 1:

    .\vimp-server.exe --bind 127.0.0.1:7788 --max 64

Terminal 2:

    .\vimp-bot.exe --server 127.0.0.1:7788 --synctest --check

It must end with every lane passing (`check: 53 of 53 lanes pass`; the number grows with new lanes). Then, one at a time:

    .\vimp-bot.exe --scenario ride --server 127.0.0.1:7788

and the same with `indoors`, `stun`, `blast`, `ram`, `props`, `tow`, `fuel`, `emote` and `objects`. Each ends with
`<name>: ok`. Close this server when you are done.

## Part B: in the game, with bots

Terminal 1, the server (leave it open):

    .\vimp-server.exe --cfg server\sync-test.cfg --bind 127.0.0.1:7788

Terminal 2, the bots of a round:

    .\vimp-bot.exe --server 127.0.0.1:7788 --synctest --lanes jump,runjump

Terminal 3, the game:

    .\vimp.exe play 127.0.0.1:7788 --vimp sync_stats=1

About 15 seconds after you join you are taken to an airport runway and the bots line up in front of you. If not, type
`/synctest` in the chat (`Enter`), on foot. The name over each bot says what it does.

To check clothes, `--copy-look <your name>` dresses the bots as you are dressed, and again each time you change. Put one
next to you and compare the two:

    .\vimp-bot.exe --server 127.0.0.1:7788 --count 1 --radius 0 --speed 0 --center <x>,<y>,<z> --copy-look <your name>

To be fought yourself, `--fights <your name>` sends the fighting lanes (`melee`, `brawl`, `rival`, `grab`) at you instead of
at each other:

    .\vimp-bot.exe --server 127.0.0.1:7788 --synctest --lanes brawl --fights <your name>

Stand still in front of it: you lose health, and the bot must not.

**Keep the game open between rounds:** stop the bots with Ctrl+C, wait until they are gone and start the next ones.
Watch each round for at least 2 minutes, from 8 to 15 m, with the bots on screen: the game may stop animating what the
camera does not see.

| Round | `--lanes` | IDs | What to look at |
|---|---|---|---|
| B1 | `jump,runjump` | F7 | Both feet leave the ground, it lands where it took off and does not run forward. Watch 12 jumps |
| B2 | `turn,crouch,injured,teleport` | F1, F5, F14, F15 | Turns without moving; stays down while crouched; limps; a teleport does not draw the way there |
| B3 | `climb,cover` | F8, F13 | Climbs the car with an animation; takes cover behind it, shoots and leaves |
| B4 | `fall,ragdoll,chute` | F9, F10, F12 | Falls without walking on air; lies down and gets up; the parachute opens |
| B5 | `swim` | F11 | Type `/synctest water`. Swims, neither walking on the water nor sinking |
| B6 | `aim,swap,rifle` | C1, L5, L6 | Aims where it should; changes weapon in time; the rifle goes back on its back |
| B7 | `shoot,crouchshoot,strafeshoot,reload` | C2, C3, C8 | Every shot has its animation, flash and sound; it does not stand up to shoot from a crouch; the reload is seen |
| B8 | `throw` | C9 | The arm goes up, the grenade leaves the hand, one explosion only, about 12 m away |
| B9 | `duel,victim` | C4, C5, C6 | Reacts to each shot, dies at the last one and is back 4 s later. Do not judge the clothes after it comes back |
| B10 | `carride,jumpout,park` | V1, V4, V9, V10 | Gets in and out with an animation; jumps out of the moving car and rolls; the parked car does not shake |
| B11 | `gunner,driveby` | V7, V8, C11 | Each stays in its seat; they lean out with a weapon and shoot |
| B12 | `walk,run,sprint,gait,stopturn` | F2, F3 | The legs match the speed; it brakes and turns at the ends without sliding or snapping |
| B13 | `melee,shoot`, then `brawl,rival`, then `grab,held` | C7 | The blows land on the other one, who reacts; nobody is pulled across the ground |
| B14 | `car,drift,burnout` | V5 | Smooth on straights and in bends; wheels on the ground; the burnout smokes and stays in place |
| B15 | `doors,lights,hazards,ambulance,engine` | D2, D4, D5, D6, D7, D8 | Doors, lights, indicators, siren and horn do what they should and stop |
| B16 | `vehhealth,detach,tyrewindow,dirt` | D10, D11, D12, D17 | Damage appears and goes with the repair |
| B17 | `--suite crowd --count 40` instead of `--lanes` | Q9 | Your FPS before and with the bots; how many move in jumps |
| B18 | `walk,run,shoot,car` with your game limited to about 20 FPS | Q7 | What gets worse compared with your usual FPS |
| B19 | `emote,pose,wave,hands` | L9 | Each animation begins and ends without a jump and goes on until its bot stops it; `wave` greets while its legs walk; `hands` keeps its hands up for 25 s |
| B20 | `carry,carried` | I4 | The one carried goes along with the one who carries it, without trailing or pushing it, and walks back once let go |

`swim` goes alone. These pairs always go together: `duel,victim`, `brawl,rival`, `grab,held`, `carry,carried`, `gunner,driveby` and
`melee,shoot`. `vimp-bot --list-lanes` prints every lane; [SYNC-TEST-CHECKLIST.md](SYNC-TEST-CHECKLIST.md) says in
more detail what each one must show.

## Part C: with another person

Both with the same version. On the same network, start the server with `--bind 0.0.0.0:7788` instead and the other
person joins your PC's local IP. Over the internet use a VPN such as Tailscale, so that no router port is opened. Close
the server when you finish.

VI:MP itself has no commands to make vehicles or weapons. For most of these rounds the server needs a trainer resource:
put it in `server\resources` and add its `ensure` line at the end of `server\sync-test.cfg`.

One does the action, the other watches and records; then change places.

| Round | IDs | What to do |
|---|---|---|
| C1 | F17, X6 | One drives a pickup; the other stands on its bed or roof and walks |
| C2 | F16 | Go in and out of a shop twice; then go in together |
| C3 | F4 | Stairs and slopes, walking and running |
| C4 | C10, X8 | A rocket launcher near a car and near a player |
| C5 | C16, C17 | Damage with body armour; the stun gun from less than 15 m |
| C6 | X1, X2, V14 | Two driven cars crash; hit the other's parked car; push a stopped car |
| C7 | X3, X5, C14 | Run the other over slowly and fast; push them on foot |
| C8 | V13 | Hook a trailer, drive, change driver, unhook it |
| C9 | K1 | Motorbike and bicycle: bends, kerbs, wheelies |
| C10 | K2, K3 | Boat and jet ski: waves, turns, running aground |
| C11 | K4, K5, K6 | Helicopter and plane: take off, land, jump out with a parachute |
| C12 | W4, W6, X7 | Break a street light, knock over cones and bins; the other goes 500 m away and comes back |
| C13 | R2 | Die in a car, on a motorbike, in the water and in the air |
| C14 | R8, Q5 | Alt+Tab and pause for 30 s, on foot and driving; lose the network for 2 s |
| C15 | L7, L8, L11 | Flashlight, pointing, talking on voice chat |

The game's own people and traffic (N and T) are off by default and are not part of this page.

## What to write down

One line per ID:

- **GOOD**: seen whole and right, at least 3 times.
- **BAD**: you saw it fail. Repeat it at least 3 times, and say what the player did, what the copy showed and how many
  times out of how many.
- **UNSURE**: you could not see it well, the setup failed or it happened only once. It is neither GOOD nor BAD.

Only what was seen on screen counts: a log that says something was sent does not prove it was seen. A short video or a
few screenshots of each BAD help the most. A GOOD on something *Untested* is as useful as a BAD.

With Python 3 and [`synctest_report.py`](../tools/synctest_report.py), a table with the measurements of a round:

    python synctest_report.py --since 15:10 --until 15:14 "<your game layer>\mods\vimp-<your name>.log"

It says where to look; what was seen decides. The table has only bot names and numbers, so it can be shared as it is.
**Copy the log before you open the game again.**

## Send your results

Open a [sync test report](https://github.com/VI-MP/VI-MP/issues/new?template=sync_test.yml). One report can hold
several rounds. A security problem never goes there: see [SECURITY.md](SECURITY.md).

**The report is public, so look at everything before you send it:**

- **Do not attach the whole log or the diagnostics zip.** They can hold your Windows user name, IP addresses, the chat
  and other players' names. This prints only the lines about the bots; paste the ones of the minute that failed:

      Select-String -Path "<the log>" -Pattern '\(sync-' | ForEach-Object Line

- In part C, replace the other person's name and any IP with something like `player B`, and ask them before you share
  a video with their name or voice.
- In screenshots and videos, check the chat, the player list, notifications and other windows.
- Never send passwords, `.key` files, `license.key`, your own `server.cfg`, saves or game files.

## With an AI assistant

An assistant that can run commands on your PC can do the setup, change the bots and fill in the report. Give it this:

> Help me test the sync of VI:MP on my PC. Read https://github.com/VI-MP/VI-MP/blob/develop/docs/SYNC-TESTING.md in
> full first and follow it. I want to do round B1. Tell me what is missing before you start, and ask me before you
> download or install anything or change a setting. Use only the private server on 127.0.0.1. Never send keys to the
> game while I am using the PC, and check that the game is the window in front first. If you can see the game, take
> several captures in a row of each action; if not, tell me what to look at and ask me what I saw. Mark GOOD, BAD or
> UNSURE from what was seen, never from the log alone. Do not post anything: write the report, take out my Windows
> user name, IP addresses, chat and other players' names, and show it to me.

You are the one who sends it: read it first, and say in it that an assistant helped.
