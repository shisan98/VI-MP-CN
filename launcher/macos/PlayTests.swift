import Foundation

@main
enum PlayTests {
    static func main() throws {
        let fm = FileManager.default
        let tmp = fm.temporaryDirectory.appendingPathComponent(UUID().uuidString)
        defer { try? fm.removeItem(at: tmp) }
        let runtime = tmp.appendingPathComponent("VODKA with spaces")
        let scripts = runtime.appendingPathComponent("macos")
        let game = tmp.appendingPathComponent("Game with spaces")
        let client = tmp.appendingPathComponent("official-client")
        let data = tmp.appendingPathComponent("original data")
        for dir in [scripts, game, client, data] {
            try fm.createDirectory(at: dir, withIntermediateDirectories: true)
        }
        let exe = scripts.appendingPathComponent("run.sh")
        try "#!/bin/sh\nexit 0\n".write(to: exe, atomically: true, encoding: .utf8)
        try fm.setAttributes([.posixPermissions: 0o700], ofItemAtPath: exe.path)
        for file in [scripts.appendingPathComponent("bridge.py"), game.appendingPathComponent("game_scarlett_master.exe")] {
            try Data().write(to: file)
        }
        for name in MacPlay.parts + MacPlay.optionalParts { try Data([1]).write(to: client.appendingPathComponent(name)) }
        try Data([1]).write(to: client.appendingPathComponent("arbitrary.dll"))
        precondition(MacPlay.runtimeKind(runtime) == .vodka)
        let app = tmp.appendingPathComponent("VODKA Launcher.app")
        let appRuntime = app.appendingPathComponent("Contents/Resources/vodka-macos")
        try fm.createDirectory(at: appRuntime, withIntermediateDirectories: true)
        try fm.copyItem(at: scripts, to: appRuntime.appendingPathComponent("macos"))
        precondition(MacPlay.runtimeRoot(app)?.path == appRuntime.path)
        let wine = tmp.appendingPathComponent("Wine")
        try fm.createDirectory(at: wine, withIntermediateDirectories: true)
        try fm.copyItem(at: exe, to: wine.appendingPathComponent("wine64"))
        precondition(MacPlay.runtimeKind(wine) == .wineOnly && MacPlay.runtimeRoot(wine) == nil)
        precondition(MacPlay.runtimeKind(game) == .unsupported)
        let original = data.appendingPathComponent("settings.ini")
        try Data([1, 2, 3]).write(to: original)
        let bad = data.appendingPathComponent("bad-link")
        try fm.createSymbolicLink(at: bad, withDestinationURL: original)
        do {
            try MacPlay.prepare(session: tmp.appendingPathComponent("reject"), client: client, sourceData: data)
            fatalError("linked saves must not be copied")
        } catch MacPlay.Failure.unsafeData {}
        try fm.removeItem(at: bad)
        let session = tmp.appendingPathComponent("isolated session")
        try MacPlay.prepare(session: session, client: client, sourceData: data)
        let copy = session.appendingPathComponent("data/settings.ini")
        try Data([9]).write(to: copy)
        let originalBytes = try Data(contentsOf: original)
        precondition(originalBytes == Data([1, 2, 3]))
        do {
            _ = try MacPlay.make(runtime: runtime, gameRoot: game, session: session, address: "bad; command", name: "Mac Test")
            fatalError("invalid address accepted")
        } catch MacPlay.Failure.badAddress {}
        for bad in ["two\nlines", String(repeating: "x", count: MacPlay.maxPassword + 1)] {
            do {
                _ = try MacPlay.make(runtime: runtime, gameRoot: game, session: session, address: "example.test:7789",
                                     name: "Mac Test", password: bad)
                fatalError("invalid password accepted")
            } catch MacPlay.Failure.badPassword {}
        }
        let locked = try MacPlay.make(runtime: runtime, gameRoot: game, session: session, address: "example.test:7789",
                                      name: "Mac Test", password: "a pass$word")
        precondition(locked.environment?["VIMP_PASSWORD"] == "a pass$word")
        precondition(locked.arguments?.contains { $0.contains("pass$word") } == false)
        let p = try MacPlay.make(runtime: runtime, gameRoot: game, session: session, address: "example.test:7789", name: "Mac Test")
        precondition(p.environment?.keys.contains("VIMP_PASSWORD") == false)
        precondition(p.executableURL == exe && p.arguments?.first == game.appendingPathComponent("game_scarlett_master.exe").path)
        precondition(p.environment?["VIMP_SERVER"] == "example.test:7789")
        precondition(p.environment?["VIMP_NUI_HOST"]?.hasSuffix("\\client\\vimp.exe") == true)
        precondition(p.environment?["LARP_UPSCALER"] == "off")
        precondition(p.environment?["LARP_FRAME_RATE"] == "30")
        precondition(p.environment?["LARP_DISPLAY_MODE"] == "windowed")
        precondition(p.environment?["LARP_MACOS_CACHE"] == session.appendingPathComponent("cache").path)
        let quality = try MacPlay.make(runtime: app, gameRoot: game, session: session,
                                      address: "example.test:7789", name: "Mac Test",
                                      options: MacPlay.Options(useMetalFX: true, frameRate: .fps60, display: .borderless))
        precondition(quality.environment?["LARP_UPSCALER"] == nil)
        precondition(quality.environment?["LARP_FRAME_RATE"] == "60")
        precondition(quality.environment?["LARP_DISPLAY_MODE"] == "borderless")
        precondition(quality.environment?["LARP_FRAME_GENERATION"] == "off")
        try winmac(tmp, game: game, client: client)
        let mods = session.appendingPathComponent("mods")
        precondition(fm.fileExists(atPath: mods.appendingPathComponent("vimp_stream.dll").path))
        precondition(!fm.fileExists(atPath: mods.appendingPathComponent("arbitrary.dll").path))
        precondition(!fm.fileExists(atPath: mods.appendingPathComponent("vimp.exe").path))
        precondition(fm.fileExists(atPath: MacPlay.sessionProgram(session).path))
        precondition(MacPlay.observe(session: session) == .noClient)
        let log = mods.appendingPathComponent("vimp-VI-MPMac.log")
        let welcome = "[12:00:00.020 s5.031] welcome: we are player 42"
        func report(_ lines: [String]) throws {
            try Data(lines.joined(separator: "\n").utf8).write(to: log)
        }
        try Data(welcome.utf8).write(to: mods.appendingPathComponent("vimp-other.log"))
        precondition(MacPlay.observe(session: session) == .noClient)
        let build = "[12:00:00.001] build: vimp.asi commit test, built now; log test"
        let refused = "[12:00:00.003] refused: This server runs VI:MP 0.3.5-beta.9 and lets in that version or newer; your game has 0.3.5-beta.8"
        try report([build, "[12:00:00.002] chat: welcome: we are player 42", "[12:00:00.003] seat: refused: independent"])
        precondition(MacPlay.observe(session: session) == .waiting)
        try report([build, "[12:00:00.002] connecting: loading resources"])
        precondition(MacPlay.observe(session: session) == .deferring)
        try report([build, refused])
        precondition(MacPlay.observe(session: session) == .versionRejected("0.3.5-beta.9"))
        try report([build, "[12:00:00.002] refused: Update VI:MP to 0.3.5-beta.19+"])
        precondition(MacPlay.observe(session: session) == .versionRejected("0.3.5-beta.19"))
        try report([build, "[12:00:00.002] refused: Update VI:MP to https://fake.invalid/"])
        precondition(MacPlay.observe(session: session) == .versionRejected(nil))
        try report([build, "[12:00:00.002] refused: This server is full"])
        precondition(MacPlay.observe(session: session) == .refused)
        for reason in ["wrong password", "this server needs a password"] {
            try report([build, "[12:00:00.002] refused: " + reason])
            precondition(MacPlay.observe(session: session) == .passwordRefused)
        }
        try report([build, refused, welcome])
        precondition(MacPlay.observe(session: session) == .connected)
        try report([build, welcome, "[12:00:11.010] the server has sent nothing for 10 s: joining again"])
        precondition(MacPlay.observe(session: session) == .waiting)
        try fm.removeItem(at: log)
        try fm.createSymbolicLink(at: log, withDestinationURL: mods.appendingPathComponent("vimp-other.log"))
        precondition(MacPlay.observe(session: session) == .noClient)
        let runtimeLog = session.appendingPathComponent("runtime.log")
        try Data("start: Wine executable not found at selected runtime".utf8).write(to: runtimeLog)
        precondition(MacPlay.observe(session: session) == .missingWine)
        try Data("wrapper exited: signal 11".utf8).write(to: runtimeLog)
        precondition(MacPlay.observe(session: session) == .runtimeCrash)
        precondition(MacPlay.waitFailure(runtimeElapsed: 179.9, clientElapsed: nil) == nil)
        precondition(MacPlay.waitFailure(runtimeElapsed: 180, clientElapsed: nil) == "mac.play_loading")
        precondition(MacPlay.waitFailure(runtimeElapsed: 600, clientElapsed: nil, loadLimit: 1200) == nil)
        precondition(MacPlay.waitFailure(runtimeElapsed: 1200, clientElapsed: nil, loadLimit: 1200) == "mac.play_loading")
        precondition(MacPlay.waitFailure(runtimeElapsed: 250, clientElapsed: 74.9) == nil)
        precondition(MacPlay.waitFailure(runtimeElapsed: 250, clientElapsed: 75) == "mac.play_no_response")
        precondition(MacPlay.release("v0.3.5-beta.19") == "0.3.5-beta.19")
        precondition(MacPlay.release("0.3.5-beta.19../") == nil)
        print("macOS Play: runtimes, display, isolated data, launch outcomes and deadlines passed")
    }

    // A made-up WinMac folder: what VI:MP looks for in it, and what its start script is given.
    static func winmac(_ tmp: URL, game: URL, client: URL) throws {
        let fm = FileManager.default
        let home = tmp.appendingPathComponent("home")
        let root = tmp.appendingPathComponent("WinMac with spaces")
        func program(_ url: URL) throws {
            try fm.createDirectory(at: url.deletingLastPathComponent(), withIntermediateDirectories: true)
            try "#!/bin/sh\nexit 0\n".write(to: url, atomically: true, encoding: .utf8)
            try fm.setAttributes([.posixPermissions: 0o700], ofItemAtPath: url.path)
        }
        let script = root.appendingPathComponent("tools/macos/repro-native.sh")
        try program(script)
        precondition(MacPlay.runtime(root) == nil)  // a script of that name alone is not WinMac
        try Data().write(to: root.appendingPathComponent(".winmac-root"))
        let app = root.appendingPathComponent("WinMac.app")
        try fm.createDirectory(at: app, withIntermediateDirectories: true)
        for picked in [root, app] {
            precondition(MacPlay.runtimeKind(picked) == .winmac && MacPlay.runtimeRoot(picked)?.path == root.path)
        }
        precondition(MacPlay.runtime(root)?.name == "WinMac")

        let support = home.appendingPathComponent("Library/Application Support/WinMac")
        let saves = support.appendingPathComponent("Saves")
        precondition(MacPlay.sourceData(.winmac, home: home).path == saves.path)
        precondition(MacPlay.sourceData(.vodka, home: home).path == home.appendingPathComponent(".cache/vodka-macos/data").path)
        for dir in ["title/saves/SARC0015~aa", "title/saves/temp", "Backups/old", ".copying-1-title"] {
            try fm.createDirectory(at: saves.appendingPathComponent(dir), withIntermediateDirectories: true)
        }
        for name in ["one", "SARC0015~aa/save", "SARC0016~bb", "temp/half", "title.inuse"] {
            try Data([7]).write(to: saves.appendingPathComponent("title/saves/\(name)"))
        }
        let session = tmp.appendingPathComponent("winmac session")
        try MacPlay.prepare(session: session, client: client, sourceData: saves)
        let data = session.appendingPathComponent("data")
        let copied = try Data(contentsOf: data.appendingPathComponent("title/saves/one"))
        precondition(copied == Data([7]))
        // No save game: the game starts a new one, whose prologue VI:MP ends. The player's own stay where they are.
        let kept = try fm.contentsOfDirectory(atPath: data.appendingPathComponent("title/saves").path)
        precondition(kept == ["one"], "\(kept)")
        precondition(fm.fileExists(atPath: saves.appendingPathComponent("title/saves/SARC0015~aa/save").path))
        precondition(!fm.fileExists(atPath: data.appendingPathComponent("Backups").path))
        precondition(!fm.fileExists(atPath: data.appendingPathComponent(".copying-1-title").path))
        let moved = tmp.appendingPathComponent("moved saves")
        try (moved.path + "\n").write(to: support.appendingPathComponent("saves-folder"), atomically: true, encoding: .utf8)
        precondition(MacPlay.sourceData(.winmac, home: home).path == moved.path)

        func start() throws -> Process {
            try MacPlay.make(runtime: root, gameRoot: game, session: session, address: "example.test:7789", name: "Mac Test",
                             home: home)
        }
        var p = try start()
        let env = p.environment ?? [:]
        precondition(p.executableURL?.path == script.path && p.currentDirectoryURL?.path == root.path)
        precondition(p.arguments == [game.appendingPathComponent("game_scarlett_master.exe").path, "--", "-skipToIIS"])
        precondition(env["VIMP_SERVER"] == "example.test:7789" && env["VIMP_FREEROAM"] == "1")
        for (key, end) in [("WINMAC_MODS_DIR", "\\winmac session\\mods"), ("WINMAC_DATA_DIR", "\\winmac session\\data"),
                           ("WINMAC_CONTROLS_FILE", "\\data\\controls.ini"), ("VIMP_NUI_HOST", "\\client\\vimp.exe")] {
            precondition(env[key]?.hasPrefix("Z:\\") == true && env[key]?.hasSuffix(end) == true)
        }
        precondition(env["WINMAC_CROWD_DENSITY"] == "" && env["WINMAC_TRAFFIC_DENSITY"] == "")
        precondition(env["WINMAC_KEYS"] == "menu:Enter")
        precondition(env["WINMAC_CACHE_DIR"] == nil && !env.keys.contains { $0.hasPrefix("LARP_") })
        // Its Rosetta Wine is taken when it is there, the native ARM64 one when it is the only one.
        precondition(env["WINMAC_WINE_ARM64"] == nil)
        try program(home.appendingPathComponent("Library/Caches/winmac-macos-arm64/target/wine-arm64/bin/wine"))
        p = try start()
        precondition(p.environment?["WINMAC_WINE_ARM64"] == "1")
        try program(root.appendingPathComponent("target/wine-cx/bin/wine"))
        p = try start()
        precondition(p.environment?["WINMAC_WINE_ARM64"] == nil)

        let log = session.appendingPathComponent("runtime.log")
        try Data("no Wine at /x/wine: run tools/macos/build-crossover-wine.sh".utf8).write(to: log)
        precondition(MacPlay.observe(session: session) == .missingWine)
    }
}
