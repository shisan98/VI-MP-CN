# C#

A resource's C# runs as it does in FiveM, on the server and in the players' games. It uses FiveM's C# API
(`CitizenFX.Core`): `BaseScript`, `EventHandlers`, `Exports`, `[Tick]`, `[Command]`, `API.*`. It runs next to the
resource's Lua and JavaScript and talks to them. It runs in .NET 10 instead of Mono.

- [Server C#](#server-c): always on. It needs the .NET 10 runtime.
- [Client C#](#client-c): always on. It needs the .NET 10 runtime, and runs in a process that Windows locks up.

VI:MP's main zip carries the C# API (a `cs` folder) and the `vimp.dll` built for it. The .NET 10 runtime (a
`dotnet` folder) is in the release's [runtimes zip](JAVASCRIPT.md#the-runtimes-zip): extract it once into the VI:MP
folder, on the server and on each player's PC that runs C#.

## Server C#

### What it needs

1. Extract the [runtimes zip](JAVASCRIPT.md#the-runtimes-zip) into the server's VI:MP folder: the .NET 10 runtime
   goes into a `dotnet` folder beside `vimp-server`
   (`tools\fetch-dotnet.ps1` downloads it, checked against Microsoft's SHA-512), and the C# host in a `cs` folder.
   Without the `dotnet` folder, `vimp-server` takes `dotnet` from the PATH (the .NET 10 runtime or newer). Players
   need nothing.
2. A build of your own puts the C# host in `target\release\cs` (`tools\build.cmd`, when a .NET SDK is installed),
   or:

   ```
   dotnet build dotnet\CitizenFX.Core.Server -c Release -o <the server's folder>\cs
   ```

3. A resource names its assemblies as in FiveM, with the `.net.dll` ending:
   `server_script 'MyResource.Server.net.dll'`. A library it uses (Newtonsoft.Json...) goes beside it, in the same
   folder.

When the first C# resource starts, the console says `[cs] .NET 10.0.16 runs the resources' server C#`.
When .NET cannot start, the resource's Lua still runs and a line says why its C# does not. Two examples:

- `.NET not found (dotnet): extract the release's VI-MP-runtimes zip into VI:MP's folder (its dotnet folder goes beside vimp-server), install the .NET 10 runtime or newer, or
  set vimp_dotnet`;
- `the C# host is not there (...)`.

| Convar | Default | What it does |
|---|---|---|
| `vimp_dotnet` | `dotnet\dotnet.exe` beside `vimp-server` (on Linux `dotnet/dotnet`, the .NET runtime's own archive extracted as `dotnet`), else `dotnet` on the PATH | Another .NET program |
| `vimp_csharp_host` | `cs\CitizenFX.Core.Server.dll` beside `vimp-server` | Where the C# host is |

There is no switch: to leave a resource's C# out, do not start the resource. `vimp_csharp`, which turned it on up to
0.3.8, is ignored.

### Writing a resource

A resource is a class library. It builds against VI:MP's `CitizenFX.Core.Server.dll`, as a FiveM resource builds
against FiveM's `CitizenFX.Core.Server` package:

```xml
<Project Sdk="Microsoft.NET.Sdk">
  <PropertyGroup>
    <TargetFramework>net10.0</TargetFramework>
    <AssemblyName>MyResource.Server.net</AssemblyName>
  </PropertyGroup>
  <ItemGroup>
    <Reference Include="CitizenFX.Core.Server">
      <HintPath>path\to\cs\CitizenFX.Core.Server.dll</HintPath>
      <Private>false</Private>
    </Reference>
  </ItemGroup>
</Project>
```

```csharp
using System;
using System.Collections.Generic;
using System.Threading.Tasks;
using CitizenFX.Core;
using CitizenFX.Core.Native;

public class Bank : BaseScript
{
    public Bank()
    {
        EventHandlers["bank:deposit"] += new Action<Player, int>(([FromSource] player, amount) =>
            Debug.WriteLine($"{player.Name} puts in {amount}"));
        Exports.Add("balance", new Func<string, int>(id => 100));
    }

    [Command("bank")]
    private void BankCommand(int source, List<object> args, string raw) => Debug.WriteLine($"bank {raw}");

    [Tick]
    private async Task EveryMinute()
    {
        await Delay(60000);
        TriggerClientEvent("bank:interest", 1);
    }
}
```

`dotnet/tests/Demo` is a whole resource, used by the tests.

A FiveM resource's `.net.dll`, already built against FiveM's package, loads too. Its references to
`CitizenFX.Core.Server` and `CitizenFX.Core` lead to VI:MP's assembly. What it uses must exist here, under the same
name and signature (below). A method that uses something missing throws when it is called; the rest of the resource runs.

### What a script has

FiveM's server C# API, the common part of it:

- **`BaseScript`**: every class of the assembly that derives from it is made when the resource starts, as in FiveM.
  - `EventHandlers["name"] += ...`, `Exports`, `Players`, the `Tick` event;
  - `Delay(ms)`, `TriggerEvent`, `TriggerClientEvent` (to all, or to a `Player`), `TriggerLatentClientEvent`;
  - `RegisterScript`, `UnregisterScript`, `GlobalState`.
- **Attributes**: `[EventHandler("name")]`, `[Tick]`, `[Command("name", Restricted = ...)]` and `[FromSource]`.
  - A `[FromSource]` parameter gets the player who sent the event: a `Player`, or its id as a string or a number.
  - As in FiveM's C#, an event handler also gets net events from players. Check who sent them.
- **Arguments** become the handler's parameter types, as in FiveM:
  - numbers become any number type, and a map becomes an `ExpandoObject` (use `dynamic`) or a `Dictionary`;
  - an array becomes a `List<object>`, a `List<T>` or a `T[]`;
  - a function becomes a `CallbackDelegate` or a `NetworkCallbackDelegate` (whose answer is awaited), and a vector becomes a `Vector3`.
- **Exports**, both ways with Lua and JS:
  - `Exports.Add("name", fn)` adds one, and `Exports["res"].name(args)` calls one, with `dynamic`;
  - an export that returns a `Task` answers later, as FiveM's `__cfx_async_retval`: a Lua caller in a thread waits
    for it, and a C# caller gets a task to `await`.
- **Players**:
  - `Players[id]`, and `foreach` over `Players`;
  - `Player.Name`, `Handle`, `Ping`, `EndPoint`, `Identifiers["license"]`, `Character`, `State`, `Drop`,
    `TriggerEvent`.
- **State bags**: `GlobalState`, `Player.State` and `Entity.State`, with `["key"]` and `.Set(key, value, replicated)`.
- **Natives**:
  - `API.*` has, with FiveM's signatures, the server natives VI:MP has ([SERVER-API.md](SERVER-API.md)): players,
    convars, commands, KVP, resources, state bags;
  - `Function.Call(Hash.NAME, ...)` calls any other one.
- **Other classes**:
  - `Debug.WriteLine` writes to the server console as `[resource] ...`;
  - `Vector2`, `Vector3`, `Vector4`, `Quaternion`, `MathUtil`, and `Entity` (`Position`, `Rotation`, `Heading`, `Velocity`,
    `Model`, `Type`, `Owner`...), `Ped`, `Vehicle`, `Prop`;
  - all of .NET 10: `HttpClient`, files, sockets...
- **Threads**: a script's code runs on one thread, the script thread, as in FiveM.
  - `await` comes back to it, in the same tick or the next one.
  - Natives can only be called from it: after a `Task.Run`, or after an `await` with `ConfigureAwait(false)`, come
    back to it before calling one.

### How it works

- `vimp-server` starts one .NET process the first time a resource with C# starts (`server/src/bridge.rs`): the host,
  `dotnet/CitizenFX.Core.Server`.
- Each resource gets its own load context, with its own copy of the API, as each FiveM resource gets its own
  AppDomain. It unloads when the resource stops.
- As with JavaScript, the API is the resource's Lua state underneath (`server/src/prelude_runtimes.lua`):
  - a native is the Lua function of the same name;
  - a C# handler or export is a function reference (`resource:csN`) that Lua keeps;
  - so Lua, JavaScript and C# share the same events, exports, commands and state bags, in the same order.
- Calls are synchronous both ways, and they nest. The server and .NET talk over .NET's stdin and stdout, in the same
  frames as Node. Values cross as msgpack, as in FiveM.

### Limits, for now

- **Speed.** A native call goes to another process and back: about 36 µs, measured on Windows with .NET 10. That is
  as fast as server JavaScript, but slower than FiveM's natives, which are calls inside one process.
- **The API** is FiveM's common part (above). Missing, for example: `Player.Tokens`, and the natives VI:MP's server does not have.
- **`Function.Call` by FiveM's hash value**: a FiveM assembly built with FiveM's `Hash` values does not find
  VI:MP's natives that way. `API.*` and `Hash` built against VI:MP work.
- **resmon** counts a C# resource's ticks with its Lua. Its memory column is still the Lua state's only.
- **If .NET stops** (a crash), the C# of every resource stops until the server restarts. The console says so once.
- **Numbers as text** are the same on every server, whatever its Windows language: `1.5`, not `1,5`.
- **Tried with** vMenu's server, unmodified: built for .NET Framework against FiveM's own package.

### Tests

`cargo test --release -p vimp-server csharp`:

- It builds the host and `dotnet/tests/Demo`, whose C# and Lua halves call each other: events both ways, net
  events with `[FromSource]`, exports both ways, async ones too, commands, `[Tick]`, `Delay`, state bags, KVP, a
  vector, and an error that does not stop the rest.
- It stops and restarts the resource, and checks the message for a missing host.

The tests need a .NET 10 SDK and are skipped with a note when there is none.

## Client C#

See [Game frame capture](CLIENT-API.md#game-frame-capture) for `TakeVimpScreenshot`, its parameters, return value and a client example.

A resource's `client_script 'MyResource.Client.net.dll'` runs in the games that run C#, with FiveM's client C# API.
The server sends a resource's `.net.dll` client scripts only to those games (`HELLO_CS`, [PROTOCOL.md](PROTOCOL.md)):
the others run its Lua and, if they run it, its JavaScript, as before.

**It runs in a box.** A server's C# is somebody else's program, and .NET lets a program do anything. So it runs in a
process of its own, `vimp-cs.exe`, that Windows locks up: no files, no network, no other programs, no screen or
keyboard ([SECURITY.md](SECURITY.md)). What a script does goes through `API.*`, events, exports and KVP, as in Lua:
`HttpClient`, `File` and `Process` throw. For the web, ask the server.

### What it needs

1. **VI:MP's release** has it: its `vimp.dll` is built with `-DVIMP_CSHARP=ON`, and beside `vimp.exe` is the C#
   API (`cs`: `CitizenFX.Core.Client.dll`, its `runtimeconfig.json` and `vimp-cs.exe`). The .NET 10 runtime (`dotnet`) comes in the
   [runtimes zip](JAVASCRIPT.md#the-runtimes-zip), extracted once into the VI:MP folder. To build it yourself (no .NET files are needed to build `vimp.dll`; the .NET SDK builds
   the API beside it when it is found):

   ```
   cmake -S client -B build\client -A x64 -DVIMP_CSHARP=ON
   cmake --build build\client --config Release
   ```

   `vimp.dll` takes the `dotnet` and `cs` folders beside the `vimp.exe` that started the game, else the ones beside
   `vimp.dll`. Without a `dotnet` folder, it takes the .NET 10 runtime installed on the machine.
2. **Windows.** Under Wine, Proton or CrossOver there is no such box, so no C# runs there.

When the game starts, its log says `scripts: C# ready (.NET 10.0.16)`, or `scripts: no C#: ` and why (.NET not found,
the API not there, no box). There is no switch: `cs` in `vimp.ini`, which named the servers whose C# ran up to 0.3.8,
is ignored.

### Writing a resource

As on the server, but against `CitizenFX.Core.Client.dll` (from the `cs` folder), with
`<AssemblyName>MyResource.Client.net</AssemblyName>`. List it with `client_script`, and the libraries it uses and its
`.pdb` (for file and line in errors) with `files`:

```lua
client_script 'MyResource.Client.net.dll'
files { 'MyResource.Client.net.pdb', 'Newtonsoft.Json.dll' }
```

```csharp
using System;
using System.Threading.Tasks;
using CitizenFX.Core;
using static CitizenFX.Core.Native.API;

public class Hud : BaseScript
{
    public Hud()
    {
        EventHandlers["hud:show"] += new Action<string>(text => Debug.WriteLine(text));
        TriggerServerEvent("hud:ready");
    }

    [Command("where")]
    private void Where() => Debug.WriteLine($"I am at {Game.PlayerPed.Position}");

    [Tick]
    private async Task EverySecond()
    {
        await Delay(1000);
        LocalPlayer.State.Set("driving", Game.PlayerPed.IsInVehicle(), true);
    }
}
```

`dotnet/tests/ClientDemo` is a whole resource, used by the test (`testdata/cs`).

### What a script has

What the server's has ([above](#what-a-script-has)), and the game's side of it:

- **`BaseScript`**: `TriggerServerEvent`, `TriggerLatentServerEvent`, `LocalPlayer`, `Players` (the players this
  game knows).
- **Natives**: `API.*` has every native of the game VI:MP knows (6,817, `client/natives_fivem.inc`), by its FiveM
  name: `API.PlayerPedId()`, `API.GetEntityCoords(ped, false)`. It is generated by `tools/gen_cs_natives.py`.
  - A coordinate is a `Vector3`, or three floats as FiveM's GTA V natives took them.
  - For a GTA VI model key use `ulong key = API.GetEntityModelKey(entity);` on either side; `Function.Call<ulong>(Hash.GET_ENTITY_MODEL, entity)` returns the same bits. On the client, `entity.Model.Hash64` and passing `entity.Model` to `World.CreateVehicle` preserve this key. `API.GetEntityModel` and `Model.Hash` deliberately retain their previous 32-bit signatures for existing FiveM-style resources. For a model name, `Hash` gives its JOAAT and `Hash64` calls the existing `GetModelKey` name resolver.
  - VI:MP's own client functions are there too, with FiveM's signatures: players, events, convars, KVP, state bags,
    NUI, voice.
  - `Function.Call(Hash.NAME, ...)` calls a native by its NativeDB name.
- **Classes**: `Game` (`PlayerPed`, `Player`, `GameTime`), `World.CreateVehicle` (a task: the game makes a vehicle
  over a few frames), `World.GetGroundHeight`, `Player` (`ServerId`, `Name`, `Character`, `State`), `Entity`
  (`Position`, `Rotation`, `Heading`, `Health`, `Model`, `IsDead`, `NetworkId`, `Owner`, `Delete`...), `Ped`, `Vehicle`, `Prop`, `Model`
  (`Request`, `IsLoaded`).
- **Console**: `Debug.WriteLine` writes to the client's log and F8 console as `[resource] ...`; `Console.WriteLine`
  as `[cs] ...`.
- **Errors** in a handler, tick, command or task are logged and trigger `onClientScriptError`
  ([CLIENT-API.md](CLIENT-API.md#script-errors)), with the file and line when the `.pdb` is there.

### How it works

- `vimp.dll` starts `vimp-cs.exe` when the game starts (`client/cs.cpp`), which starts .NET through `hostfxr`
  (`client/cs_host.cpp`): the runtime of the `dotnet` folder (else the one installed on the machine), with the API from
  the `cs` folder (`dotnet/CitizenFX.Core.Client`). Each resource gets its own load context, with its own copy of the
  API, and it unloads when the resource stops.
- The two processes share a block of memory and take turns (`client/cs_link.h`): while C# runs, the game's script fiber
  waits, and does what C# asks of it (natives, events, exports) in between. So every native still runs on the script
  fiber, in order with the Lua and the JavaScript, as FiveM's do.
- As on the server, the API is the resource's Lua state underneath (`server/src/prelude_runtimes.lua`): natives are
  its Lua functions, and a C# function is a reference (`resource:csN`) that Lua keeps.

### Limits, for now

- **Speed**: a native call from C# takes 1 to 3 µs, measured on GitHub's Windows machines with the natives stubbed.
- **A C# script that runs for more than 10 seconds is ended**, and the C# of every resource with it, as they share the
  process. The game goes on, the console says which resources stopped, and restarting one starts C# again. The same goes for a crash.
- **Natives with pointer arguments** (FiveM's `ref` and `out` parameters) are not callable yet, except the few the
  API wraps (`GetGroundZFor_3dCoord`).
- **`API.CreateVehicle`** cannot come back at once here: it says to use `await World.CreateVehicle(...)`.
- The classes are FiveM's common part (above). Missing, for example: `Entity.State`, `Ped.Weapons`, `World.GetAllPeds`,
  cameras, the HUD classes.
- **Size**: the .NET runtime is about 80 MB beside `vimp.exe` (34 MB of the runtimes zip), and the C# API about 2 MB.
- Tried with `scripts_test`, where the natives are stubbed, and in the game, with the same demo resource.

### Tests

`cs_test` (built with `VIMP_CSHARP`; no game, no server) loads a resource whose C# tries to get out of the box, hangs and
crashes. GitHub runs it on Windows for every pull request that touches the client:

```
dotnet build dotnet/tests/BoxTest -c Release -o build/boxtest
build\client\Release\cs_test.exe build\boxtest\BoxTest.net.dll third_party\dotnet
```

With a `scripts_test` built with `VIMP_CSHARP` (it builds the `cs` folder beside it too):

```
dotnet build dotnet/tests/ClientDemo -c Release
vimp-server --bind 127.0.0.1:7797 --cfg testdata/cs/server.cfg
set VIMP_TEST_CS=1
set VIMP_TEST_DOTNET=third_party\dotnet
scripts_test 127.0.0.1:7797 6
```

Its C# and Lua halves call each other: events both ways, net events from the server, exports both ways, natives by
name, by hash and through `Game`, a state bag, KVP, commands (code and `[Command]`), `[EventHandler]`, `Tick`,
`Delay`, `World.CreateVehicle`, and two errors thrown on purpose, of which `onClientScriptError` hides one.
`VIMP_TEST_DOTNET` runs it on the .NET of `tools\fetch-dotnet.ps1`, as a release
does; without it, on the .NET installed on the machine. It ends with `script errors: 0` and exit code 0. Without `VIMP_TEST_CS`, the same
client gets only the resource's Lua. `VIMP_TEST_JS=1` too runs JavaScript and C# side by side.
