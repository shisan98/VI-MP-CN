# GameHost: the client-to-game boundary

GameHost is a C++17 **source contract** for VI:MP's own client code. It gives a
built-in client subsystem an interface that can also be implemented by an
offline fake. It is not a public DLL ABI, an API for loading third-party
plugins, a new wire protocol, or a replacement for the resource scripting API.

The default path remains the existing launcher, the existing game runtime,
and the VI:MP client. The boundary is **inside** that client, over VI:MP's own
host ([`client/host/`](../client/host/host.h)): the part of `vimp.dll` that finds the game, runs
its scripts on the game's thread, calls natives, reads the keys and draws the overlay.
It does not change a player's installation, or make a Windows renderer work on macOS.

## Using the boundary

- For host metadata and lifecycle, include
  [the portable contract](../client/gamehost/contract.h) and [host metadata](../client/gamehost/host.h).
  At startup the client logs the compiled version, backend and capability mask. A compatible major
  version and a sufficient minor version are necessary but do not imply that
  a particular operation is available: check its capability separately.
  Capability flags describe host services, not runtime evidence that the
  game is initialized, a resource is loaded, or a rendered frame is visible.
- Built-in script registration is owned by the registering module. Registration
  requires both register and unregister operations, the module, and a non-null
  entry point. A false result means no call was dispatched. A true result
  means the host operation was dispatched, **not** that a game script ran.
  Teardown uses the same module owner. Do not add independent calls to both the
  adapter and the host for the same registration.
- Keep the host's own signatures in the backend. Preserve callback order, thread
  affinity and lifetimes when moving a caller. Do not invoke game operations
  from arbitrary network or browser callbacks.
- Resource authors should continue using the existing
  [client API](CLIENT-API.md) and [NUI](NUI.md) documentation. Network or
  resource version negotiation is independent of the GameHost API version.

The migrated production callers are the three built-in script registrations,
module teardown and game-thread yields (`lifecycle.h`), the three UI key handlers,
keyboard/pad frame blocks and optional merged controller reading (`input.h` /
`active_input.h`), the built-in HUD and standalone preview (`renderer.h`), named
and core entity-model reads and every existing native-availability probe (`natives.h`),
all nine existing entity creation calls (`spawn.h`), and the game build
query (`runtime.h`). The renderer is link-time selected; the input provider is
compile-time selected. Both use `client/host` in-game.

The optional `gamepadSupported()` probe says whether the host reads pads; a connected
pad at rest is not the same as absence, disconnection or loss of focus. The build
query is uncached; unknown values never become a known build.
Entity creation retains caller-owned cancellation and validation. The adapter
forwards the complete model key and opaque entity identity and reports what the
backend returned, not a guarantee that the entity is live.

`nui_status` in F8 reports current local helper/page/surface state and cumulative
in-frame submissions. It does not sample the screen or claim that a page rendered
on Windows or macOS. The HTML engine and compositors themselves are unchanged.

The dependency guard (`tools/check_gamehost_boundary.py`) audits first-party
production source against `client/host/host.h`. All its services used by the client
route through the adapters when called directly; the existing resource marshaller uses the private
`vimp::gamehost::detail::ScriptCells` transport without changing resource validation,
argument encoding, return cells or the public scripting API. This is source
isolation, not permission to call arbitrary
new natives. Generated native wrappers and legacy access remain.

Phase 3 moves direct qualified native-wrapper call sites into four typed domains:
320 of the 930 there were when it was written. With `develop` as of 2026-12-22
merged in, the lexical inventory counts 695 outside adapters (including 461 entity
and 113 task sites), plus 394 `gta::invoke` sites and 37 low-level `gameBase`
references. Counts are not
native catalogue coverage or a measure of in-game correctness. `--inventory-json`
reports exact source locations and distinguishes owned, unmigrated and legacy
references; do not infer gameplay support from static counts.

- Entity observation: existence, coordinates (all four float lanes), heading and
  speed, with no cache or implicit existence check.
- Vehicle services: current engine/body health, existing door unlock and three
  current-frame density settings in their existing order.
- Ped observations: local identity/index, selected movement and current vehicle
  states; raw predicate values and both opaque entity cells are retained.
- Camera presentation: query fade and preserve the exact existing immediate script
  camera renderer toggle. Other camera operations and NUI compositors are unchanged.

The guard enforces that fully migrated qualified operations stay in the adapter;
partially migrated operations remain visible in the inventory. An intentional
legacy exception must be reviewed. The guard is a lexical inventory, not a full
C++ semantic analyser.

## Capability scope in v1.2

| Capability | What it means (and what it does not) |
|---|---|
| `script_lifecycle` | Built-in script registration and module-owned teardown; not resource hot reload. |
| `keyboard_events` | Delivery of keyboard transitions; not focus ownership or synthetic input. |
| `input_blocking` | Suppress the documented input groups for a frame; not capture of unrelated apps. |
| `overlay_drawing` | Immediate 2D primitives; not Chromium, WebView2, NUI composition or an FPS guarantee. |
| `entity_model` | A typed entity-model read; not a generic native invoker. |
| `runtime_info` | Game build stamp; not a statement that the build is supported. |
| `gamepad_query` | Compiled query interface; the connected device is checked separately. |
| `entity_spawning` | Existing object, ped and vehicle creation on the script fiber; not network ownership or a liveness guarantee. |
| `native_availability` | Existence check for an already declared native ID; not permission, safe invocation or gameplay verification. |
| `entity_observation` | Migrated existence, coordinate, heading and speed queries; not a simulation. |
| `vehicle_services` | Current health, unlock and frame density operations; not ownership. |
| `ped_observation` | Selected ped and player states; not an animation replay guarantee. |
| `camera_presentation` | Existing fade query and immediate script camera renderer toggle; not browser visibility. |

## How to add a backend or domain

1. Name a concrete client call site that needs the abstraction. Start with the
   smallest operation that expresses its existing behavior.
2. Implement it first on the shipped backend. Preserve who owns data and when a
   callback's data is valid. Do not invent a game native or infer a capability
   from the OS name.
3. Run a fake host against both the success and unavailable paths. Migrate the
   caller once it gives the same result on the supported path. Avoid runtime
   fallback that repeats an operation with side effects.
4. For an alternate backend, use its supported API; leave unimplemented
   capabilities off. Passing the portable checks does not qualify a new backend
   for a release.

The separation between session logic and game access in
[Galahad's VIMP](https://github.com/Galahad555/vimp/blob/8d0762f11e05f391fc92f9bfb9fb00a88e33dbcb/README.md),
the separately named client adapter in
[AmericasM](https://github.com/Vonsek/AmericasM/blob/1f6f8edbe01fa6ea64bb4925608823db0a069b0b/crates/americasm-client-asi/Cargo.toml#L8-L19),
and the modular client dependencies in
[FasterMP](https://github.com/traidy2222/FasterMP/blob/c64de9ba4187346b87a7b144285ca4f49ce88918/mods/sixm/Cargo.toml#L8-L34)
are design references, **not** runtime or source dependencies.

## Verification and release boundary

Run the portable metadata, fake script-owner, input and typed model-read checks from the repository root:

```sh
c++ -std=c++17 -Wall -Wextra -Werror client/gamehost_contract_test.cpp client/gamehost/host.cpp -o /tmp/gamehost_contract_test
/tmp/gamehost_contract_test
for name in gamepad runtime presentation; do
  c++ -std=c++17 -Wall -Wextra -Werror "client/gamehost_${name}_test.cpp" -o "/tmp/gamehost_${name}_test"
  "/tmp/gamehost_${name}_test"
done
python3 tools/check_gamehost_boundary.py --self-test
python3 tools/check_gamehost_boundary.py
# Optional machine-readable source inventory (does not certify gameplay)
python3 tools/check_gamehost_boundary.py --inventory-json
```

The Windows CI job also links `gamehost_adapter_test` to the production
adapters and recording stubs of the host. The separate ped and camera
contract tests compare their production adapters with recording host calls. It checks dispatch
order, payloads, masks, return values, opaque identity and absence cases. The F2/F8
preview smoke test renders two synthetic scenes and checks dimensions, non-flat
panel content and distinct frames. Neither test starts the game or measures HTML
NUI visibility. Also compile the normal Windows client (`vimp`). Before
claiming live parity, compare the existing launcher flow against the changed
client in a private test session:

| Check | Required observation |
|---|---|
| Start and stop | Same profile and server; client reaches gameplay; callbacks are not duplicated on restart. |
| Input | A single key transition reaches the focused handler once. Closing a focused menu does not also trigger the game action. Inputs work again after release. |
| Rendering | Actual overlay pixels and interaction in the game window, including after resize. Logging a frame or creating a surface is insufficient. |
| Native calls | A known entity with a nonzero upper half in its model key yields the same full 64-bit result as the baseline. |
| macOS compatibility path | Check the real game window, menu interaction and focus restoration separately; Windows CI or a standalone browser is not evidence of Mac parity. |

These are acceptance checks, not completed gameplay results. Game recordings,
per-run logs and the private sync-bot harness do not belong in this API.
