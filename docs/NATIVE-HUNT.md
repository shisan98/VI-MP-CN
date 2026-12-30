# Finding what an unnamed native does

GTA VI 1.0.2.1 has about 6,830 natives. The NativeDB (`client/host/data/natives-1794606036.json`) lists all of them, but
4,776 have no name (`_0x<hash>`) and 548 have no known parameters. Some are stubs that do nothing: for example,
`IS_PED_GOING_INTO_COVER` and `IS_PED_AIMING_FROM_COVER` always answer 0.

The game's own scripts call these natives all the time. Watching which ones an action uses, and with what arguments,
is the quickest way to tell what one does. `vimp.dll` can hook every handler for this. `tools/native_hunt.py` reads
what it logs.

## 1. Count while doing the action

The native console works in a server on your own PC (join `127.0.0.1`), or in one that sets `vimp_dev_tools on`. It is
shut everywhere else, also before you join: a `vimp-natives.run` left in `%APPDATA%\ViMP\client` waits until then.

In game, open the native console with the key left of 1 (\`). VI:MP's F8 console is a different one.

1. Stand still somewhere quiet and type `trace count 10`. This is the **base**: what the scripts call anyway.
2. Type `trace count 10` again, and do the action during those 10 seconds: take cover, crouch, open a door, start
   a car. Do only that action.
3. A notification says when each count is done. Both counts go to `vimp-trace.log`, in the client's data
   folder (`%APPDATA%\ViMP\client`).

## 2. Compare the two counts

```
python tools/native_hunt.py counts vimp-trace.log
python tools/native_hunt.py diff vimp-trace.log --base 1 --action 2 --run vimp-natives.run
```

`counts` numbers the count sessions in the log.

`diff` lists the natives the action used that the base did not, or used at least 3 times as often (`--ratio`).
Unnamed natives come first, then those the base never called. Within each group the rarest come first, because a
native called once or twice during the action is usually the one that matters.

`--run` writes a `vimp-natives.run` with a `trace 0x<id>` line for each unnamed one (100 at most, `--max-trace`).

## 3. Log their arguments

1. Put that `vimp-natives.run` in that folder. The console runs the file each time it changes, even with the
   console closed.
2. Do the action again.
3. Type `untrace` in the console.

Each distinct call goes to `vimp-trace.log` with its arguments, its result and the script thread that made it.

```
python tools/native_hunt.py calls vimp-trace.log
python tools/native_hunt.py calls vimp-trace.log --native 0x588B18CEA936D6EB
```

`calls` groups the traced calls by native: how many distinct calls, from which threads, and a few examples.

## 4. Name it

Before you name a native, check it a second way:

- **Read its handler in the exe.** What it builds or changes, such as a task type or a ped flag.
- **Or call it from the console** with the arguments the game used, and watch what happens.

Then add the name to `tools/natives_vimp_names.json` and say in `how` how it was found. `tools/gen_docs_catalog.py`
and `tools/gen_fivem_natives.py` use that name instead of `N_0x<hash>`. A native the NativeDB names wrongly goes
under `corrections` instead, with its right name (or `null` to leave it unnamed) and the evidence in `how`. One piece
of evidence is the hash rule: a GTA VI id is the GTA V or RDR2 id with its 32-bit halves swapped and every bit
inverted, so a match in alloc8or's GTA V or RDR2 NativeDB names it. Never use a native in `client/` on a guess
(AGENTS.md).

Parameters the NativeDB has wrong go under `param_types` and a second name for a native it already names under
`aliases`, both in that same file. Never edit `client/natives_fivem.inc`, `dotnet/**/*.g.cs` or
`docs/natives-*.json` by hand: they are generated, and the next person who runs the generators undoes the edit.

## Notes

- Calls made by `vimp.dll` are left out. Only the game's own scripts are seen,
  so with other players nearby, the natives VI:MP calls on their copies do not show up.
- The tracer takes at most 1,000 natives at once and logs 40 distinct calls of each.
- `tools/native_hunt.py` takes names and parameters from `client/host/data` (`--data` to point
  elsewhere). Without it, it still compares the counts.
