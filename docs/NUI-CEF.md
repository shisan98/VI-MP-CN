# Chromium NUI: CEF backend and profiling

## What changes, and what does not

VI:MP already runs Chromium through WebView2. FiveM integrates Chromium Embedded Framework (CEF)
directly and uses off-screen rendering (OSR). This proposal replaces the **browser host and frame
producer**, not the launcher UI, Lua APIs, game network protocol, or the existing D3D12 compositor.

| Path | Scope | Evidence required |
|---|---|---|
| WebView2 (fallback) | WebView2; the page runs in the existing game helper. F8 `nui_devtools` inspects actual resources. | Run the NUI lab in an isolated Windows game session. |
| CEF preview | Independent Windows helper, built separately; synthetic content and native Chromium DevTools. | Hosted smoke verifies startup, pixels and shutdown; manual preview verifies DevTools and input. |
| Integrated CEF (releases) | CEF renders the existing root, shares premultiplied BGRA with the game's compositor, and uses the existing VI:MP resource and input protocols. | Windows helper gate plus the same live lab against both backends, including resource bridge, focus, composition and fallback. |
| GPU accelerated CEF (releases) | Chromium draws into shared D3D11 textures; the helper copies each one on the GPU into a ring of three textures the game opens, so no pixel crosses the processor. Pixels remain the fallback, then WebView2. | `nui_bench` (below) against WebView2, the popup check, and the game's log line saying which way the pictures come. |

The standalone preview does not modify the installed launcher or game, join a server, or provide
the VI:MP resource bridge. The **game helper** has that bridge, keeps the same F8 commands and Lua API, and is what
releases use: the launcher downloads Chromium once ([UPDATES.md](UPDATES.md#chromium-for-resource-pages)) and the
client shows pages with it from the next game start. There is no setting. While Chromium is missing, incomplete or
not the version VI:MP's DLLs were built for, the pages use WebView2.
The live game view (WebGL/WebRTC) works in both: WebView2 shares a buffer with the page, CEF answers a request
to the page's own origin.

The game candidate loads CEF through its Windows sandbox bootstrap, preserves a separate profile under
`%LOCALAPPDATA%\ViMP\nui-cef`, and keeps resource storage origin-scoped. WebView2 cache/storage is not
imported. If the helper cannot start or connect, the game keeps the resource queue for WebView2.
If CEF reports a renderer failure in an active helper, the candidate tries the existing WebView2
capture path before giving up to the window mode. It rebuilds loaded pages and focus, not past UI
events that could trigger a second callback. Whole-helper crash recovery after connecting is not
equivalent to renderer recovery; that case releases controls and must be validated separately.
The game retains its existing protocol; the mode transition and profile command use only local helper IPC.

## How the pictures reach the game

CEF draws off-screen at up to 120 pictures a second (`OnAcceleratedPaint`). The helper (`cli/src/nui_surface.rs`,
`GpuFrames`) copies the view, and a `<select>` list on top of it, into one of three textures named
`<section>-tex0..2` and signals the shared fence `<section>-ready`. The game (`client/nui_frame.cpp`, `openShared`)
opens them by name when the section offers them (`OFFER`) on the same graphics adapter (`LUID`), copies the newest
finished one into its own texture and signals `<section>-done`, so the helper never overwrites a slot the game is
still copying. The game says which it wants in `STATE`: 1 textures, 2 pixels (another adapter, a texture that could
not be opened, or pages drawn in parts). With pixels the helper reads the picture back into the same section
slots as before. Both log which way the pictures come.

A picture can be up to 8192 x 4320 pixels in area, whatever its shape (16:10, ultrawide, portrait), at a Windows
scale of 50% to 400%. The limit is written twice and both must agree: `experiments/nui-cef/viewport.h` for the CEF
host, `MAX_DIRECT_PIXELS` in `cli/src/nui_surface.rs` for the launcher. A larger game window falls back to WebView2.

`client/nui_bench.cpp` measures it without the game: a stand-in D3D12 window, a page that paints its frame number
and the time of its last paint, and simulated mouse and keys (it never moves the real mouse). It runs one helper
(`vimp.exe` with or without `nui-cef\`) at a size, with a still or a busy page, and writes the mouse delay, the
pictures that reach the "game" each second and the helper's processor, graphics and memory use.

## What CEF pages get, as WebView2's do

- **Microphone and webcam.** `OnRequestMediaAccessPermission` of a resource's own iframe goes to the player like
  WebView2's request (`cli/src/nui_media.rs`); a request for both devices asks for one after the other. The screen
  and every other permission prompt are refused.
- **Raw NUI callbacks.** A request to `https://cfx-nui-<resource>/<route>` of a route the game registered waits for
  the game's answer (status, headers, body), as WebView2's deferral does (`cli/tests/nui_raw.rs`).
- **Sound without a click** and no slowing down behind the game: the same Chromium switches as WebView2
  (`--autoplay-policy=no-user-gesture-required`, no renderer backgrounding or timer throttling).

`cli/tests/nui_media.rs`, `nui_raw.rs` and `nui_audio.rs` run against CEF when `VIMP_TEST_NUI_EXE` names
`nui-cef\vimp_nui_game.exe`.

## What to borrow from FiveM

1. **Browser lifecycle.** [FiveM initializes CEF and opens native DevTools][fivem-init];
   [its window creation][fivem-window] uses a windowless browser and a request context.
   Follow the [CEF Windows sandbox bootstrap requirements][cef-sandbox], not legacy CEF
   initialization quirks. Subprocess dispatch must occur before host setup. Create on CEF's UI
   thread, close browsers before shutting down on the main thread, and keep game IPC and render
   threads non-blocking. Keep the full runtime and versioned notices separate from the game.
2. **Compositing.** [FiveM's render callback][fivem-render] uses accelerated shared textures.
   Start with full CPU BGRA frames as the reference, premultiplied alpha, tested popup composition
   and a bounded frame publisher. Preserve VI:MP's existing VNUI/VNIN version 1 mapping and
   game-side renderer for the first integration. Record first paint, frame bytes, publish/consume
   latency and coalescing. For acceleration, copy CEF textures while the callback still owns them;
   do not retain pointers or handles beyond their documented lifetime.
3. **Resource compatibility.** The [FiveM resource backend][fivem-resource] is distinct from CEF
   rendering. Preserve VI:MP's iframe and callback ownership, early message delivery, range
   requests, content types, own-origin storage, existing Lua API and sandbox for personal pages.
   Factor root transport first, then wire a browser-owned resource request handler and trusted
   root bridge to existing host state/protocol. Do not add broad origin exceptions. External
   `ui_page`, DUI and loading screens are separate compatibility work, not automatic CEF wins.
4. **Input and fallback.** Keep existing keyboard/cursor/keep-input ownership. Send mouse and
   key events through CEF's browser host when integrated. Verify layout/Unicode and report IME
   composition separately (the current input ring does not represent the full IME lifecycle).
   On failed startup or first-frame timeout fall back to the working helper without losing
   control; separately design and verify crash recovery and resource replay before promising it.
5. **Tools.** Open native DevTools for the actual NUI root and select individual resource frames.
   Do not open a debugging port. Keep the current server permission flow and do not add any
   resource-callable debugger API. Report process and game timings independently of renderer
   metrics. Diagnostic captures stay local unless the tester chooses to share them.
6. **Build gates.** Pin the official Windows x64 CEF archive by immutable version and SHA-256,
   stage same-version wrapper/bootstrap/resources, include notices, and test a separate Windows
   preview artifact. Publish a release with it only after Windows live acceptance.

## Run and compare on Windows

The [Windows candidate workflow](../.github/workflows/nui-cef-preview.yml) builds the pinned SDK
and runs a [no-game helper gate](../tools/nui-integration/README.md). The gate checks the actual
helper process, HTTP assets, messages, callbacks, per-resource storage, input and a BGRA sentinel.
Use its separate candidate artifact to test GTA; do not overwrite a working installation. Confirm
the client log says `CEF off-screen`; if it says WebView2, note the fallback reason and do not
count the run as CEF. For a baseline, use the normal VI:MP build and the same lab and graphics
settings. The lab starts on 127.0.0.1, does not advertise itself, and does not require any game
file redistribution.

## First profiling pass in the actual game

Use the private [NUI lab](../testdata/nui-lab/README.md). Run the fixed workload with DevTools
closed once for baseline, then again with DevTools open. Do not compare FPS numbers obtained with
different resolutions, DPI, focus modes, background/foreground state, or frame-generation settings.

1. In F8 use `nui_devtools`. In Console choose the lab frame's execution context; inspect its
   markup and style in Elements and set a JavaScript breakpoint in Sources on a lab button.
2. In Network, trigger the lab asset request and inspect it. In Performance, record idle,
   trigger the fixed workload, wait for it to finish, stop, and export locally. Use Memory
   separately for a heap snapshot or allocation profile. [Performance panel reference][devtools].
3. For a shareable aggregate that omits URL, request data and trace arguments, run:
   `python tools/nui-profile/report.py <trace.json.gz>`. It reports recognized inclusive browser
   event durations and overlapping/deduplicated scheduler slices on tagged renderer main threads.
   A missing renderer group means missing/mismatched trace metadata, not 0 ms of work.
4. To isolate host timings, run `nui_profile` in F8 with DevTools closed. Exit F8 and use the test
   panel. The trace writes automatically after 15 seconds, or when the command is used again,
   to `%LOCALAPPDATA%\ViMP\nui-traces`. This is a separate local Chrome/Perfetto trace of the
   host: its CEF paint marker samples newly published pictures; those counts are not GTA FPS.
   Callback round-trip is measured from the CEF root to the arrival of the game's reply, not to
   rendering that reply. The host trace is off if the server disables NUI diagnostics.
5. Keep any original trace, heap profile, HAR or screenshots private unless reviewed first.
   These can contain resource paths, labels, data, or source code. Browser events do not
   measure total browser process CPU/RAM, GPU usage or how much time the game spends presenting.

## Production acceptance gates

This first integrated transport uses CPU BGRA, not FiveM's accelerated shared textures.
A preview smoke pass or a C++/Rust cross-check alone cannot qualify it for a release.

- **Bridge:** two resources and a personal page; packaged assets and HTTP ranges; earliest
  message FIFO, independent origins/storage; callback round-trip success/error; unload/restart.
- **Render:** transparent HUD, opacity edges, popup clipping, DPI 100/150%, repeated resize,
  full-screen, focus changes, alt-tab, overlay fallback, HDR and frame generation recorded
  separately. Establish SDR with no frame generation first.
- **Input:** keyboard layout, Unicode, IME (or an explicit limitation), pointer, double-click,
  wheel, focus release, keep-input and voice push-to-talk. No stuck keys after close/crash.
- **Performance:** compare same workload between WebView2 and CEF at 1080p and 4K;
  capture p50/p95 frame delivery, bytes, drops, callback round trip and Windows process
  CPU/working set, with DevTools closed and under the same profiling load. After repeated reloads
  check idle CPU, orphan processes and stable memory. Do not treat Chromium traces as GTA FPS.
- **Tools and policy:** verify Elements, Console, Sources, Network, native Performance export/import
  and Memory for real resources; access denied and allowed according to the existing server ACL;
  no TCP debugger enabled. Check that the preview and current game path both close cleanly.

[fivem-init]: https://github.com/citizenfx/fivem/blob/7ed0acb05ce13a581b6b244ccddee724dfe4a9ea/code/components/nui-core/src/NUIInitialize.cpp#L1522-L1686
[fivem-window]: https://github.com/citizenfx/fivem/blob/7ed0acb05ce13a581b6b244ccddee724dfe4a9ea/code/components/nui-core/src/NUIWindow.cpp#L180-L222
[fivem-render]: https://github.com/citizenfx/fivem/blob/7ed0acb05ce13a581b6b244ccddee724dfe4a9ea/code/components/nui-core/src/NUIRenderHandler.cpp#L83-L105
[fivem-resource]: https://github.com/citizenfx/fivem/blob/7ed0acb05ce13a581b6b244ccddee724dfe4a9ea/code/components/nui-resources/src/ResourceUI.cpp
[cef-sandbox]: https://chromiumembedded.github.io/cef/sandbox_setup#windows
[devtools]: https://developer.chrome.com/docs/devtools/performance/reference
