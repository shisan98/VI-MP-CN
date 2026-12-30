# World markers: what the game has

Date: December 23, 2026. Game build 1.0.2.1. How to use them from a script is in
[CLIENT-API.md](../CLIENT-API.md#world-markers); this note is what was found behind `CreateWorldMarker`, so nobody has to
look for it again.

## How each thing was checked

| Mark | Means |
|---|---|
| **Seen** | Drawn in the game under VI:MP 0.3.8, next to a chevron as a control |
| **List** | Read from the game's own list of types in memory, in a running game (read only) |
| **Exe** | Read in `game_scarlett_master.exe`, not tried in the game |
| **Script** | Used by one of the game's own scripts |

## Names

A type is the joaat of `markertype_` and a word, as in RDR2. `markertype_arrow` gives `0x0C5B4035`, the chevron. The same
rule gives the hashes of RDR2's known marker types (its ring, cylinder, halos, sphere, cube and digits), which is what
confirms it: one prefix for all of them is not a collision.

## The types `CreateWorldMarker` can draw

The game looks the type up in a sorted list (`0x999F450`: a pointer, then a `uint16` count; 16-byte entries of hash and
definition). That list has three entries:

| Type | Hash | Evidence |
|---|---|---|
| `markertype_arrow` | `0x0C5B4035` | Seen, List, Script (`stuntpromoterdirectedstunt06`) |
| `markertype_cylinder` | `0x94FDAE17` | Seen, List, Exe, Script (`substationspuzzlelocation13`) |
| `markertype_ring` | `0xEC032ADD` | Seen, List, Exe, Script (`stuntpromoterdirectedstunt06`) |

It was read on a VI:MP server. Story mode was not checked, and could load more.

A type that is not in the list makes the create function answer `0`. `worldmarker::make` in `client/vimp.cpp` only refuses
an id below `0`, so the script gets a handle for a marker that does not exist.

### Not in this game

RDR2 types that this list does not have. The first four were sent and got id `0`; the next four were sent too and drew
nothing; the others were not sent.

| Types | Tried |
|---|---|
| `markertype_halo`, `_halo_point`, `_halo_rotate`, `_sphere` | Id `0` in `vimp.log` |
| `markertype_cube`, `_finishline`, `_num_0`, `_num_1` | Drew nothing |
| `markertype_num_2` to `_num_9` | Not in the list |
| `markertype_barrel`, `_finishbuoy`, `_fire`, `_fire_2`, `_fx_fire`, `_fx_smoke`, `_fx_target_smoke`, `_fx_arrow_fire` | Not in the list. These eight names give RDR2's hashes, but nothing else confirms them |

## The marker structures

`0x3EE3A8EDB00C611A` takes a pointer to an object whose first field points to a type record, with a 64-bit hash at `0x10`.
The game accepts five of them (dispatcher at `0x29EB250`). `CreateWorldMarker` fills the first one, and the offsets it uses
are the ones the game reads. The other four are **Exe** only: VI:MP cannot make them today.

| Record hash | Fields the game reads | Types named by the code next to it |
|---|---|---|
| `0x5BEAAD65474B79D6` | type `0x08`, position `0x18`, colour `0x28`, rotation `0x38` (radians), scale `0x48`, opacity `0x58` | The three above |
| `0xC712DB1799A73039` | position `0x08`, vectors `0x18` and `0x28`, float `0x38`, byte `0x3C` | `0x3485CA1F`, `0x35344D2B` |
| `0xE13A804E0E7E7522` | position `0x08`, bytes `0x18` to `0x1A`, float `0x1C`, eight optional floats `0x20` to `0x58` (each followed by a "set" byte) | `0x94FDAE17` |
| `0x6529C699C1471283` | position `0x08`, vector `0x18`, float `0x28` | `0x0EB1FE70` |
| `0xE29F10F0F1BA392D` | byte `0x08`, position `0x18`, vector `0x28`, float pairs `0x38` and `0x40` | `0xC7928B7E`, `0x6538C6CC` |

The last column comes from the order of the classes in the exe and was not traced in the game.

The types other than the cylinder are in a second list (`0x914B398`, same form), which has six entries: `0x0EB1FE70`,
`0x3485CA1F`, `0x35344D2B`, `0x6538C6CC`, `0xC7928B7E` and `0xF9C16FDB` (**List**). None has a known name, and none was seen
drawn. The scripts that make these structures are the street races, the stunt trials and the stadium jump, so they are
probably start lines, gates and target zones.

## Related natives

| Native | What is known |
|---|---|
| `0x3EE3A8EDB00C611A` | Creates a marker from the object above and returns its id |
| `0xAD5DE3C4D6CD6A2C` | Removes one by id |
| `0xF328ABEBE20D5E19` | Changes one that exists, from how the game's scripts call it. Not called by us |
| `0xDB107A3FA834D989` (`ADD_DECAL`) | Answered `0` for types 1010, 1015, 1030, 1110, 3008, 9000 to 9003 and 9007. The game's scripts give a hash there (`0x85CA62AE`), not a number. That hash was not tried |

## Still open

- The six types of the second list: watch a street race, a stunt trial and the stadium jump in story mode.
- The list of types in story mode.
- Whether `0xF328ABEBE20D5E19` can move or recolour a marker, which would save the delete and create.

## Sources

- Native names and notes: [openRAGE](https://github.com/ragetools/openrage), [VISE](https://github.com/letilav0/VISE) and
  [The6ScriptHelper](https://github.com/SuriMax2/The6ScriptHelper).
- RDR2's marker types: [rdr3_discoveries](https://github.com/femga/rdr3_discoveries/blob/master/graphics/markers/marker_types.lua).
- Colour names: [gta6-hash-database](https://github.com/NotHGM/gta6-hash-database).
