# Updates and release channels

`vimp.exe` updates itself from this repo's releases (`cli/src/update.rs`). It asks `https://updates.vimp.app` which
releases there are ([VI-MP/web](https://github.com/VI-MP/web), `updates/`), and GitHub's API when that does not answer.
Today updates.vimp.app gives GitHub's own releases and file addresses; the files can move elsewhere without a new
launcher ([Files that are not on GitHub](#files-that-are-not-on-github)). v0.3.8 and older ask only GitHub, so its
releases must stay there for them. There are two channels:

| Channel | Built from | GitHub release | Tag | Who gets it |
|---|---|---|---|---|
| Stable (default) | `main` | a normal release ("Set as the latest release") | `v0.2.3` | everyone |
| Beta | `develop` | a **pre-release** ("Set as a pre-release") | `v0.2.3-beta.1`, `-beta.2`... | testers who pick Beta |

- Stable asks for `/v1/latest/stable`, or GitHub's `/releases/latest`, which GitHub never points at a pre-release or a draft.
- Beta asks for `/v1/latest/beta`, or GitHub's last 30 releases (`/releases`), and takes the newest version of all, pre-releases
  included. When the stable `v0.2.3` comes out it is newer than every `v0.2.3-beta.N`, so testers land
  on it too.
- Versions compare as semver: `0.2.3-beta.1 < 0.2.3-beta.2 < 0.2.3-rc.1 < 0.2.3 < 0.2.4-beta.1`.
- Updates never go backwards: a tester on `0.2.3-beta.2` who goes back to Stable stays there until a stable
  version newer than that comes out (`0.2.3`). Picking a version (below) is what goes back.

Testers pick the channel in Settings > Updates > Channel, or with `vimp config update_channel beta`
(`stable` to go back). `vimp update --beta` / `--stable` uses a channel for one run.

Settings > Updates shows the last successful release check for the selected channel and, if checks are currently
failing, when the first failure in that series occurred. Any successful check clears that channel's failure streak.
The launcher and `vimp update` share two small local files alongside `config.ini` (`update-health-stable.txt` and
`update-health-beta.txt`), with timestamps only. A successful check means updates.vimp.app or GitHub returned a usable release listing,
not that a download or installation succeeded. The history is not sent anywhere, does not make any additional
network requests, and cannot block Play, updates, or version selection.

## Picking a version (Stable, Staging, or one release)

To play on a server that runs another version, or to leave a beta for Stable at once, a player picks the
version to play: Settings > Updates > Version to play (the version in the footer opens it), "Play vX.Y.Z"
in the details of a server that runs another version, or `vimp update --to stable|staging|X.Y.Z`
(`vimp update --list` shows them). The pick is installed like an update (same SHA-256 checks), older than
this one or not, and VI:MP restarts on it.

- **Stable** / **Staging** (beta): the newest release of that channel. `update_channel` becomes `stable`
  or `beta`, so it keeps following that channel.
- **One version**: `update_pin=X.Y.Z` in config.ini, and nothing updates it away (the window says a newer
  one is out, status `pinned`). Because an older vimp.exe knows no pin, `auto_update=auto` becomes
  `notify` meanwhile (the old mode waits in `update_pin_mode`). The footer then reads "Pinned ·
  vX.Y.Z is out · Resume updates": Resume updates (also in Settings > Updates) takes the pin away, gives
  the mode back and checks again, so with auto the newest of the channel installs. Picking Stable or
  Staging again does the same; so does any other way of leaving that version (a pin that is not the
  running version is dropped when the window or `vimp update` starts, and only then: the window that
  installs the pick still runs as the version it was until it restarts, and must not take the new pin
  away).
- **The server's version**: `vimp play` reads the oldest game a server lets in (`minClient` in its `/info.json`,
  from `vimp_min_client_version`) and stops before the game opens when this one is older. With `--match-version` it
  installs the server's version and joins: by its channel when it is the newest there, else pinned. A server that
  says no `minClient` (`off`, or older than this) is joined as always.
- Releases older than 0.2.2 (`OLDEST_PICK` in `cli/src/update.rs`) cannot be picked: they have no updater,
  so VI:MP could not come back from them.
- The game's client (vimp.dll in the layer's mods) follows on the next Connect, as after any
  update: a file that differs from the one beside vimp.exe is replaced, older or newer. Going back to a version from before
  `vimp.dll` also copies your settings to where it reads them ([RUNTIMES.md](RUNTIMES.md#the-clients-files)).

## Branches

```
feature branches ──> develop ──(beta pre-release v0.2.3-beta.N)──> testers
                        │
                        └──(merge when it is good)──> main ──(release v0.2.3)──> everyone
```

1. Features go into `develop`.
2. To hand testers a build: set `version` in `cli/Cargo.toml` (and `server`, `bot`) to `0.2.3-beta.1` (the
   next stable number with `-beta.N`; it is what the updater compares) and run `cargo update -w` so
   `Cargo.lock` follows, commit and push `develop`.
3. Fixes for testers: `-beta.2`, `-beta.3`... the same way.
4. When it is good: merge `develop` into `main`, set `version` to `0.2.3`, commit and push `main`.
   Stable and Beta both get it.

A push to `main` or `develop` that changes `version` in `cli/Cargo.toml` to one with no tag yet (or that changes
`release.yml` while the version has no tag, to retry one that did not come out, or
pushing a tag `v<version>` by hand) runs `.github/workflows/release.yml` on GitHub: it builds everything on Windows
(`vimp.exe`, `vimp-server.exe`, `vimp-bot.exe`, `vimp.dll` and its loader), runs the Rust tests, packs the zip with
`tools/package-release.ps1`, makes the tag `v<version>` on that commit and publishes the release with
the zip attached. A job of its own builds `vimp-server` on Linux (x64 and arm64, on Ubuntu 22.04) and packs it with
`tools/package-server.sh`; the release carries those archives too ([below](#what-a-release-needs)). A tag with a `-` suffix
becomes a pre-release; one without becomes a normal release marked latest. The tag must match
`version` in `cli/Cargo.toml`. Release notes come from `docs/releases/<tag>.md` if that file exists
(write it before tagging), otherwise GitHub writes them from the commits; the SHA-256 list is added
at the end.

The same zip can be built by hand: `tools\build.cmd`, then
`tools\package-release.ps1 -Version 0.2.3 -NuiCef <Chromium folder>` (the zip lands in `dist\`).

## What a release needs

- One asset named `*-windows-x64.zip`, with `vimp.exe` at its root or inside one folder (as
  `VI-MP-v0.2.3-windows-x64/`), and `SHA256SUMS.txt` beside it (the workflow uploads both).
- The experimental macOS launcher, `VI-MP-Launcher-v<version>-macos-universal-preview.zip`, on beta and stable releases.
  `.github/workflows/release-macos.yml` builds it from the tag and adds it some minutes after the release, with its
  SHA-256 in the notes. GitHub may have no Mac free, so `release.yml` tries three times (Apple silicon, Intel, Apple
  silicon), about 15 minutes each. If the release still has no Mac app, use **Re-run failed jobs**, or start
  **Release macOS app** by hand in the Actions tab with the tag (GitHub shows that button once the file is in `main`).
  A try that found no Mac leaves the run marked as failed, even when the next one added the app.
  It bundles the own-source NUI helpers, is ad-hoc signed and not notarized.
  Apple silicon gets experimental Play with a separate VODKA or WinMac and the Windows client; Intel is browse-only.
  It never matches the Windows updater suffix and does not replace the Windows asset.
- The installer `VI-MP-Setup-v<version>-windows-x64.exe` (docs/INSTALLER.md) is for new players
  (vimp.app/download hands it out). The updater never takes it: it does not end in `.zip`.
- The server alone, for people who host without the launcher ([HOSTING.md](HOSTING.md#1-start-a-server)):
  `VI-MP-server-v<version>-win64.zip`, `VI-MP-server-v<version>-linux-x64.tar.gz` and
  `VI-MP-server-v<version>-linux-arm64.tar.gz`, each with its line in `SHA256SUMS.txt`. No updater takes them: the
  Windows one does not end in `-windows-x64.zip`, which is the asset the updater looks for first (and the release
  always has it, so its fallback to any `.zip` is never used). Keep it that way when naming a new asset.
- Chromium for resource pages, `VI-MP-chromium-<CEF version>-x64.zip` ([below](#chromium-for-resource-pages)). It does
  not end in `-windows-x64.zip` either.
- Before installing, `vimp.exe` checks the zip's SHA-256 (worked out in `cli/src/update.rs`, no other program)
  against GitHub's digest of the asset and the zip's line in `SHA256SUMS.txt`. Both must agree when both are
  there; a release with neither is refused, and so is a file that does not match (it is deleted).
- HTTPS addresses under `https://github.com/VI-MP/VI-MP/releases/download/` are downloaded, and signed releases from
  updates.vimp.app (below), but nothing else (GitHub's
  redirect to its download host must be HTTPS too), except in a test with `VIMP_UPDATE_URL` (below). Versions
  before the move asked `github.com/bcortezf/VI-MP`, the repo's old name, which GitHub redirects to the new one; it
  stays trusted, as does `github.com/VI-MP/vimp/...` (a name it was to take), so no version stops updating. Since
  0.2.9-beta.5 the organization's names are trusted, and since the release after 0.3.0 the updater asks
  `VI-MP/VI-MP` itself.
- Updates replace the files beside `vimp.exe`. Never replaced: `config.ini`, `vimp.ini`, and any file
  already in the `server` folder (`server.cfg`, resources).
- A `vimp.exe` built in the repo (`target\release`) does not update itself.

## Chromium for resource pages

Servers' pages are shown with Chromium (CEF, [NUI-CEF.md](NUI-CEF.md)): about 190 MB zipped and 430 MB on disk, which
change only when `experiments/nui-cef/cef-pinned.cmake` moves to another CEF. So it is not in the main zip nor in the
installer, and updates stay small:

- The main zip has `nui-cef\` with VI:MP's own two DLLs and `chromium.txt`: the CEF version they were built for, and
  the name, size and SHA-256 of the Chromium zip. `tools/package-release.ps1` writes it.
- When the window opens and that version is not in place, the launcher downloads the zip from its own version's release
  in the background (`cli/src/chromium.rs`), checks size and SHA-256, unzips it into `nui-cef\` and writes
  `chromium-installed.txt` last. A cut download goes on from where it stopped, at the next start too. Playing does not
  wait for it.
- The client uses Chromium only when both files name the same version (`client/nui.cpp`, `preferredHelper`). Until then,
  or if the download fails, pages use WebView2.
- `auto_update=off` downloads nothing, Chromium included, and neither does `vimp play` by itself: the window does.
- Every release must carry the Chromium zip, also when its version did not change: new players get it from there.

To test it without GitHub, set `VIMP_CHROMIUM_URL` to a `file:///` address together with `VIMP_UPDATE_URL`. The ignored
test `chromium_live` installs it into a copy of a packed folder.

## Files that are not on GitHub

updates.vimp.app only says where files are; it does not decide what is safe to install. `vimp.exe` takes a file from it
(`https://updates.vimp.app/download/<tag>/<file>`) only when the release's `SHA256SUMS.txt` has a valid signature beside
it, `SHA256SUMS.txt.sig`: Ed25519 over the file's exact bytes, in hex, by one of `RELEASE_KEYS` in `cli/src/update.rs`.
The zip must be named after the version offered (`VI-MP-v<version>-windows-x64.zip`), so an old signed release cannot be
passed off as a new one. Files on this repo's GitHub releases need no signature, as always.

### The release key

The private key signs releases in `release.yml` (the Actions secret `RELEASE_SIGNING_KEY`). It never goes into the
repository or into Cloudflare: whoever has it, and the site, can install programs on every player's PC. Made once, on a
maintainer's PC (Git Bash has `openssl`):

```
openssl genpkey -algorithm ed25519 -out vimp-release-key.pem
openssl pkey -in vimp-release-key.pem -pubout -outform DER | tail -c 32 | od -An -v -tx1 | tr -d ' \n'
```

1. The second command prints the public key: put it in `RELEASE_KEYS`.
2. The whole text of `vimp-release-key.pem` is the secret `RELEASE_SIGNING_KEY` (Settings > Secrets and variables >
   Actions). Keep a copy of the file offline: without it, players on updates.vimp.app's files get no more updates.
   A release fails to publish when the secret is not the private half of one of `RELEASE_KEYS`.
3. Release a version with that `RELEASE_KEYS`. Only players on it or newer can take files that are not on GitHub.

To change the key, add the new one to `RELEASE_KEYS` in a release signed with the old one.

## Testing an update without GitHub

`VIMP_UPDATE_URL` replaces updates.vimp.app and GitHub's API, and `VIMP_FAKE_VERSION` the version vimp.exe believes it is:

```
set VIMP_UPDATE_URL=file:///C:/test/fake-api.json
set VIMP_FAKE_VERSION=0.2.0
vimp update
```

`fake-api.json` is one release object, or a list of them for Beta, with `tag_name`, `prerelease`, and an
asset with `name`, `size`, `digest` (`sha256:...`) and a `browser_download_url` (`file:///...` works, and so does
any host: only while `VIMP_UPDATE_URL` is set). It may also list a `SHA256SUMS.txt` asset. Without a SHA-256 the
update is refused, in a test too.
