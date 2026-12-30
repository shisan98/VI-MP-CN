# The F8 console

VI:MP has a console in the game, like FiveM's. Press **F8** to open it and F8 or Esc to close it. While it is open,
the game gets no keys, and the console uses the mouse while it has the foreground. `console_key` (the launcher's Settings, Keys, or F2) picks another key; `console=0` turns it off.

F8 is also VODKA's vehicle camera under larp. The console hides its key from the game layer, both where the layer asks
for it and in the messages of the game's window, so F8 only opens the console. The keys typed in the open console do not
reach the layer's hotkeys either.

## What it shows

It looks like FiveM's: a menu bar across the top, white fixed-width text (Consolas) over a see-through dark panel, and
the entry line at the bottom. F8 shows typed commands and their responses by default. **Tools → Show client log** adds
the recent `vimp.log` stream, including raw warnings and browser errors. This is a view only:
`vimp.log` is written in full whether the option is on or off. PgUp and PgDn scroll; Ctrl+L
clears the F8 history, not the file.

## Menu bar

Click a menu, or press **Ctrl+M** and use the arrow keys and **Enter**. With one open, pointing at another opens it.
**Esc** or a click outside closes the menu before the console. Typing another key returns to the command prompt.

An option has a box, filled while it is on. On the right, each entry shows the command that does the same. One that needs
more words, such as `connect`, is put on the entry line for you to finish.

| Menu | Actions |
|---|---|
| **Overlays** | Turn on or off the FPS counter, the performance strip, the performance graphs, the network graphs and the resource monitor. |
| **Launch** | Connect to a server, disconnect, or check network latency. |
| **Quit** | **Quit game…** opens a confirmation with **Cancel** selected by default. |
| **Tools** | Open NUI DevTools, record a native NUI performance trace, record scripts with the profiler and view it, show the client log or open it in the Windows text editor, filter the lines, clear the console or list commands. |
| **Game** | Turn on or off the debug overlay and prompt logging, list or add key binds, or list the settings. |

Menu actions use the same local dispatcher as typed commands. A server that restricts NUI DevTools or server-side
resource metrics still enforces those permissions. The menu bar does not add a remote debugger, a new launch
system, or FiveM's arbitrary developer-menu registration API.

For an in-game check, test keyboard and mouse at 100% and 150% display scaling in a window and in borderless mode;
try pressing the mouse in one row and releasing in another, Alt+Tab during a click, and Cancel in the quit menu.
Verify that clicking does not turn the camera or fire, that game input returns once F8 closes, and that a server
which denies DevTools denies the menu action too.

A line picked with Ctrl+Up shows its time on the right. A long line goes on over several rows, and an error shows its whole stack. A line can have up
to 16,384 characters here, and vimp.log keeps the first 4,096.

What a resource prints (`[resource] ...`) takes its colour from how it starts: `error` is red and `warning` amber, so a
line that only talks about an error stays plain. `^0` to `^9` colour the text after them, as in FiveM: `^1` red, `^2`
green, `^3` yellow, `^4` blue, `^5` light blue, `^6` purple, `^8` dark red, `^9` pink, `^0` and `^7` white. In JavaScript and in a page, `console.error` is red and `console.warn` amber. The `console` of the
pages is shown too, as `nui: [resource] ...`: at most 20 lines and 20 errors every 2 seconds per page.

## Filtering and copying

| Key | What it does |
|---|---|
| Ctrl+F | filters while you type: only the lines with all these words, in any case. Enter keeps the filter and goes back to the commands, Esc takes it away |
| Ctrl+E | only the errors, then the errors and the warnings, then every line |
| Ctrl+Up, Ctrl+Down | picks a line, or a value of an open object |
| Enter | opens or closes the object picked, when you have typed nothing |
| Ctrl+C | copies the line or the value picked, whole (or the text selected in the line you type) |

The right of the menu bar says what it filters and how many lines match. `filter` does the same as a command:
`filter errors shop` shows the errors with "shop", and `filter` alone shows every line.

## Objects and arrays

A line with an object or an array has an arrow. It shows a short version until you open it: Ctrl+Up to pick the line,
Enter to open it, Ctrl+Down to go into it, and Enter again on a value with an arrow of its own.

| In | How to print one |
|---|---|
| Lua | `print('Test object:', json.encode(t))` |
| JavaScript, and a page | `console.log('Test object:', object)` |

The console reads the text of the line, so any line with JSON works, from C# too. A very large object stops after about
12,000 characters and says how many entries are left out.

## Commands

Type `help` for the list and `help <command>` for one. Tab completes a command; Up and Down bring back the lines you
typed.

| Command | What it does |
|---|---|
| `help [command]` | the commands and how to use them |
| `clear` | empties the console |
| `console_log [0 \| 1 \| toggle]` | reports or changes whether F8 shows the raw client log; does not affect the file |
| `open_log` | opens the local client log as text |
| `voicemute <id>` / `voiceunmute <id>` | silence or restore that player for yourself (see [Voice](VOICE.md#personal-mute)); never sent to the server |
| `filter [errors \| warnings] [text]` | only the lines with these words; alone, every line (see above) |
| `resmon [0 \| 1]` | shows or hides what each resource takes (see below) |
| `profiler record <frames>` | records what each resource's scripts run, frame by frame; `profiler view` opens it (see below) |
| `nui_status` | shows local helper state, registered page counts, shared-surface announcement and in-frame submission count; does not measure visible pixels |
| `nui_devtools` | opens the active Chromium backend's DevTools for resource pages (NUI). On a server with `setr vimp_nui_devtools off`, only for a player its access lists allow `vimp.nui_devtools` |
| `nui_profile` | starts or stops a 15-second native NUI timing trace, saved locally to `%LOCALAPPDATA%\ViMP\nui-traces`; unavailable when the server disables NUI diagnostics |
| `settings` | the settings you can change here, with their values |
| `cmdlist` | every command: the console's, the chat's, the client resources' and the server's |
| `connect <address[:port]>` | restarts the game on that server; port 7788 if you give none. A `vimp://` link works too. A server with a password has to be joined from the VI:MP window |
| `disconnect` | leaves the server and stays in the game |
| `bind`, `unbind`, `exec` | run commands with a key, or from a file (see [Key binds](#key-binds)) |
| `say <text>` | a chat line; `say /kick 3` is a server command |
| `quit` | closes the game |

**Settings.** `debug`, `prompt_debug`, `fps` (or `cl_drawfps`), `cl_drawperf`, `perfgraph`, `netgraph`, `tag_range`, `ui_scale`. The name
alone says the value, and turns an on/off one over (`debug` turns debug mode on or off). With a value it sets it:
`tag_range 80`. A change lasts until the game closes; vimp.ini keeps the value for the next time.

**Test commands.** `ents`, `mark <text>`, `clearworld [peds | cars]`, `tasks`, `scripts [kill <name>]`, `controls`.
They need debug on (`debug 1`), and a server that allows them: one on your own PC, or one with
`vimp_dev_tools on` ([SERVER-API.md](SERVER-API.md)). Elsewhere the debug panel shows your own game and connection, not
the other players. Until 0.3.0-beta.5 they were chat commands with `/`; the chat now says where they
went.

**The rest.** The chat's own commands (`players`, `id`, `pos`, `tp`, `time`, `kill`, `ping`) work here without the
slash. So do the commands the server's client scripts register (`RegisterCommand`). Anything else goes to the server
as `/<line>`, as if typed in the chat.

## Key binds

The commands are FiveM's:

```
bind keyboard "F3" "me waves"
bind mouse_button "mouse_extrabtn1" "do test"
unbind keyboard "F3"
bind
```

- `bind <mapper> <key> <command>` runs the command each time you press the key. A key can have several; `unbind` takes
  all of them away, and `bind` alone lists them.
- The mapper is `keyboard` or `mouse_button`. The keys have FiveM's names (`F3`, `ADD`, `NUMPAD1`, `LMENU`,
  `MOUSE_LEFT`, `MOUSE_EXTRABTN1`...). The mouse wheel, `MOUSE_EXTRABTN3` to `5` and pads are not supported, and
  `NUMPADENTER` is not told apart from `RETURN`.
- `a; b` runs two commands. `+name` runs on the press, and `-name` when you let go.
- A bound key still does what it does in the game. Binds wait while the chat, this console, the settings menu or a page
  has the keyboard.
- They are kept in `vimp-console\binds.cfg`, in `%APPDATA%\ViMP\client`, for the next time.

`exec mine.cfg` runs the commands of `vimp-console\mine.cfg`, one a line (`#` and `//` start a comment). It only opens
`.cfg` files of that folder. As at the prompt, a command nobody knows here goes to the server.

## Performance and network overlays

As FiveM's. Each is off until you turn it on from F8 (its name, or the Overlays menu), stays with the console closed,
and is off again the next time the game starts.

- `cl_drawperf`: a strip in the top left corner with FPS, ping, packet loss, CPU, GPU, GPU temperature and video
  memory. It hides while the console is open over it.
- `perfgraph`: the last minute of FPS, CPU, GPU, GPU temperature and video memory.
- `netgraph`: the last minute of ping, jitter, packet loss, and what comes in and goes out (KB and packets a second,
  voice included).

Where the numbers come from:

- **Ping** is the best of the last answers, as an answer waits for the game's next frame before it is read.
- **Packet loss** is of the round trip: the share of the pings of the last 20 seconds that got no answer within 2
  seconds. While the strip or `netgraph` is on, the client pings five times a second instead of once. It shows `-`
  for the first seconds and while you are not in a server.
- **CPU and GPU** are Windows' own counters, as in the Task Manager: the whole processor, and the busiest engine of
  the graphics card the game draws on, for all programs. Video memory is also what all programs use on that card.
- **GPU temperature** is what the display driver tells Windows. A `-` means that the driver does not give it.

They are read twice a second on a thread of their own, only while an overlay is on.

## resmon

`resmon` shows a panel on the right, also with the console closed:

- **This game:** each client resource, the milliseconds its Lua takes per frame (average over the last second), its
  longest call in that second, and the memory of its Lua state.
- **Server:** the same per server resource, in milliseconds per second. The server only answers players its access
  lists allow `command.resmon` (`add_ace group.admin command allow` covers it); for others the panel says it is for
  admins. An older server does not answer.

A call from one resource into another (an export, an event) counts for both: the caller waited for it.

The server's own console has `resmon` too.

## profiler

`resmon` says which resource is slow; `profiler` says what in it. It records every call into a resource's scripts with
FiveM's commands, in the game (F8) and in the server's own console, where a frame is a server tick:

| Command | What it does |
|---|---|
| `profiler record <frames>` | records so many frames and stops by itself. 200 to 500 is a good start |
| `profiler record start`, `profiler record stop` | records until you stop it |
| `profiler nui [seconds]` | client only: records the Windows in-frame NUI compositor for 1–60 seconds (10 by default); use the same stop, view and save commands |
| `profiler resource <name> [frames]` | records only what that resource runs |
| `profiler status` | whether it records, and how much it holds |
| `profiler view [name]` | shows the recording, or a saved one, as a page: in the game it opens in your browser, the server writes the file and says where |
| `profiler save <name>` (or `saveJSON`) | keeps it as `<name>.json` |

Files go to `%LOCALAPPDATA%\ViMP\profiles` in the game and to `profiles` beside `server.cfg` on the server. The page
works without a network: the script time of each frame, the calls of the frame you pick, and the resources, threads
and handlers that took the most. The `.json` is Chrome's trace format, which <https://ui.perfetto.dev> and
`chrome://tracing` open too.

What a recording shows:

- **Calls**, with the resource in brackets: `tick (chat)`, `event [chat:addMessage] (chat)`, `command [car] (admin)`,
  `NUI callback [close] (menu)`, `export [pay] from shop (bank)`, `load [client.lua] (shop)`.
- **Threads and handlers** inside them, by where their function was written: `shop/client.lua:12`.
- **Scopes of your own**, in Lua, JavaScript or C#: `ProfilerEnterScope('find the nearest shop')` before the work and
  `ProfilerExitScope()` after it. A scope still open when its thread waits ends there. `ProfilerIsRecording()` tells
  whether one is being recorded.

A resource that calls another one waits for it, so both have that time. It does not show each Lua function: use scopes
to look closer. JavaScript and C# show as calls into the runtimes, not as per-function CPU samples. On the server,
JavaScript's `setTick` callbacks also show individual scopes labeled by the ID returned from `setTick` (e.g.
`setTick #3`), up to 1,024 per tick. They measure the callback until it returns, not an async continuation after
`await`. The server also reports whole-recording totals per resource for `setTimeout`, `setInterval` and
`setImmediate` callbacks in the viewer and the JSON's `otherData.jsTimers`. These are elapsed synchronous callback
times, including calls into the server, not CPU samples; they are not placed on the frame timeline. Collection starts
when Node receives the start request after a recorded frame begins (or on a later frame if Node starts later) and ends
when Node receives the stop request. It is limited to 1,024 resource/type groups; the viewer reports omitted callbacks.
Timers registered through Node modules, promises and async continuations are not included in the timer totals.
Callbacks still executing when Node processes a stop are omitted. This detail is collected only while recording.
`resmon` also counts timer callbacks. A recording ends by itself at 300,000 calls. It holds resource, file, event and
command names, never what was sent.

On the server, `profiler record` also reports an **unattributed Node-wide** count and elapsed time for promise
continuations in the viewer and `otherData.jsPromises`. This includes Node's own work, not just resources; durations
are inclusive and may overlap with other measurements. It is not a CPU sample or part of the frame timeline. Only
promises created after Node receives the recording start are tracked; work still running at stop is omitted. At most
8,192 promises are tracked at once, and `omitted` counts promise resources not tracked when that limit is reached,
not necessarily executed callbacks. Even settled promises can occupy slots until Node reports their destruction.
No names or values are recorded. The hooks are disabled outside recording.
`profiler resource` does not collect these totals: resources share Node and pass functions across boundaries, so
attributing a continuation to its registering resource could charge the wrong one.

## Local read-only health

Start the process with `--health-port 17990` to let a monitor **on the same host/container** read a small JSON snapshot:

```sh
curl -sS http://127.0.0.1:17990/healthz
```

The extra TCP listener is off by default. It binds only to IPv4 loopback, not the game port or the public
`/info.json`, `/dynamic.json` or `/players.json` listener. It accepts only a GET to that exact path, using the
numeric loopback address and port as the Host header. It does not accept a console command or expose player
identifiers, names, resource names, addresses, config, trace contents or files. It does not enable CORS.
Do not port-forward or publish the health listener via a reverse proxy; any process with access to that
loopback network can read the aggregate snapshot.

Before rollout, run `vimp-server check --json --health-port 17990` with the same `--bind` and `--cfg` options
as startup. The `health` bind status, present only with that flag, reports loopback port conflicts (including
the public TCP listener) and contributes to the exit status. The check does not start a health server.

The snapshot's `schema: 1` includes server uptime and sample age in milliseconds, player count/capacity,
entity count, configured tick rate, and peak tick lateness in microseconds over the last sampling window.
With scripts enabled it adds total script time per second, longest script call, Lua memory, resource count
and whether the profiler is recording, without starting a recording or collecting its contents.

Samples update once a second from the game loop. `starting` and `stale` (no new sample for three seconds)
return HTTP 503; monitor requests are served independently of game ticks. `degraded` returns HTTP 200 when
the previous sampling window ended with at least one nominal tick of delay; it is a performance hint, not
a liveness failure. `ok` means fresh and below that threshold, not that a client has joined or been tested.
