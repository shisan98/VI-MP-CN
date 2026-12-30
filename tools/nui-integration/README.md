# Windows NUI helper integration test

From the repository root, use Python 3.9+ in an interactive Windows desktop session with the matching runtime installed:

```powershell
py -3 tools/nui-integration/run.py --host target/release/vimp.exe --surface
py -3 tools/nui-integration/run.py --host path/to/cef/runtime/vimp_nui_game.exe --surface --input --profile
```

Use the built CEF **game** helper with its adjacent files, not the standalone CEF preview.
The test only launches the helper on a short-lived loopback connection against a synthetic Win32 window.
It does not launch GTA VI, install or replace any files, or connect to a server. It uses synthetic assets
and a temporary browser profile. The executable's output and recent helper logs are printed on failure;
a successful run prints one JSON record to stdout, including the number of contained Windows job processes.
The helper must exit and leave no active processes in that job. Capture this record if comparing builds:
`py -3 tools/nui-integration/run.py --host path/to/helper.exe --surface > result.json`. If capture is unavailable in a runner, omit `--surface`
to test the browser/IPC only; `"surface_paint":null` is **not** a paint pass.

The test needs a real callback from a browser page, a 200 and 206 resource read, a game message, a
callback reply acknowledged by the page, storage retained after dropping and re-adding the resource,
separate storage for a second concurrent resource, and a clean helper exit after socket EOF. `--surface` also samples a known colour from the shared BGRA image;
and `--surface --input` additionally verifies a click and one synthetic UTF-16 character through the candidate's
private shared input ring. It does not type into system windows or play the game. These checks do not verify
the GTA VI compositor, game-side input hooks, or DevTools. Use [the game fixture](../../testdata/nui-lab/README.md)
for those checks. `--profile` starts the host's native recording, stops it early, and validates a single
trace in the isolated browser data directory. A pass requires the declared backend, root readiness, and
callback timing. Requested surface or input checks also require their trace events. Use
`--profile --profile-backend WebView2` when testing a WebView2 helper that supports native traces.
The JSON report includes the verified event counts; omit `--profile` for older helper builds.
This is a host trace, not a Chromium renderer CPU/memory recording.

Portable harness tests (mock peer, not a browser):

```text
cd tools/nui-integration
python -m unittest -v
```
