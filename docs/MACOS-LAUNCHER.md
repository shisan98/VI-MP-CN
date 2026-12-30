# macOS launcher preview

The macOS app targets macOS 13 or later, with one universal build for Apple silicon and Intel.
See [the test installation guide](MACOS-INSTALL.md) before opening an ad-hoc preview.
WKWebView renders the same launcher HTML, CSS, JavaScript, fonts and translations as the Windows
WebView2 shell. The app does not use the design page's sample servers. It gets the public server
list from the real masterlist and marks the advertised counts separately from a live probe.

| Feature | macOS status |
| --- | --- |
| Launcher layout, public browser, search and sorting, detail panel | Shared Windows frontend |
| Add and remove addresses, favorites, copy address, language | Native bridge; saved locally |
| Server banners, icons, descriptions, region, mode and resources | Real public server metadata and PNGs from the same endpoints as Windows |
| Direct UDP status/ping, player names and LAN discovery | Not ported |
| Play with VODKA or WinMac | Optional Apple Silicon preview: public servers and ones added by address, with or without a password |
| Hosting, resource installs, news and self-updates | Not available in this build |

## Play with VODKA (preview)

The Mac launcher shares the server browser and artwork with Windows. The optional Play
button starts a separately installed macOS VODKA checkout through its normal `macos/run.sh`
entry point. The Windows VI:MP plugin runs under Wine; there is no native Mac game binary in the launcher.
Intel gets the server browser only. Resource pages (NUI) are drawn by the helpers in
`launcher/macos/nui`: a native page window over the game and a small Win64 program that the
plugin starts in place of its own page process. See that folder's README.

Use a working Apple Silicon VODKA cross-architecture setup and your existing copy of
GTA VI 1.0.2.1. On first Play, select the VODKA checkout and game directory if they are
not already found. This preview uses windowed 30 FPS, no frame generation and a
conservative HDR/shadow profile. MetalFX is optional in Settings; the default uses game rendering without MetalFX. It copies the current VODKA data into a per-launch
session without the save games, as on Windows (a save made in the prologue would go on with it on the server),
does not save over the original, and marks the session in-game only after
the client logs a server welcome. A compatible server must advertise a valid spawn for
freeroam to start at the intended location.

Play works on every server of the list and on the ones you add by address. A server the public list marks as locked asks
for its password. One that is not on the list gets a password box to leave empty when it has none, since only the list
says so. The password goes to that one game in its environment (`VIMP_PASSWORD`, as on Windows) and is not saved.

The session's `mods` folder holds the game's client files only. `vimp.exe`, which the page helper needs, is beside it in
`client`: a server that checks its players' game files takes nothing else in `mods`, and an owner's own list
(`client-hashes`) need not name it.

### Play with WinMac

[WinMac](https://github.com/sahib453/WinMac) runs the same Windows program of the game under CrossOver Wine, with
its own Metal renderer. Install it and start the game once with WinMac.app first: that first start translates the
game's shaders, which takes minutes. Then press Play in VI:MP. The launcher finds a `WinMac` folder in Downloads,
Applications or your home folder (also inside an unpacked `WinMac-v...` folder); otherwise pick the folder that
holds `WinMac.app`. With both layers on the Mac the first one found is used, VODKA first: **Settings > Game layer >
Change** picks the other. WinMac ships no game files and neither does VI:MP: you need your own GTA VI 1.0.2.1.

What VI:MP gives WinMac's `tools/macos/repro-native.sh` (`launcher/macos/Play.swift`):

| Given | Why |
| --- | --- |
| `WINMAC_MODS_DIR` | The session's own `mods` folder: WinMac loads `vimp.asi` from it. Nothing is put in WinMac's folder. |
| `WINMAC_DATA_DIR`, `WINMAC_CONTROLS_FILE` | A copy of WinMac's saves folder without the save games (`SARC*`) and its `Backups`: the profile, the F10 settings and the keys. What is changed during a session stays in the session. A `data_dir` in `winmac.toml` is not read. |
| `WINMAC_CROWD_DENSITY`, `WINMAC_TRAFFIC_DENSITY` empty | WinMac halves both by default; on a server the server decides. |
| `WINMAC_KEYS=menu:Enter` | Passes the start screens and stops at the world. WinMac's default presses Enter at fixed times, and Enter opens the chat. |
| `WINMAC_WINE_ARM64=1` | Only when its native ARM64 Wine is the only one installed. |
| `-- -skipToIIS` | Skips the intro movies, as with every layer. |

Graphics are WinMac's: its script's defaults and what F10 saved. The launcher's display, frame rate and MetalFX
settings are for VODKA and are hidden with WinMac; what is chosen in WinMac.app's own Settings page is not read.
Its shader cache is shared, not copied.

**Tried in three sessions**, on 2026-12-26: Apple M5 Pro, macOS 27.0.1, WinMac 0.1.18, a public server, started by a
test program with the launcher's code, not from the launcher's window. The world was up 44 s after the start, the longest
session stayed connected for over 6 minutes, and the game ran at 27 to 30 FPS. What was seen:

- **Clients up to 0.3.10-beta.2 stay on the loading screen.** WinMac's Wine does not keep the whole thread block behind
  `gs`: `GetCurrentFiber()` gives a wrong value, so a script never gave its turn back to the game. Later clients read it
  another way (`currentFiber` in `client/host/core.cpp`).
- **The story's prologue, on the server.** That session had a copy of the player's autosave, made in the prologue. The
  launcher now leaves save games out. In a second session, without them, VI:MP ended the prologue at once, and the
  player walked, jumped, used the chat and the pause menu.
- **Enter once after joining.** `menu:Enter` was still pressing 2.7 s after the server's welcome, before the world showed.
- **Nothing VI:MP draws itself was visible**: names over players, the status bar, the player list, notifications. WinMac's
  `dxgi` makes no Direct3D 10 device, and Wine's Direct2D needs one (`overlay: no Direct2D DC target`). Later clients
  then paint the same things in memory (`paintSoft` in `client/host/overlay.cpp`). In the third
  session the player list, the status bar and the voice hint were on the screen; no other player was near to see a name.
- **Letters too wide for their boxes.** Wine does not find VI:MP's typeface by name when its only face is bold
  (`ui: font family not found: Barlow Condensed`), and its GDI+ draws hard edges. `client/ui_kit.h` works around both;
  checked with `ui_preview` under Wine 9, not in the game yet.

For an offline beta.8 compatibility package, supply the official beta.8 Windows ZIP:

    VIMP_MACOS_PLAY_BETA8_ZIP=/path/VI-MP-v0.3.5-beta.8-windows-x64.zip \
      bash tools/package-macos-launcher.sh dist

That legacy input still checks the exact beta.8 archive hash. To bundle the official beta.9
Windows client from existing local files, explicitly provide all three inputs:

    VIMP_MACOS_PLAY_ZIP=/path/VI-MP-v0.3.5-beta.9-windows-x64.zip \
      VIMP_MACOS_PLAY_VERSION=0.3.5-beta.9 \
      VIMP_MACOS_PLAY_SHA256SUMS=/path/SHA256SUMS.txt \
      bash tools/package-macos-launcher.sh dist

The versioned path accepts only pinned releases. It checks the ZIP name, its exact pinned
SHA-256, and one matching manifest entry, then checks each bundled Win64 component against
the same manifest. The preview filename identifies both the launcher source version and the
bundled client version. It does not download anything. No automatic install or update of VODKA
and no production stability claim.

## Build and test

The default build is a native, browse-only preview on a Mac with Xcode:

    bash tools/package-macos-launcher.sh dist

With `x86_64-w64-mingw32-gcc` already installed, the package builds the helpers of
`launcher/macos/nui` and can start the game. Nothing is downloaded. Without that compiler the
package is the server browser only. A helper set built elsewhere can be supplied instead:

    VIMP_MACOS_WITH_NUI=1 VIMP_MACOS_NUI_DIRECTORY=/path/to/compatible-helpers \
      bash tools/package-macos-launcher.sh dist

It must contain `vimp-nui-host` (native arm64), `vimp-nui-mac.exe` (Win64) and `page.js`.
Only supply binaries from a provider you trust. The build rejects a missing, incomplete or
wrong-architecture set before producing a preview. The launcher does not bundle the game or VODKA.
On a Play-enabled Apple silicon build, an official compatible VI:MP client can be downloaded from
Settings after confirming the offered version and size, unless a local client was already bundled.

The script runs its offline Swift tests, builds both launcher slices, signs the app ad hoc,
extracts the output ZIP, and verifies the signature, launcher assets and architectures again.
The client updater tests use system zlib (`-lz`) and local synthetic fixtures: these tests do not
install official game-client payloads or run VODKA. No project or toolchain dependency is downloaded
by the script. The default ZIP is a **development preview**, not notarized.

| Build input | Behavior |
| --- | --- |
| `VIMP_MACOS_NUI_DIRECTORY` | Use manually supplied, compatible helper files from this local folder; never fetched automatically. |
| `VIMP_MACOS_WITH_NUI=1` / `0` | Require the supplied helpers or explicitly build the browser without them. `auto` (default) bundles them when the folder is supplied or when they can be built here. |
| `VIMP_MACOS_DMG=1` | Also stage a read-only DMG and verify its container checksum. The DMG is not notarized. |
| `SOURCE_DATE_EPOCH` | Fix ZIP member timestamps. Defaults to the commit time. |
| `VIMP_MACOS_PLAY_BETA8_ZIP` | Bundle a local, pinned Windows client; do not fetch it. |
| `VIMP_MACOS_PLAY_ZIP`, `VIMP_MACOS_PLAY_VERSION`, `VIMP_MACOS_PLAY_SHA256SUMS` | Explicitly bundle a verified, local Windows client from a pinned release. |

The NUI helpers, when bundled, live in `Contents/Resources/nui`: a signed Apple silicon
`vimp-nui-host`, a Win64 `vimp-nui-mac.exe`, and `page.js`. The optional bundled Windows
client's exact version is recorded in the bundle metadata; the artifact filename uses the launcher
version, which can differ from the bundled client's. The launcher binary itself is universal.
An absent helper means this package does not exercise the native NUI path.

The preview ZIP has a stable member order and normalized timestamps; the packager checks that
two archives of the same staged app match byte-for-byte. This is not a claim that different
Xcode versions or different source trees produce the same app. Apple's DMG format adds volume
metadata; the DMG is **not** byte-reproducible. `SHA256SUMS.txt` contains the hashes of the staged
artifacts, including the DMG if requested.

The **macOS launcher preview** check builds and validates the self-contained browser on pull requests
that change the launcher. A manual run can produce a labelled browse-only preview artifact. The workflow
does not obtain external helper files, download a client release, access signing keys, or publish a release.

Before enabling public releases, open the built app from Finder on macOS, confirm the original launcher
window opens and shows the current public server list, then filter by address and copy it.
Add a server, star it, change the language, and reopen the app to verify persistence.
Check a public server that has both a banner and an icon: they must appear in the row and the
detail panel. In the list, verify that each banner fades at both edges, stays inside its own row when scrolling, and brightens on hover or selection. A server without artwork keeps the same shared initials and background fallback.
For safety, the Mac preview only fetches artwork from public IPv4 addresses on the masterlist.
Confirm that a failed refresh gives a clear error and doesn't replace a previously loaded list.
Repeat on both CPU architectures when available. The build verifies the Intel slice exists; it
does not replace running the GUI on an Intel Mac.

## Public distribution

The separate preview workflow does not publish or notarize builds. The release workflow adds the
clearly labelled, ad-hoc-signed universal launcher ZIP to every beta and stable release
(`.github/workflows/release-macos.yml`, see [UPDATES.md](UPDATES.md#what-a-release-needs)). It includes VI:MP's source-built native NUI helpers, but no Windows
client, VODKA, game or save. Experimental Play on Apple silicon requires a compatible external VODKA
or WinMac installation and the official Windows client downloaded separately; Intel is browse-only.
The Mac ZIP's SHA-256 is in the release notes (`SHA256SUMS.txt` stays as the Windows updater reads it), and the ZIP has
a build provenance attestation.
This is an experimental, non-notarized Mac distribution, not certification of in-game compatibility. For a signed production
package, a release maintainer can explicitly provide a Developer ID Application identity
and a local notarytool profile through `VIMP_MACOS_SIGN_IDENTITY` and `VIMP_MACOS_NOTARY_PROFILE`
to invoke the existing signed/notarized ZIP path. Neither is used by the preview checks, and the
script never publishes a release. The optional development DMG is not a public distribution format.

A green preview verifies packaging and offline fixtures only. It does not establish that GTA VI
runs on the target runtime or that server NUI renders in-game. Keep the runtime acceptance check
separate on macOS 27 with the intended VODKA setup.

## Seen in play, and what is still open

One Apple M5 Pro on macOS 27.0.1, VODKA `mathiash98/vodka-macos` (branch `crossarch-quick-start`)
with MetalSharp Wine, client 0.3.5-beta.9 against a loopback server:

- Resource pages are drawn over the game and take the mouse and the keyboard (the Derby HUD and a
  test page with a text box).
- VI:MP's own chat and status bar are not drawn: under Wine the plugin logs
  `overlay: no Direct2D DC target`. Later clients paint them without Direct2D (`paintSoft` in `client/host/overlay.cpp`);
  not tried under VODKA yet.
- Two faults were in VODKA, not here, and need changes there. Its own tags set as private data on
  D3D12 resources end the game about one launch in four (`signal 11` in a thread Wine did not
  create, when D3DMetal frees a resource on Metal's completion thread). And with `-skipToIIS` the
  title waits at its account picker for a button that VODKA's quick start never presses.
- Not tried: public servers, Intel, any other Mac or macOS version, sessions over 20 minutes.
