VI:MP @VERSION@ - runtimes for JavaScript and C# resources
==========================================================

You need this on a server whose resources have JavaScript or C#, and in the game to play their C# (or their
JavaScript, if you turn it on). Lua needs none of it.

What is inside
--------------
- v8\       V8 13.0, for client JavaScript in the game (js=1 in vimp.ini).
- node\     Node.js, for server JavaScript.
- dotnet\   the .NET 10 runtime, for C# on the server and in the game.
- licenses\ their licences.

How to install
--------------
Extract this zip into your VI:MP folder, the one with vimp.exe and vimp-server.exe, so that v8, node and
dotnet sit beside them. Updates of VI:MP leave these folders alone: you take this zip once, and again
only when a release's notes say the runtimes changed.

They come as their makers publish them; SHA256SUMS.txt on the release page lists every file. See
docs/JAVASCRIPT.md and docs/CSHARP.md in the source for what each one does, and docs/SECURITY.md for
what they may do on your PC.
