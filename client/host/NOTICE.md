# Third-party material in `client/host`

## ViceHook (MIT)

`core.cpp`, `input.cpp`, `overlay.cpp`, `spawn.cpp`, `console.cpp`, `trace.cpp`, `loader.cpp`, `invoke.h`, `types.h`
and the tests are adapted from [ACDevkit/vicehook](https://github.com/ACDevkit/vicehook), branch `larp-support`, commit
`ca2620d665cec897908921f0de695bd77e7951a2`. Copyright (c) 2026 Ethan Aldrich, MIT ([LICENSE-ViceHook](LICENSE-ViceHook)).

What VI:MP changed: it is part of `vimp.dll` and no longer loads plugins (nor reloads them, shows a menu or carries
the spawn lab); the overlay keeps drawing over the game when it is not in front and repaints only what changed; a
native that faults gives back the lock the natives share (`native_lock.h`, VI:MP's own, from findings of ViceX by
Draco); the elected game script also ticks when it checks whether to exit; the loader loads `vimp.dll`; names, logs and the interface (`host.h`) are VI:MP's.

## GTA VI NativeDB (CC BY 4.0)

`data/natives-1794606036.json` is the GTA VI NativeDB from
[ScriptHook VI](https://github.com/modpapi/scripthook-vi) (`nativedb/db/1794606036/native_table_full.json`,
commit `505c54a`), licensed under [CC BY 4.0](https://creativecommons.org/licenses/by/4.0/)
(`data/LICENSE-nativedb`). It is included unchanged.

`natives.h` and `native_table.inc` (the console's and tracer's name table) are adapted
from it: `tools/gen_host_natives.py` turns each entry into a C++ wrapper and a table row.
Names, ids, argument types and confidence come from that database; the host binds each id to its
handler in the running game itself.

The licence covers only the rights its contributors hold in the database. It grants nothing over
GTA VI or other Rockstar Games / Take-Two material or trademarks.

No code from ScriptHook VI is used. `docs/HOST-SPAWNING.md` cites findings from its documentation, marked
*(SHVI)* there.

## MinHook (BSD 2-Clause)

The client links [MinHook](https://github.com/TsudaKageyu/minhook) v1.3.3 by Tsuda Kageyu, fetched at
build time. Copyright (C) 2009-2017 Tsuda Kageyu. BSD 2-Clause licence: `third_party/licenses/MinHook-LICENSE.txt`.
