# Vehicles: notes from Kerosene

What matters to VI:MP from
[`Kerosene/research/vehicles/NOTES.md`](https://github.com/ACDevkit/Kerosene/blob/main/research/vehicles/NOTES.md).

| Topic | VI:MP | Kerosene |
|-------|-------|----------|
| Variant / preset | `NODE_VEHSTATE` preset + `_APPLY_VEHICLE_PRESET_BY_HASH` | The same, plus police presets in `vehicles.txt` |
| RGB paint | Always on: PAINT1/PAINT2 items in the extended VEHSTATE | `vehcustom.cpp`, natives `0x5F92584040AFFA8B` / `0xF8D9720AB9633C40` |
| Police siren | Always on: the `kSiren` flag + 4 part IDs (#70) | `siren.cpp`, `vmods::addPart` |
| Nitro | Not synced (local, trainer only) | Capacity natives in `vehcustom.cpp` |

0.2.x clients ignore extra bytes in VEHSTATE; the `kPaintKnown` flag (128) says that 8 bytes of paint items follow.

The slot reader answers 0 for an empty slot or a vehicle without mods, and -1 for a vehicle it cannot resolve; neither is
an item. The fit and remove natives do not check that the vehicle has a mod component (`vsync::kLookComp`), so the client
does before it calls them.

The slot reader answers 0 for an empty slot or a vehicle without mods, and -1 for a vehicle it cannot resolve; neither is
an item. The fit and remove natives do not check that the vehicle has a mod component (`vsync::kLookComp`), so the client
does before it calls them.

Measured in the game (1.0.2.1) on its 234 cars and bikes, with the same natives:

- An item reads back one or two frames after the fit, over a second later when video memory is full.
- Fitting and removing body parts every two or three frames on several cars closed the game twice (an access violation in
  the game's own threads, about 10 to 20 s in). At one change per 350 ms it held (`client/tuning_pace.h`).
- "Read back" does not mean "makes sense": a snorkel fits on a supercar. Which slots a model shows is in the model's kit
  in `vehicle_metadata`.
- The game never took a window tint, a tyre type, a suspension part or an interior colour through this native.
- `front bumper` pushes out splitter, canards, tow strap and bull bar; `rear bumper` diffuser and tow hook; a livery the
  stripes; a roof scoop the roof rack and roof lights.
