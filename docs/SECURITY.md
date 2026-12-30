# Security and trust

VI:MP is a game mod: a launcher (`vimp.exe`) puts a plugin into a game, and the game then talks to a server over
the network. Antivirus programs and Windows SmartScreen are suspicious of exactly that kind of program, so this page
says what VI:MP does on your PC, what it never does, why a warning may still appear, and how to check that the
files you downloaded are the ones built from this repository.

Everything below is checked against the source; file references are to this repository.

## What VI:MP does on your PC

### Programs that run

| Program | Started by | Window | Why |
|---|---|---|---|
| `vimp.exe` (the window) | you | yes (WebView2) | server list, settings, hosting, updates (`cli/src/window.rs`) |
| `vimp.exe play` | the window, or you in a terminal | no (from the window) | puts the client into the game layer's `mods` folder and starts the layer (`cli/src/main.rs`) |
| `vimp.exe mods-guard` | `vimp play`, only when there was something else in `mods` to set aside | no | waits until the game closes, then puts `mods` back as it was; then exits. `vimp play` prints its pid and log path; it writes `mods-guard.log` beside `config.ini` (`cli/src/modguard.rs`) |
| the game layer (`larp.exe`, `vodka.exe`, `victory.exe`...) | `vimp play` | its own | the program that runs the game; VI:MP starts it the way its own launcher would (`cli/src/runtime.rs`) |
| `vimp.exe ingame` | `vimp.dll`, the first time you press F2 in the game | off the screen | the launcher's own page, drawn in the game ([below](#the-launchers-page-in-the-game)); it ends with the game (`cli/src/ingame.rs`, `client/launcherpage.cpp`) |
| `vimp.exe servers --public --tsv` | `vimp.dll`, inside the game (F2 > Servers) | no | reads the public list and asks each server for players and ping, prints them and exits (`cli/src/main.rs`, `client/lobby.h`) |
| `vimp.exe play <server> --after-pid <game>` | `vimp.dll`, when you pick a server in F2 | no | waits for that game to close, then starts it again on the server, as Connect does |
| `vimp.exe nui` | `vimp.dll`, inside the game | a transparent page over the game | shows a server resource's HTML page (Chromium from `nui-cef\`, or WebView2), talking to the game over a local-only socket (`cli/src/nui.rs`, `client/nui.cpp`). Once the game has ended it tells the server the player left (`cli/src/goodbye.rs`) |
| `vimp-server.exe` | the window's Host server screen, `vimp host`, or you | no (from the window) | the server you host; it stops when the window closes; output in `server.log` (`cli/src/window.rs`) |
| `curl.exe`, `tar.exe` (Windows' own, from System32) | the updater | no | download a release over HTTPS and unzip it; they run for seconds (`cli/src/update.rs`) |

Every program VI:MP starts is one of these, started with ordinary user rights.

### Files it writes

- **`%APPDATA%\ViMP\`** (or beside `vimp.exe` if a `config.ini` is there, a portable copy): `config.ini` (your
  settings), `mods-installed.txt` (what `vimp play` put into a game, so it can be taken out), `mods-guard.log`, and
  `server\` (the Host server screen's `server.cfg`, its `resources\` and `server.log`).
- **`%APPDATA%\ViMP\client\`**: what the client writes in the game, one folder for every game layer: `vimp.ini` (your
  in-game settings; never replaced; `nui_host` in it says where `vimp.exe` is), its logs (`vimp.log`,
  `vimp-host.log`...), what you answered to a page that asked for your microphone, and client resource key-value data,
  in a separate file for each configured server address and resource. Old unscoped files are left on disk but not
  imported automatically because they do not identify which server wrote them. `old\` holds the files of a second
  layer that lost to newer ones when VI:MP moved them here from the `mods` folders (`cli/src/clientdata.rs`).
- **`nui-cef\` beside `vimp.exe`**: Chromium for resource pages, downloaded once from this version's GitHub release and
  checked against the SHA-256 that came with the version ([UPDATES.md](UPDATES.md#chromium-for-resource-pages)).
- **`%LOCALAPPDATA%\ViMP\`**: `webview\`, `webview-ingame\`, `nui\` (WebView2's own data for the window, its page in the game and the
  resource pages) and
  `nui-cef\` (Chromium's), and
  for VIctory-family layers a `<family>\...\data` folder, made once from the layer's, because VIctory refuses data
  inside its own folder.
- **The game layer's folder**: `vimp.dll` in its `mods` folder, and nothing else there. It stays there after the game
  (install once), so the layer opened from its own launcher loads VI:MP too: offline, it opens no connection and
  changes nothing in the game until you pick a server in F2 (`client/lobby.h`). `vimp remove` takes it out. While a
  game started by VI:MP runs, everything else in `mods` (other mods, trainers, another multiplayer's client, folders)
  waits in `mods.vimp-saved` beside it: renamed, never copied, and put back afterwards. What the server says it
  allows stays (`allowMods`, `allowedFiles` in its `/info.json`): those are the player's own files, so a server cannot
  bring any in this way. With other mods there, `vimp.dll` too is there only while that game runs. In a custom layer's
  folder that is not called `mods` only known multiplayer clients are set aside, as `<name>.vimp-saved`. This is not an
  anti-cheat: a game opened from the
  layer's own launcher loads whatever is in `mods`, and code can get into a game in other ways.
  For a layer with no mods loader of its own, `vimp play` puts
  VI:MP's loader as `xinput1_4.dll` beside the layer's program. A foreign `xinput1_4.dll` is never overwritten:
  VI:MP refuses to start instead. `vimp-play-<name>.log` (the layer's output) goes in the layer's folder.
- **`%TEMP%\vimp-update\`**: an update's download, deleted after installing or when the check fails.
- **The folder `vimp.exe` is in**: an update replaces the release files there (the running ones are renamed to
  `<name>.old` and deleted at the next start). `config.ini`, `vimp.ini` and files already in `server\` are never
  replaced. `client.sha256` lists the SHA-256 of the client binaries the launcher copies into a game (see
  [Client file integrity](#client-file-integrity)).

### Network

- **Server list** (the window, `vimp servers`): small UDP "info" requests from a random local port to your saved
  servers, to ports 7700-7999 and 17900-17999 on `127.0.0.1`, and one broadcast on your local network to port 7788.
- **Playing**: the game (`vimp.dll`) talks UDP to the one server you connect to, voice chat included.
- **Hosting**: `vimp-server` listens on UDP and TCP (the TCP side answers FiveM-style `info.json`/`players.json`, and
  the pages of resources that call `SetHttpHandler`, which anyone who reaches the port can ask: see below)
  on `127.0.0.1:7788` by default, which only this PC can reach. It listens on `0.0.0.0` (every network) only when you
  choose "Who can join: Network and internet" on the Host server screen, pass `vimp host --lan`, or give an address with
  `--bind` / `endpoint_add_udp` in `server.cfg`. Windows Defender Firewall may then ask whether to allow it.
- **A resource's web requests** (`SetHttpHandler`, on the server's TCP port): the resource checks its callers itself, with
  a secret header or a signature and never by their IP. Behind a proxy (Cloudflare, Pterodactyl) `req.address` is the
  proxy's IP, the same for every visitor, and anyone can write an `X-Forwarded-For` header.
- **Resource pages**: `vimp.dll` listens on a random port on `127.0.0.1` only, for its own `vimp nui` window
  (`client/nui.cpp`). The launcher window serves its page from inside `vimp.exe` (`http://vimp.localhost`), not from
  a port.
- **Updates**: `https://updates.vimp.app/v1/...` to ask for the latest release (on Cloudflare, which sees your IP address
  as any site does), or `https://api.github.com/repos/VI-MP/VI-MP/releases...` when it does not answer, then the
  release's files from `https://github.com/VI-MP/VI-MP/releases/download/...` (GitHub redirects to its own
  download host). Versions made before the repo moved to the VI-MP organization ask `bcortezf/VI-MP`, which GitHub
  redirects there. A signed release may also come from `https://updates.vimp.app/download/...`. The request says `VI-MP-updater/<version>` as its user agent.

#### Public server list (masterlist)

This part applies only to versions that include the public server list (the Servers > Public tab and `sv_master`
in `server.cfg`); versions without it never contact the masterlist.

- **The launcher window** downloads the list with an HTTPS `GET https://masterlist.vimp.app/servers`, through
  Windows' own `curl.exe`, with `VI-MP-launcher/<version>` as its user agent and nothing else in the request
  (`cli/src/masterlist.rs`). It does so only while the Servers > Public tab is on screen: once when you open the
  tab, then again when the last try is a minute old, and on Refresh (at most every 5 seconds) (`fetch_public` in
  `cli/src/window.rs`). Like any web server, the masterlist sees the IP address the request comes from.
- **Who is online**: while the launcher window is open, on any tab, or a game it started is running, `vimp.exe` sends
  `POST https://masterlist.vimp.app/online` every 2 minutes with one field, `id`, so the launcher and vimp.app can show
  how many people have VI:MP open (`cli/src/online.rs`). The id is 32 random hex digits, made each time the window
  opens and never saved on your PC, so it does not say who you are nor link one day to the next. No name, server or
  file goes with it; the user agent is `VI-MP-launcher/<version>`, as above. The masterlist keeps the id in memory only,
  for 4 and a half minutes after the last request, and does not keep your IP address beside it (it uses it only to limit
  how often one address may call). Its code is public: `src/online.js` in VI-MP/masterlist.
- While the Public tab is open, it also asks every listed server (up to 500, IPv4 only) itself for its ping and
  player count, with the same small UDP "info" requests as for your saved servers, every few seconds (the same loop
  that refreshes the whole list). Those servers, run by other people, see your IP address too. When you leave the
  tab, those requests stop.
- `masterlist` in `config.ini` changes the address: another `https://` list, or a `file://` one, which keeps the
  window off the Internet for this. With either, the "who is online" request is not sent at all.

#### Resources (resources.vimp.app)

- The Resources tab asks `https://resources.vimp.app/api/catalog` (through `curl.exe`, as above) when you open it,
  on Refresh, and when the last list is 5 minutes old; opening a resource's window asks
  `/api/resources/<name>` for its README and screenshots (`cli/src/hub.rs`). Nothing is sent but the request.
- The page shows the resources' pictures straight from the hub. The launcher takes a picture only as
  `/media/<name>/<version>/<cover or shot-N>.<png, jpg or webp>` for that resource (`picture_path`), so it loads
  pictures from the hub and from no other address. A README is shown as text with simple formatting: its links are
  not opened and its pictures are left out.
- `resources_hub` in `config.ini` changes the address (another `https://` hub, or one on this PC).
- **A server you host** contacts the masterlist only with `sv_master 1` in `server.cfg`, which is off by default
  (`server/src/master.rs`). It then posts, at start and about once a minute (sooner, but no more than every
  15 seconds, if the masterlist asks for it), `https://masterlist.vimp.app/heartbeat` with exactly six fields:
  `name`, `port`, `players`, `max_players`, `version` and `locked` (whether it asks for a password), with
  `VI-MP-server/<version>` as its user agent. No user name, path or e-mail. The masterlist sees the server's public
  IP address and lists it, with those fields, for anyone to see. `sv_masterUrl` in `server.cfg` sends it to another
  `http(s)://` address instead.

#### Discord presence

- **What it is**: while the launcher is open, `vimp.exe` tells the Discord app on your own PC what to show on your
  profile, through Discord's local pipe (`\\.\pipe\discord-ipc-0`), not over the network (`cli/src/discord.rs`). It
  says: that you are in the launcher; or that you play, with the server's name, its players, how long, and a Join
  button to `https://vimp.app/join/<server address>`; or that you host a server, with its name. Discord then shows
  this to the people who can see your profile. To verify that the buttons open their links, view the profile from a second account.
- A server on a private or local address (`192.168.x.x`, `10.x.x.x`, `127.0.0.1`, a name without a dot...) gets no
  Join button: nobody outside could reach it. Its name still shows.
- In Show the server mode a client resource may supply the application ID, text, asset keys, hover text and up to
  two HTTPS buttons. These are server-provided content. Only follow links you trust. A resource supplying its
  own status replaces the built-in activity, including the default Join link. The game and launcher share one
  bounded local memory section per launch. The launcher validates the fields and builds the RPC message itself.
  Private and Off never use the resource's application ID, text, images or links.
- No account, token or password is involved, and nothing is read back from Discord. With Discord closed, the
  launcher looks for the pipe again every 30 seconds and does nothing else.
- While you play, the launcher asks the server itself for its name and players every 30 seconds (the same UDP
  "info" request as the server list).
- **Settings > Profile > Discord**: "Show the server" (the default), "Private" (VI:MP only, never which server, and
  no requests to the server for it) or "Off" (the pipe is closed and nothing is sent). In `config.ini`:
  `discord = private` or `discord = off`.

Nothing else is contacted: no analytics, no telemetry, no crash reporting, no accounts.

### Resources and their data (a server you host)

- **The database** is a file, `vimp.db` beside `server.cfg` (SQLite). No database server, user, password or port:
  nobody connects to it from outside, and only the server's resources reach it. The `oxmysql` and `mysql-async`
  resources that come with VI:MP are VI:MP's own, small Lua over that file. They are not FiveM's packages and hold no
  connection string.
- **A resource's SQL stays inside the database** (`vimp_db_strict`, on by default, `server/src/db.rs`). It cannot
  open or write other files (ATTACH, DETACH, VACUUM), load extensions, or read another resource's KVP (the
  `vimp_kvp` table, and `PRAGMA writable_schema`, which would get around that).
- **Resources are not kept apart inside the database.** They share every table, as on one MySQL database: any
  resource can read or change another's. A query may hold several statements, so a resource that pastes a player's
  text into its SQL (`'; DROP TABLE users; --`) is open to injection, as on FiveM. Parameters (`?`, `@name`) are
  never read as SQL. Which resources to trust is the server owner's call.
- **A resource is code with the server's rights**, as in FiveM: its Lua can read and write files and start
  programs on the machine, and so can its JavaScript (it runs in Node.js, with all of Node) and
  its C# (it runs in .NET, with all of .NET).
  Install resources from people you trust, and read what a new one does.
- **Admin rights by name or address**: `identifier.vimp:<name>` is whatever name a player types, and
  `identifier.ip:<address>` is shared by everyone behind one router. The console warns when either is given a right.
  Use `identifier.license:<license>`.

### The launcher's page in the game

F2 shows the launcher's page over the game. That page can start programs, change settings and see your saved servers, so
nothing of a server may reach it:

- It runs in a program and a browser of its own (`vimp.exe ingame`, data folder `webview-ingame\`), apart from
  `vimp.exe nui` and its Chromium (`nui-cef\`), which have the resources' pages. They share no page, frame, storage or socket.
- The game talks to it over two pipes that only the two of them hold: no port and no name another program or a page could
  look for. It loads its own page from inside `vimp.exe` and refuses to go to any other address.
- No native, event, export or command opens it, closes it or reads it. While it is open, keys and clicks go to it alone:
  a focus or a cursor position a script asks for is kept until it closes, and the cursor's place is not told.
- Screenshots and game views a resource asks for are taken before it is drawn, so they never have it.
- Connect needs a second press there, and works only while the page is open. The game is restarted by the same
  `vimp.exe play` as from the F2 menu.

### Who a player is (`license:`)

- **The install key** (`%LOCALAPPDATA%\VIMP\license.key`, random, made once) is what a player's `license:` comes
  from: the server keeps only its SHA-256. Until per-server keys, the game sent this one key to every server. A server
  that logged it, or anyone reading the unencrypted traffic, could use it to be that player on other servers.
- **Per-server keys** (`server_keys` in `vimp.ini`, on by default; [SERVER-KEYS.md](SERVER-KEYS.md)). The
  game makes a key for each server, HMAC-SHA256 of the server's address under a secret that never leaves the PC
  (`server-keys.key`). A server new to the PC never sees the install key, even an older server. A server the PC
  played on before already has the install key, and gets it once more with its server key. An updated server links
  the two, keeps the license, and from then on lets that license in only with that server key. `server-keys.txt`
  holds licenses, never keys.
- What it does not do: it is not an account. A key taken before a player linked still works on servers where they
  have not; the first to link wins; and a server key read off the wire works on that one server.

### Mod loading into the game

VI:MP does not inject code into a running process. It drops files where the game layer looks for plugins:
`vimp.dll` in the layer's `mods` folder, which larp and VODKA load themselves, and for layers
without a loader, VI:MP's `xinput1_4.dll` beside the layer's program, which Windows loads in place of its own
(a "proxy DLL", which then loads `vimp.dll`). There is no `CreateRemoteThread`,
`WriteProcessMemory` or `VirtualAllocEx` anywhere in VI:MP. Inside the game, `vimp.dll` hooks game functions (`client/host`) and patches one import of the
game (`GetAsyncKeyState`, `client/phone.h`) so the game does not see the keys that would open its phone
(`phone_key` in `vimp.ini`).

Server resources can send Lua scripts and HTML pages to the players' games, as in FiveM. What the client accepts
(`client/script_sandbox.cpp`, `client/script_guard.h`, `docs/FIVEM-COMPAT.md`):

- Client scripts run in a Lua sandbox: no `io`, no `package`, `require`, `dofile` or `loadfile`, no binary chunks
  (`load` takes text only, `string.dump` is gone), `os` reduced to the clock and date, and `debug` reduced to
  `traceback`.
- Resource names may only use `A-Z a-z 0-9 _ -`, and file paths inside a resource must be plain relative paths;
  anything else is refused and logged. Data a script stores (`SetResourceKvp`) stays in one file per resource in the
  game's `mods` folder, and the client checks that the final path is inside that folder.
- **A form a server shows before it lets you in** (`presentCard`) is data, not a page: `client/joincard.html` draws it
  with elements of its own, the server's words go in only as text, and it brings no HTML, script or style. It says
  which server sent it. Its pictures are loaded from the `https:` addresses the server gives, and a link opens only
  after you have seen where it goes. What you write goes to that server and is not encrypted on the way.
- Natives called from scripts get copies of the strings they are given and only their own result buffers, and a
  native that returns text is read only from readable memory.
- **Some natives are kept from resources**, in any language (`kKeptFromScripts`, `client/scripts.cpp`): saving the
  story's game, writing its statistics, marking it as cheated, saving photos to the player's disk, the game's own crash
  and network-failure calls, its report menu and its settings from the cloud. The call does nothing, gives nothing, 0 or
  false, and the log says so once.
- The Lua of every resource together holds at most 1 GB, as its JavaScript does. Past it a script gets Lua's "not enough
  memory" error, and the player's PC keeps its own.
- A client resource can [take a photo of the game frame](CLIENT-API.md#game-frame-capture) without opening a
  page or asking for confirmation. It can include game HUD text and other content already rendered into the
  game. The API does not capture the desktop or upload anything by itself. A resource can forward the image
  to its server through script events.
- Client JavaScript (`js=1`) runs in V8, which has no files, network or programs:
  only what the Lua sandbox gives it ([JAVASCRIPT.md](JAVASCRIPT.md)).
- **Client C# runs in a box.** .NET itself keeps nothing from a program, so a server's `.net.dll` does not run in the
  game: it runs in a process of its own, `vimp-cs.exe`, that Windows locks up (`client/cs.cpp`). It is an AppContainer
  with no capabilities, of the kind that is not even let into what Windows opens to every store app, with none of the
  player's administrator rights, in a job that allows one process and 2 GB:
  - it cannot read or change the player's files, nor the registry of their account, except an empty folder of its own
    that is made again each time;
  - it cannot reach the network, this PC's own ports included, start a program or open another one;
  - it is on a hidden desktop of its own, and cannot see the player's screen, windows, keys or clipboard;
  - it can read VI:MP's `cs` and `dotnet` folders, and Windows' own files, to run. For that the client adds a right to
    read ("all restricted application packages") on those two folders, as Windows' own programs have it.

  What it can do is what a resource's Lua can: ask the game for natives, events and exports. The game takes what it
  answers as data that may be false (`client/cs_link.h`), and ends it when it runs for more than 10 seconds. It still
  sees some things about the PC, as any program does: its name, the account's name, the kind of processor.

  A flaw in Windows itself could still open the box, as it could a browser's.

  If Windows does not lock it up, no C# runs, and the log says why. That is always so under Wine, Proton and CrossOver.
  A resource that tries to get out (`dotnet/tests/BoxTest`) is a test of every change to the client.
- Node.js, the .NET runtime and V8 are in the release's runtimes zip as their makers publish them: `tools\fetch-node.ps1`,
  `tools\fetch-dotnet.ps1` and `tools\fetch-v8.ps1` download them when VI:MP is built, and check each against the
  SHA-256 or SHA-512 that nodejs.org, Microsoft and nuget.org publish for it.

What a server's client files look like on the way and in the cache (`proto/src/seal.rs`, `proto/src/session.rs`):

- The files are sealed (ChaCha20) under the server's own key, `resources.key` beside its `server.cfg`, in the
  launcher's download (`/vimp/file/<sha256>`) and in the players' cache. They open only in the game's memory.
- That key never crosses the network in the clear: at every join the game and the server make fresh X25519 keys and
  agree on a key of that session, and the server sends its file key wrapped under it (`HELLO_SEAL`, docs/PROTOCOL.md).
  A file the game asks for comes sealed too. Someone who records a player's traffic gets neither the key nor a
  script, and a session key copied off one player opens nothing in another player's session.
- The file key itself is the same for every player of a server, so the cache keeps its files from one join to the
  next and nothing is downloaded again.
- What this does not stop: someone who rewrites the traffic between a player and the server (the server's half is
  not signed by anything the game knows beforehand), and a player who joined and reads the scripts out of their own
  game's memory, where they have to be in the clear to run. Nothing that runs on a player's PC can be kept from
  that player, in VI:MP or in FiveM. What must stay secret belongs in server scripts, which are never sent.
- A client older than `HELLO_SEAL` is still sent the file key in the clear, as before.

Pages run in Chromium (CEF, in its sandbox) or, while that is not installed, in WebView2. `cli/src/nui.rs` also checks
resource names and page paths. A page cannot download a file to the player's disk (0.3.10-beta.2 and before could, into the
Downloads folder, without asking): `cli/src/nui.rs` refuses it in WebView2, and CEF allows none to a client without a
download handler, as `experiments/nui-cef/cef_host.cpp` is. The links a page hands to the player's browser are at most one
a second and six a minute.

**The player's own PC and network.** A page that reaches for a program on the player's PC or a device of their network
(a router, a camera, a printer) waits until the player allows it in the F2 menu, for that server and that resource
([NUI.md](NUI.md#the-players-own-network)). It covers requests, WebSockets, frames and workers. The pages of `CreateDui`
have no player to ask and are refused. Chromium does the check (its Local Network Access, which WebView2 has turned off
and `ASK_LOCAL_NETWORK` in `cli/src/nui.rs` turns on), so a WebView2 too old to have it does not ask. WebView2 158 holds the
request and never asks: nothing gets out, and the page waits until the player's WebView2 updates itself (159 asks). The switch is not
documented by Microsoft: `cli/tests/nui_network.rs` fails if a new WebView2 stops asking.
In CEF nobody is asked: `cef_host.cpp` refuses every permission prompt, this one included; it has no test of its own yet. On a server that is itself on
the player's PC or network nobody is asked in WebView2, as its pages fetch from it. A DUI may not open such an address either, but
one sent to a site whose name leads there, or that is redirected there, still sends that one request.

**A script that never ends** is stopped after 10 seconds, in every language: JavaScript (`client/js.cpp`), C#
(`client/cs_link.h`) and Lua (`client/script_watch.h`). In Lua the coroutine that did it ends with an error in the log and
the rest of the resource goes on. Not stopped: a single library call that does not come back (a hostile
string pattern) and a loop inside a `__gc` metamethod. Those freeze the game until the player closes it.

What a page can still do is send requests to any address of the Internet, as any web page. Even so, only join
servers you trust, as with any game that runs server-provided scripts. Server-side resources are code the server's
owner chose to run, with the server's rights.

A server resource's active `ui_page` can request a [live game view](NUI.md#live-game-view-in-a-resource-page)
without a prompt. It sees the player's current game frame, including the game's HUD, before VI:MP adds resource
pages. This does not capture the desktop, microphone or webcam. The NUI helper checks the requesting frame's
WebView2 source against the registered resource page and returns read-only pixels to that frame. With CEF it answers
only a request whose `Origin`, which the browser writes and a page cannot change, is that resource's own. Personal pages
have no game view. The built-in transport stays on this PC. As with screenshots, a resource could itself record
or forward what it receives. CSS cropping does not restrict which pixels a resource can read or transmit.

A [DUI](NUI.md#pages-in-the-world-dui) (`CreateDui`) is a page a server resource puts on an object of the world, and it
can be any web address. It opens in its own browser window, off the screen, with no prompt it could show: permissions
(microphone, camera, location, screen), downloads, dialogs and pop-ups are refused, and only a resource's own page
reaches the resource's callbacks. As with any web page, the site it opens sees the player's IP address.

The `game-view` example lets a player start a public or restricted one-way stream. Any player on the server
can tune in to a public stream without further approval. Use `/viewstop` to take it offline. The local
`/viewrtc` test keeps both endpoints and their session descriptions inside the page.

Player streams use [relay-only ICE](https://www.w3.org/TR/webrtc/#dom-rtcicetransportpolicy-relay).
The browser sends only TURN candidates, clears related addresses and replaces SDP connection addresses
with placeholders. The example server rejects direct candidates. If TURN fails, the example closes the call.
The other player sees relay endpoints. The game server and TURN operator still see client network addresses.
The TURN credentials sent to each client are readable by that client. Use short-lived credentials and
keep the signing key on a trusted service. Other resources control their own WebRTC configuration and sharing.

The microphone is opened only for voice chat (`voice=0` in `vimp.ini` turns it off), by the Settings screen's level
meter, and by a resource page the player allowed.

A resource's page can ask for the microphone or the webcam ([NUI.md](NUI.md#microphone-and-webcam)). Nothing opens
until the player allows it in the F2 menu, for that server and that resource; no answer is a refusal. A sign the page
cannot hide shows while they are in use, and the same menu takes the permission back. What an allowed page records it
can send anywhere, as any web page can, so allow only servers you trust. The webcam's sign relies on the page saying
that it stopped; the microphone's comes from Windows. The screen can never be captured by a page: the frames'
permissions policy refuses it and WebView2's `ScreenCaptureStarting` is cancelled. A server is told apart by its
address, so whoever runs that address later gets the answers given before.

### Updates

`auto_update` in `config.ini` (Settings > Updates): `auto` (default: install when the window opens), `notify` (only
tell you) or `off`. An update:

1. asks updates.vimp.app, or GitHub when it does not answer, for the latest release of your channel (Stable or Beta,
   `docs/UPDATES.md`);
2. refuses any download address outside `https://github.com/VI-MP/VI-MP/releases/download/` (or the names the repo
   had or was to have: `bcortezf/VI-MP`, `VI-MP/vimp`), unless it is on `https://updates.vimp.app/download/` and the
   release's `SHA256SUMS.txt` is signed with VI:MP's release key, whose private half is not on that site; and makes `curl.exe` use HTTPS for redirects too;
3. downloads the zip and the release's `SHA256SUMS.txt`, works out the zip's SHA-256 itself and compares it with
   GitHub's digest of the asset and with `SHA256SUMS.txt`. If the two published values disagree, if neither exists,
   or if the file does not match, nothing is installed and the download is deleted;
4. unzips it with `tar.exe` and copies the files beside `vimp.exe`; if one cannot be written, the ones already copied
   are put back;
5. in the window, starts the new `vimp.exe` and closes the old one (`vimp update` in a terminal only installs).

It never runs anything from the download other than the new `vimp.exe` it just installed and checked.

6. after the files are in place, writes or refreshes `client.sha256` beside `vimp.exe` from the installed copies
   (`cli/src/client_digest.rs`, `cli/src/update.rs`). If that step fails, the update rolls back like any other
   install error.

### Client file integrity

The game client is the files beside `vimp.exe` that `vimp play` copies into the layer's `mods` folder (and the
loader when the layer needs one): `vimp.dll` and `loader/xinput1_4.dll`. Swapping one of them
while the launcher is open would otherwise let a different build join after Connect; the release layout guards that.

- **`client.sha256`**: one line per file: the SHA-256 in lowercase hex, a tab, then the path (forward slashes, as in
  the zip). It is in every release zip (`tools/package-release.ps1`) and rewritten when an update installs
  (`cli/src/client_digest.rs`).
- **Before Connect** (`install_parts` in `cli/src/main.rs`): if the source file is the copy beside `vimp.exe`, its
  SHA-256 must match `client.sha256`. A mismatch refuses install with a message to run Update or restore the zip
  files. Paths set with `vimp config asi` or `loader` to another folder (a developer build) are not
  checked.
- **While the window is open** (`cli/src/window.rs`): `vimp.exe` keeps a read-only handle on each of those files
  when they are present, with sharing that does not allow replace or delete from another program. That is a
  convenience lock, not a kernel barrier; the hash check is what Connect enforces.
- **A `vimp.exe` built from the repository** (`target\release` or `target\debug` next to `Cargo.toml`): checks are
  off when `client.sha256` is missing (`cli/src/update.rs` `dev_build`), so local builds work as before.

This is not anti-cheat: someone with full control of the PC can edit or replace both the binaries and
`client.sha256`. It keeps the installed release and what goes into the game aligned for normal use and updates.

### Modified clients (what a server checks)

Servers check the program files of their players' games (`docs/PROTOCOL.md`, "Game files"). A player whose
game fails is put out, unless the server's owner allows mods (`vimp_allow_mods true`): then it is a line in the
server's log. When a server asks,
the game sends the names (without folders) and SHA-256 of the `.asi`, `.dll` and `.exe` files in its mods folder
and of the modules loaded into the game from outside Windows' own folder, and whether Windows finds a valid
signature on each. Nothing is sent to a server that does not ask, and nothing else is read: no other folders, no
list of running programs, no file contents.

The server compares them with the files of the release the game says it is: a file that is byte for byte one of the
release's is VI:MP's, whatever its name and wherever it was loaded from. It does not take a changed one, other
programs in mods (a trainer, another menu), an `.asi` loaded from the game layer's folders, or an unsigned DLL loaded
from outside them, unless
its owner allowed them (`vimp_allowed_files`). The layer's folders are its own folder with everything under it and
its cache: larp and its forks load the game itself from there, as unsigned DLLs they prepare on the player's PC.
The client of 0.3.3 could not tell those from a DLL from elsewhere, so from that client such DLLs are only written
to the server's log; `vimp_min_client_version` keeps older clients out of a server that wants them judged.

What this stops, and what it does not:

- **Stops** (on a server that does not allow mods, the default): a trainer or another `.asi` / `.dll` left in mods, a `vimp.dll` or loader that is not
  the release's, an unsigned DLL injected into the game while the client is the release's own, also when it is
  loaded in the middle of a session (the list is read again when a file comes into mods or a
  DLL is loaded, and every 30 s).
- **Does not stop:** someone who changes the client so that it reports a clean game. The report is made on the
  player's PC, by a program the player controls, and VI:MP is open source: no check of this kind can be made
  impossible to fake, only more work. It also does not see changes made to the game's memory from another process,
  files the layer's own folders hold (a layer's DLLs differ from one layer and version to the next, so they are
  listed and not judged; `vimp_blocked_files` refuses one by name or hash), or scripts another mod runs.
- **The client's own test tools are shut on servers.** The native console, `vimp-natives.run`, the F8 console's test
  commands and `dev=1`'s bench call the game directly, so they work only on a server on the player's own PC or where its
  owner allows them (`vimp_dev_tools`, or `vimp.dev_tools` in the access lists). A changed client can ignore this.
- **So a server must not trust the client for what matters.** What a player may do is decided on the server:
  commands and admin rights by ACE, the limits on a client's events and state writes, the flood limits on
  movement and nodes, the distance checks on seats, damage caps and the PvP rule, and the checks a resource makes
  in its own server events (never give money or items because a client event said so).
- **What a script reads about a player or a vehicle is what a game said.** The server checks who may speak for an
  entity, seats and kills, but `GetEntitySpeed`, `GetEntityHealth`, `GetVehicleEngineHealth`,
  `GetVehicleDoorLockStatus` and the like repeat the game that drives it, and a modified client can lie. They are fine
  to show or to refuse something; do not ban, pay or unlock on them alone.

## What VI:MP never does

- **No administrator rights.** Every program carries a manifest with `requestedExecutionLevel asInvoker`
  (`packaging/winres.rs`), and nothing calls for elevation (`runas`). If Windows asks for administrator rights for
  VI:MP, something else is going on: do not accept.
- **No drivers, no services, no scheduled tasks, no start-up entries.**
- **No registry writes, no changes to `PATH`, no firewall rules.**
- **No writes to `Program Files` or Windows' folders** (unless your game layer itself is installed there).
- **No telemetry about you or what you do.** The one thing it reports is that a VI:MP is open, with a random id that is
  not saved ("Who is online", under [Public server list](#public-server-list-masterlist)). The only Internet addresses
  it contacts by itself are GitHub, for updates (turn them off with `auto_update off`), and, in versions with the public
  server list, `masterlist.vimp.app` and the servers it lists, and `resources.vimp.app` while the Resources tab is open
  (see [Resources](#resources-resourcesvimpapp)).
- **No packers.** The programs are plain Rust and C++ builds (no UPX or other compression or obfuscation), with a
  version resource you can see in Properties > Details.

## Why SmartScreen or an antivirus may still warn

- **The programs are not code-signed yet.** SmartScreen shows "Windows protected your PC" / "unknown publisher" for
  unsigned programs downloaded from the Internet until a file has built up reputation, and every release is a new
  file. The release workflow has a place for signing (`.github/workflows/release.yml`) for when a certificate is
  chosen.
- **What a mod loader does looks like malware to heuristics**: a DLL named like a Windows one (`xinput1_4.dll`)
  placed beside another program, plugins loaded into a game, windowless helper processes, and a program that
  replaces its own `.exe` when it updates.
- **It is new and has few users.** Reputation-based engines flag rare files.

- **The installer is a standard Inno Setup installer.** Sandboxes such as VirusTotal's tag every Inno Setup
  installer the same way: `overlay` (the compressed files are appended after the setup program), `obfuscated` /
  `ObfuscatedPoly` (that LZMA2 data looks random to a heuristic), `self-delete` (the uninstaller copies itself to
  %TEMP% to remove the folder it runs from, then deletes that copy), `detect-debug-environment` and `crypto`
  (Inno Setup's own runtime). These describe how Inno Setup works, not anything VI:MP adds; a handful of
  machine-learning engines may call such an unsigned file "Unsafe" or "Malicious". Code signing is what makes these
  verdicts go away over time.

If your antivirus quarantines a file, check the download (below) before allowing it, and report the false positive
to the antivirus vendor. Never turn your antivirus off for VI:MP.

Maintainers: VirusTotal keeps the list of where to report a false positive to each engine at
<https://docs.virustotal.com/docs/false-positive-contacts>. Send the file (or its SHA-256 and the release link), say
it is an open-source program built by GitHub Actions from this repository, and link this page.

## How to check a download

Releases are built by GitHub Actions from this repository (`.github/workflows/release.yml`), never on a personal PC.

1. **SHA-256.** Each release has `SHA256SUMS.txt` (also pasted at the end of its notes): the zip's hash on the first
   line, then every file inside it. In PowerShell:

   ```
   Get-FileHash .\VI-MP-v0.2.5-windows-x64.zip -Algorithm SHA256
   Get-FileHash .\vimp.exe -Algorithm SHA256
   ```

   The hash must equal the one listed for that file name.
2. **`client.sha256`.** After you unzip or update, the folder with `vimp.exe` also has `client.sha256`. You can
   confirm the client files the launcher will use:

   ```
   Get-FileHash .\vimp.dll -Algorithm SHA256
   Get-FileHash .\loader\xinput1_4.dll -Algorithm SHA256
   ```

   Each hash must match the first field on the line for that path in `client.sha256` (same order as in
   `SHA256SUMS.txt` for those three files).
3. **Build provenance.** Releases made after this page was added carry a GitHub artifact attestation, which proves
   that the release workflow of `VI-MP/VI-MP` built that exact file from a given commit. With the GitHub CLI:

   ```
   gh attestation verify .\VI-MP-v0.3.1-windows-x64.zip --repo VI-MP/VI-MP
   gh attestation verify .\vimp.exe --repo VI-MP/VI-MP
   ```

   Releases built before the repo moved to the VI-MP organization (0.3.0 and older) were built in
   `bcortezf/VI-MP`: give that name to `--repo` for them.
4. **Version resource.** Right-click `vimp.exe` > Properties > Details: product "VI:MP", the release's version,
   "GPL-3.0-or-later".

## Build it yourself

Everything shipped is built from this repository plus MinHook 1.3.3, which
the client's CMake fetches, libopus 1.5.2 (`tools/fetch-opus.ps1`
checks its SHA-256) and the pinned CEF (`experiments/nui-cef/cef-pinned.cmake`). See [BUILDING.md](BUILDING.md): `tools\build.cmd`, then
`tools\package-release.ps1 -Version <version> -NuiCef <Chromium folder>` makes the same zip, its
`SHA256SUMS.txt`, and `client.sha256`. A `vimp.exe` built from the repository (`target\release`) never updates
itself and does not require `client.sha256` while you develop.

## Reporting a vulnerability

Please report security problems privately, not in a public issue: use **Report a vulnerability** on the repository's
Security tab (GitHub private vulnerability reporting). If that is not available, open an issue that only asks for a
private contact, without details. Say what is affected (version, file), how to reproduce it, and what an attacker
gains. Fixes go into the next beta and stable release; the release notes credit the reporter if they want.

- **Supported versions:** only the latest stable release (and the current beta, if there is one) gets security
  fixes. Update before reporting if you can.
- **In scope:** VI:MP's own code: the launcher and `vimp.exe`, `vimp.dll`, `vimp-server`, the updater and the
  release workflow. That includes a malicious server attacking the players who join it (through scripts, pages,
  files or network messages), and a malicious player attacking a server. Bugs in the game, larp or other game
  layers or WebView2 belong to those projects.
- **Response:** VI:MP is a small volunteer project, so this is best effort: we aim to acknowledge a report within
  7 days and to say what we plan to do once we have reproduced it. Please give us a reasonable time to ship a fix
  before publishing details.
- Good-faith research on your own machine and your own servers is welcome; don't test against other people's
  servers or players without their consent.
