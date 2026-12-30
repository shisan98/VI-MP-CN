import Foundation

enum MacPlay {
    static let parts = ["vimp.asi", "vimp.exe"]
    /// ViceHook.dll: only a client up to 0.3.x needs it.
    static let optionalParts = ["ViceHook.dll", "vimp_stream.dll"]
    static let playerName = "VI-MP Mac"
    /// proto's MAX_PASSWORD, in bytes.
    static let maxPassword = 64

    /// The session's own copy of vimp.exe. Not in mods: a server that checks its players' game files takes only the
    /// client's own there, and a server's own list of them (client-hashes) need not name the launcher.
    static func sessionProgram(_ session: URL) -> URL { session.appendingPathComponent("client/vimp.exe") }

    static func validPassword(_ password: String) -> Bool {
        password.utf8.count <= maxPassword && !password.unicodeScalars.contains { CharacterSet.controlCharacters.contains($0) }
    }

    enum Failure: Error { case missingRuntime, missingGame, missingClient, badAddress, unsafeData, badPassword }
    enum Display: String, CaseIterable, Sendable {
        case windowed, borderless
    }
    enum FPS: String, CaseIterable, Sendable {
        case fps20 = "20", fps30 = "30", fps40 = "40", fps60 = "60"
    }
    enum RuntimeKind: String, Sendable {
        case vodka = "VODKA", winmac = "WinMac", wineOnly, unsupported
    }
    /// A game layer that can start the game: its folder and the script that starts it.
    struct Runtime: Equatable, Sendable {
        let kind: RuntimeKind
        let root: URL
        let script: URL
        var name: String { kind.rawValue }
        /// WinMac translates the game's shaders before the first start, which takes minutes.
        var loadLimit: TimeInterval { kind == .winmac ? 1200 : 180 }
    }

    struct Options: Sendable {
        var useMetalFX = false
        var frameRate: FPS = .fps30
        var display: Display = .windowed
    }

    private static func file(_ url: URL) -> Bool {
        guard let v = try? url.resourceValues(forKeys: [.isRegularFileKey, .isSymbolicLinkKey]) else { return false }
        return v.isRegularFile == true && v.isSymbolicLink != true
    }

    // A validated VODKA macOS wrapper takes an explicit game path and an isolated VODKA data/mods folder.
    // Wine alone or the Windows VODKA .exe cannot substitute for that interface.
    // WinMac is its whole folder: the app beside its scripts, or a checkout.
    static func runtime(_ selection: URL) -> Runtime? {
        let inside = ["", "Contents/Resources", "Contents/Resources/vodka-macos", "Contents/Resources/runtime"]
        for path in inside {
            let root = path.isEmpty ? selection : selection.appendingPathComponent(path, isDirectory: true)
            if let script = runner(root) { return Runtime(kind: .vodka, root: root, script: script) }
        }
        let root = selection.pathExtension.lowercased() == "app" ? selection.deletingLastPathComponent() : selection
        return winmacRunner(root).map { Runtime(kind: .winmac, root: root, script: $0) }
    }

    static func runtimeRoot(_ selection: URL) -> URL? { runtime(selection)?.root }

    static func runtimeKind(_ selection: URL) -> RuntimeKind {
        if let found = runtime(selection) { return found.kind }
        let wine = ["wine", "wine64", "bin/wine", "bin/wine64", "Contents/Resources/wine/bin/wine64", "Contents/MacOS/wine"]
        if wine.contains(where: { FileManager.default.isExecutableFile(atPath: selection.appendingPathComponent($0).path) }) {
            return .wineOnly
        }
        return .unsupported
    }

    static func runner(_ root: URL) -> URL? {
        let script = root.appendingPathComponent("macos/run.sh")
        let bridge = root.appendingPathComponent("macos/bridge.py")
        return file(script) && FileManager.default.isExecutableFile(atPath: script.path) && file(bridge) ? script : nil
    }

    static func winmacRunner(_ root: URL) -> URL? {
        let script = root.appendingPathComponent("tools/macos/repro-native.sh")
        return file(root.appendingPathComponent(".winmac-root")) && file(script)
            && FileManager.default.isExecutableFile(atPath: script.path) ? script : nil
    }

    /// Whether this WinMac has only its native ARM64 Wine: its scripts take the Rosetta one unless they are told.
    static func winmacNeedsARM64(_ root: URL, home: URL) -> Bool {
        func present(_ wine: String, _ cache: String) -> Bool {
            let path = "target/\(wine)/bin/wine"
            return [root, home.appendingPathComponent("Library/Caches/\(cache)")].contains {
                FileManager.default.isExecutableFile(atPath: $0.appendingPathComponent(path).path)
            }
        }
        return !present("wine-cx", "winmac-macos") && present("wine-arm64", "winmac-macos-arm64")
    }

    /// The data folder a session starts from. WinMac's own can be moved: its `saves-folder` file names the new place.
    static func sourceData(_ kind: RuntimeKind, home: URL) -> URL {
        guard kind == .winmac else { return home.appendingPathComponent(".cache/vodka-macos/data", isDirectory: true) }
        let support = home.appendingPathComponent("Library/Application Support/WinMac", isDirectory: true)
        let named = (try? String(contentsOf: support.appendingPathComponent("saves-folder"), encoding: .utf8))?
            .split(separator: "\n", omittingEmptySubsequences: false).first.map(String.init) ?? ""
        return named.hasPrefix("/") ? URL(fileURLWithPath: named, isDirectory: true)
            : support.appendingPathComponent("Saves", isDirectory: true)
    }

    /// A Mac path as Wine sees it: Z: is the Mac's root.
    static func winePath(_ url: URL) -> String {
        "Z:" + url.path.replacingOccurrences(of: "/", with: "\\")
    }

    static func game(_ root: URL) -> URL? {
        let files = ["game_scarlett_master.exe", "game/game_scarlett_master.exe"]
        return files.map { root.appendingPathComponent($0) }.first {
            (try? $0.resourceValues(forKeys: [.isRegularFileKey]).isRegularFile) == true
        }
    }

    static func clientPresent(_ root: URL?) -> Bool {
        guard let root else { return false }
        return parts.allSatisfy { file(root.appendingPathComponent($0)) }
    }

    /// The profile, the settings and the controls, without the save games (SARC*), temp files and locks: as on Windows
    /// (cli/src/main.rs, fresh_data). A save made in the middle of the prologue goes on with it on the server, in
    /// scripts VI:MP does not know; in a new game it ends the prologue.
    private static func copyWithoutSaves(_ from: URL, to: URL) throws {
        let fm = FileManager.default
        let name = from.lastPathComponent
        if name.hasPrefix("SARC") || name.lowercased() == "temp" || name.hasSuffix(".inuse") { return }
        guard try from.resourceValues(forKeys: [.isDirectoryKey]).isDirectory == true else {
            return try fm.copyItem(at: from, to: to)
        }
        try fm.createDirectory(at: to, withIntermediateDirectories: true)
        for entry in try fm.contentsOfDirectory(at: from, includingPropertiesForKeys: nil) {
            try copyWithoutSaves(entry, to: to.appendingPathComponent(entry.lastPathComponent))
        }
    }

    static func prepare(session: URL, client: URL, sourceData: URL,
                        stageVerifiedClient: ((URL) throws -> Void)? = nil) throws {
        let fm = FileManager.default
        guard clientPresent(client) else { throw Failure.missingClient }
        let mods = session.appendingPathComponent("mods", isDirectory: true)
        let data = session.appendingPathComponent("data", isDirectory: true)
        try fm.createDirectory(at: mods, withIntermediateDirectories: true, attributes: [.posixPermissions: 0o700])
        if let stageVerifiedClient {
            try stageVerifiedClient(mods)
        } else {
            for name in parts + optionalParts where file(client.appendingPathComponent(name)) {
                try fm.copyItem(at: client.appendingPathComponent(name), to: mods.appendingPathComponent(name))
            }
        }
        let program = sessionProgram(session)
        try fm.createDirectory(at: program.deletingLastPathComponent(), withIntermediateDirectories: true,
                               attributes: [.posixPermissions: 0o700])
        try fm.moveItem(at: mods.appendingPathComponent("vimp.exe"), to: program)
        try fm.createDirectory(at: session.appendingPathComponent("cache", isDirectory: true),
                               withIntermediateDirectories: false, attributes: [.posixPermissions: 0o700])
        // Never let a save in a disposable session resolve back to the player's original files.
        if fm.fileExists(atPath: sourceData.path) {
            let root = try sourceData.resourceValues(forKeys: [.isDirectoryKey, .isSymbolicLinkKey])
            guard root.isDirectory == true, root.isSymbolicLink != true else { throw Failure.unsafeData }
            func check(_ file: URL) throws {
                let v = try file.resourceValues(forKeys: [.isSymbolicLinkKey, .isRegularFileKey, .isDirectoryKey])
                guard v.isSymbolicLink != true, v.isRegularFile == true || v.isDirectory == true else { throw Failure.unsafeData }
            }
            // WinMac keeps older copies of the saves, and half-made ones, in the same folder: no session needs them.
            let entries = try fm.contentsOfDirectory(at: sourceData, includingPropertiesForKeys: nil)
                .filter { $0.lastPathComponent != "Backups" && !$0.lastPathComponent.hasPrefix(".copying-") }
            for entry in entries {
                try check(entry)
                guard let inside = fm.enumerator(at: entry, includingPropertiesForKeys: nil) else { throw Failure.unsafeData }
                for case let file as URL in inside { try check(file) }
            }
            try fm.createDirectory(at: data, withIntermediateDirectories: true, attributes: [.posixPermissions: 0o700])
            for entry in entries { try copyWithoutSaves(entry, to: data.appendingPathComponent(entry.lastPathComponent)) }
        } else {
            try fm.createDirectory(at: data, withIntermediateDirectories: true, attributes: [.posixPermissions: 0o700])
        }
    }

    static func make(runtime selectedRuntime: URL, gameRoot: URL, session: URL, address: String, name: String,
                     password: String = "", options: Options = Options(),
                     home: URL = FileManager.default.homeDirectoryForCurrentUser) throws -> Process {
        guard ServerAddress.make(host: address, port: "") == address else { throw Failure.badAddress }
        guard validPassword(password) else { throw Failure.badPassword }
        guard let runtime = Self.runtime(selectedRuntime) else { throw Failure.missingRuntime }
        guard let executable = game(gameRoot) else { throw Failure.missingGame }
        let p = Process()
        p.executableURL = runtime.script
        p.currentDirectoryURL = runtime.root
        // No shell interpolation and no ambient developer overrides. The one secret is the server's password, which the
        // client reads from its environment, as on Windows: never an argument, a file or a log line.
        let allowed = Set(["HOME", "USER", "LOGNAME", "PATH", "LANG", "LC_ALL", "TMPDIR"])
        var env = ProcessInfo.processInfo.environment.filter { allowed.contains($0.key) }
        env["VIMP_SERVER"] = address
        env["VIMP_NAME"] = name
        if !password.isEmpty { env["VIMP_PASSWORD"] = password }
        env["VIMP_FREEROAM"] = "1"
        env["VIMP_NUI_HOST"] = winePath(sessionProgram(session).resolvingSymlinksInPath())
        if runtime.kind == .winmac {
            let data = session.appendingPathComponent("data")
            // Where WinMac.app looks for tools; a build from its sources needs them.
            env["PATH"] = "/opt/homebrew/bin:/usr/local/bin:\(home.path)/.cargo/bin:" + (env["PATH"] ?? "/usr/bin:/bin:/usr/sbin:/sbin")
            env["WINMAC_MODS_DIR"] = winePath(session.appendingPathComponent("mods"))
            env["WINMAC_DATA_DIR"] = winePath(data)
            env["WINMAC_CONTROLS_FILE"] = winePath(data.appendingPathComponent("controls.ini"))
            // The server decides how many people and cars there are. WinMac halves both unless these are set; empty
            // leaves the game's own.
            env["WINMAC_CROWD_DENSITY"] = ""
            env["WINMAC_TRAFFIC_DENSITY"] = ""
            // WinMac presses Enter at 20, 30 and 40 s to pass the start screens. By what is on the screen instead, so
            // that no press comes once the player is in the world, where Enter opens the chat.
            env["WINMAC_KEYS"] = "menu:Enter"
            if winmacNeedsARM64(runtime.root, home: home) { env["WINMAC_WINE_ARM64"] = "1" }
            // Its cache stays its own: the translated shaders in it take minutes to make again. So do its graphics.
            p.environment = env
            p.arguments = [executable.path, "--", "-skipToIIS"]
            return p
        }
        env["LARP_MACOS_DATA"] = session.appendingPathComponent("data").path
        env["LARP_MACOS_CACHE"] = session.appendingPathComponent("cache").path
        env["LARP_MODS_DIR"] = session.appendingPathComponent("mods").path
        if !options.useMetalFX { env["LARP_UPSCALER"] = "off" }
        env["LARP_FRAME_GENERATION"] = "off"
        env["LARP_FRAME_RATE"] = options.frameRate.rawValue
        env["LARP_DISPLAY_MODE"] = options.display.rawValue
        env["LARP_LAZY_PIPELINES"] = "1"
        env["LARP_HDR"] = "0"
        env["LARP_SHADOW_SLABS"] = "0"
        p.environment = env
        p.arguments = [executable.path, "--", "--console", "series-s", "--", "-skipToIIS"]
        return p
    }

    enum Observation: Equatable {
        case noClient, waiting, deferring, connected, versionRejected(String?), refused, passwordRefused, missingWine, runtimeCrash
    }

    static func release(_ input: String) -> String? {
        let version = input.hasPrefix("v") ? String(input.dropFirst()) : input
        guard version.utf8.count <= 32,
              version.range(of: #"^[0-9]+[.][0-9]+[.][0-9]+(?:-[0-9A-Za-z]+(?:[.][0-9A-Za-z]+)*)?$"#,
                            options: .regularExpression) != nil else { return nil }
        return version
    }

    private static func requiredRelease(_ reason: String) -> (matches: Bool, version: String?) {
        for prefix in ["This server runs VI:MP ", "Update VI:MP to "] where reason.hasPrefix(prefix) {
            let version = String(reason.dropFirst(prefix.count).prefix { !$0.isWhitespace && $0 != "+" })
            return (true, release(version))
        }
        return (false, nil)
    }

    private static let linePrefix = try! NSRegularExpression(
        pattern: #"^\[[0-9]{2}:[0-9]{2}(?::[0-9]{2}(?:[.][0-9]{3})?)?(?: s[0-9]+[.][0-9]{3})?\] "#)

    // Only the current session's primary local client log is read. Never put raw server text, local paths or
    // names from those logs into the web view. A version drawn there must pass release validation.
    static func inspect(clientLog: String, runtimeLog: String) -> Observation {
        var state: Observation = .noClient
        for row in clientLog.split(whereSeparator: { $0.isNewline }) {
            let line = String(row)
            guard let hit = linePrefix.firstMatch(in: line, range: NSRange(line.startIndex..., in: line)),
                  let prefix = Range(hit.range, in: line) else { continue }
            let content = String(line[prefix.upperBound...])
            if content.hasPrefix("build: vimp.asi ") && state == .noClient { state = .waiting }
            if content.hasPrefix("connecting: ") && [.noClient, .waiting, .deferring].contains(state) { state = .deferring }
            if content.hasPrefix("welcome: we are player "),
               let id = UInt16(content.dropFirst("welcome: we are player ".count)), id > 0 { state = .connected }
            if content.hasPrefix("the server has sent nothing for "), content.hasSuffix("s: joining again") {
                state = .waiting
            }
            if content.hasPrefix("refused: ") {
                let reason = String(content.dropFirst("refused: ".count))
                let needed = requiredRelease(reason)
                // The server's two answers about sv_password (server/src/lib.rs).
                let password = ["wrong password", "this server needs a password"].contains(reason)
                state = needed.matches ? .versionRejected(needed.version) : password ? .passwordRefused : .refused
            }
        }
        if state == .noClient || state == .waiting || state == .deferring {
            let runtime = runtimeLog.lowercased()
            for line in runtime.split(whereSeparator: { $0.isNewline }) {
                if line.contains("place metalsharp-wine.app next to start vodka.command")
                    || line.contains("select crossover.app or the path to bin/wine")
                    || line.contains("wine runtime not found") || line.contains("wine executable not found")
                    || line.hasPrefix("no wine at ") || line.contains("native arm64 wine is not installed")
                    || line.hasPrefix("d3dmetal is missing")
                    || line.contains("no such file or directory") && (line.contains("/bin/wine64") || line.contains("/bin/wine")) {
                    return .missingWine
                }
                if line.contains("unhandled page fault") || line.contains("segmentation fault") || line.contains("signal 11")
                    || line.contains("exc_bad_access") { return .runtimeCrash }
            }
        }
        return state
    }

    // Do not treat a slow title screen/profile picker as a connection failure. Neither deadline presses a key,
    // disconnects, or terminates the game: a later welcome can still make the session in-game.
    static func waitFailure(runtimeElapsed: TimeInterval, clientElapsed: TimeInterval?,
                            loadLimit: TimeInterval = 180) -> String? {
        if let clientElapsed { return clientElapsed >= 75 ? "mac.play_no_response" : nil }
        return runtimeElapsed >= loadLimit ? "mac.play_loading" : nil
    }

    private static func tail(_ url: URL) -> String {
        guard file(url), let handle = try? FileHandle(forReadingFrom: url) else { return "" }
        defer { try? handle.close() }
        let maxSize: UInt64 = 131072
        let end = (try? handle.seekToEnd()) ?? 0
        try? handle.seek(toOffset: end > maxSize ? end - maxSize : 0)
        let data = (try? handle.read(upToCount: Int(maxSize))) ?? Data()
        return String(decoding: data, as: UTF8.self)
    }

    static func observe(session: URL, name: String = playerName) -> Observation {
        let mods = session.appendingPathComponent("mods", isDirectory: true)
        let ascii = name.utf8.filter { (48...57).contains($0) || (65...90).contains($0) || (97...122).contains($0) || $0 == 45 || $0 == 95 }
        let name = String(decoding: ascii, as: UTF8.self)
        let chosen = name.isEmpty ? "vimp.log" : "vimp-" + name + ".log"
        let primary = mods.appendingPathComponent(chosen)
        let client = file(primary) ? primary : mods.appendingPathComponent("vimp.log")
        return inspect(clientLog: tail(client), runtimeLog: tail(session.appendingPathComponent("runtime.log")))
    }
}
