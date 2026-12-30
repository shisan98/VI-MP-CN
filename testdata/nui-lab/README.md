# Local NUI lab

A deliberately synthetic resource to compare two builds of the **game NUI**, not the standalone launcher UI. It
uses the public scripting API and does not change a game installation, a default resource, or a production
server. It loads no external assets, records no keyboard content, and has no telemetry.

## Start

1. Build the matching VI:MP game client and launcher on Windows using [BUILDING.md](../../docs/BUILDING.md).
   Use a dedicated test profile for the build under test.
2. Start its server from this directory in PowerShell. The configuration is loopback-only and public listing is off:

   ```powershell
   Set-Location testdata/nui-lab
   & ..\..\target\release\vimp-server.exe --cfg server.cfg --resources resources
   ```

3. Launch the matching game client, connect to `127.0.0.1:7798`, and wait for the translucent lab panel. In the
   in-game **F8** console run `nui_lab focus`, then close the console if it is still open. The game message
   counter should advance. Click **Ping Lua** and **Fetch local asset**. Press **Esc** in the panel or click
   **Release focus** to give control back. To recover from a focus issue, use the game console if reachable or
   stop the resource from the local server console. Do not run this fixture on another player's server.
4. Open `nui_devtools` via F8, then use the Elements, Console, Network, Performance and Memory tabs, where the
   backend provides them. In Elements or the Console execution-context selector choose the
   `cfx-nui-vimp-nui-lab` iframe, not the parent NUI page. No browser debug port is required. With the backend's
   diagnostics available, save the capture from DevTools to your local test results directory. Run
   `nui_profile` separately with DevTools closed for a 15-second host trace, then verify the reported file in
   `%LOCALAPPDATA%\ViMP\nui-traces`. A host trace does not measure game FPS.

## Same checks for both builds

| Check | Procedure | Pass evidence |
| --- | --- | --- |
| Game -> page and callback reply | Run `nui_lab focus`, click **Ping Lua** three times | State advances; each callback echoes its unique ID and updates the Lua message counter |
| Network requests | With Network open, click **Fetch local asset** | Full and ranged same-resource requests show HTTP 200 and 206, and the panel confirms expected bytes |
| Inspect/CSS | Select the panel in Elements, edit its opacity temporarily | It is inspectable and changes in the game; translucent source colours blend against gameplay |
| Focus and input | Test `nui_lab focus`, `nui_lab keep`, `nui_lab cursor`, and `nui_lab off` | Normal focus accepts typing and suppresses the F7 probe; keep permits F7 while typing; cursor lets the game keep keyboard, yet accepts panel pointer actions; off restores game input |
| Keyboard/pointer detail | Type and edit `café, ñ, 日本語` with the appropriate OS input method; test click, double-click and wheel in the panel | Text and selection behave as expected; pointer indicator changes. Record IME issues separately from basic Unicode |
| Performance, CPU and memory | Record an idle sample, then an equal sample with **Start workload** active, then stop it; record 10–15 s per state | Trace shows NUI activity rising and returning toward baseline. Compare on identical hardware, game settings and DevTools recording options; the on-page timer measures browser frame gaps, not game FPS |
| Resize, Alt+Tab, capture | Confirm panel edges and hit targets after resize, at 100% and 150% display scaling, and after Alt+Tab. Test OBS Game Capture with SDR, frame generation off | No offset, ghost overlay or stuck focus. Note frame/overlay fallback explicitly; a window overlay is not a Game Capture pass. Test HDR and frame generation separately |
| Resource lifetime | At the local server console, run `stop vimp-nui-lab`, then `ensure vimp-nui-lab`; repeat around 20 times if checking memory | Panel and focus go away on stop, old workload does not resume, and a fresh panel answers after start. Record memory after warm-up and GC; do not infer a leak from one sample |
| DevTools policy | In a copy of the config add `setr vimp_nui_devtools off`, restart the local server and connect without the DevTools permission | `nui_devtools` is denied. The NUI still works |

Record the build revision, runtime/backend version, GPU/driver and presentation mode alongside each result.
Keep the client log, server log and optional trace for the same session. Do not record or share screenshots
of other applications. Use **Fail** only when you saw a mismatch; mark checks you could not exercise as
**Not run**, not Pass. The fixture tests the surface and scripting contract, not per-resource isolation by itself.
