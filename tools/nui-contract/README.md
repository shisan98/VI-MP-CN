# Chromium NUI contracts

From the repo root:

```sh
python -m pip install playwright
python -m playwright install chromium --only-shell
python tools/nui-contract/test_browser_contract.py
```

Use `--chromium /path/to/chromium` for an existing browser. The test extracts
`ROOT` and `SHIM` directly from `cli/src/nui.rs`, loads them in Chromium at their
production origins, and intercepts all requests with local in-memory fixtures.
The synthetic host stands in for the native WebView2 IPC boundary; it does not
simulate iframe DOM, origin checks, storage, focus styles, or message queues.

These tests cover page message delivery, callback correlation, origin isolation,
sandboxed personal previews, URL rewriting, and focus/restart behavior. They do
not validate game input, CEF/native IPC, Win32 windows, asset response headers
from the Rust host, media playback, rendering, or in-game performance.

Optional: `--trace /tmp/nui-contract.json.gz` records a real Chromium DevTools
trace of the synthetic fixture. On Windows, choose a path under your temp
directory instead. This produces no traces from the game or personal browsing.
