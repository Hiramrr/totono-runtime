import Foundation
import AppKit
import Core
import ImageIO

func json(_ value: Any) throws {
    let data = try JSONSerialization.data(withJSONObject: value, options: [.prettyPrinted, .sortedKeys, .fragmentsAllowed])
    FileHandle.standardOutput.write(data); print()
}
func cli(_ args: [String]) throws -> Bool {
    let allowTransformedWebP = args.contains("--allow-transformed-webp")
    let args = args.filter { $0 != "--allow-transformed-webp" }
    guard let command = args.first, !["--game", "--debug"].contains(command) else { return false }
    if command == "--help" {
        print("Totono native runtime for YOU and ME and HER\ninspect GAME [--json]\nmovies GAME\nlist GAME [FILTER]\nverify GAME [FILTER]\nread GAME VIRTUAL_PATH\ndisassemble GAME VIRTUAL_PATH\nscripts GAME\n--validate-game GAME\n--probe-script GAME [VIRTUAL_PATH]\n--boot GAME\n--boot-steps GAME COUNT\n--dump-scene GAME STEPS\n--game GAME [--debug]\nNo arguments: use the app's parent folder, or show the folder picker if the NPK files are elsewhere."); return true
    }
    guard args.count >= 2 else { throw PortError("Missing game folder. See --help.") }
    let game = try GameFiles(root: URL(fileURLWithPath: args[1], isDirectory: true), allowTransformedWebP: allowTransformedWebP)
    switch command {
    case "inspect", "--validate-game":
        var validation = "valid"
        do { try game.validate() } catch { validation = String(describing: error) }
        let scope = "archive indexes, boot resources and category presence; not full payload integrity or playability"
        let result: [String: Any] = ["game": "Totono Mware candidate", "validation": validation, "validationScope": scope, "archives": game.archives.map { ["name": $0.url.lastPathComponent, "profile": $0.profile, "entries": $0.entries.count, "indexSHA256": $0.indexDigest] as [String: Any] }, "uniqueResources": game.files.count, "patchOverrides": game.overrides, "formats": game.counts, "runtimePlayable": true]
        if args.contains("--json") { try json(result) } else {
            print("Game detected: Totono / Mware NPK3 candidate\nArchives: \(game.archives.count)\nUnique resources: \(game.files.count)\nPatch overrides: \(game.overrides)")
            for (ext, count) in game.counts.sorted(by: { $0.key < $1.key }) { print("\(ext.isEmpty ? "no extension" : ext): \(count)") }
            print("Index and boot-resource checks: \(validation)\nInspection scope: \(scope)\nRuntime supports playing YOU and ME and HER.")
        }
        if validation != "valid" { throw PortError(validation) }
        if command == "--validate-game" {
            guard let background = game.files.keys.sorted().first(where: {
                $0.hasPrefix("media/cg/bg/") && ($0.hasSuffix(".png") || $0.hasSuffix(".jpg"))
            }) else { throw PortError("No background image found in media/cg/bg/") }
            let bytes = try game.read(background)
            guard let source = CGImageSourceCreateWithData(bytes as CFData, nil),
                  CGImageSourceCreateImageAtIndex(source, 0, [kCGImageSourceShouldCacheImmediately: true] as CFDictionary) != nil,
                  CGImageSourceGetStatusAtIndex(source, 0) == .statusComplete else {
                throw PortError("Could not decode background image: \(background)")
            }
            let manager = FileManager.default
            let saveRoot = manager.temporaryDirectory.appendingPathComponent(UUID().uuidString, isDirectory: true)
            try manager.createDirectory(at: saveRoot, withIntermediateDirectories: false)
            defer { try? manager.removeItem(at: saveRoot) }
            let session = try ScriptSession(script: NutScript(game.read("media/script/main.nut")), files: game, saveRoot: saveRoot)
            _ = try session.step()
            if !args.contains("--json") { print("Background image and boot script loaded successfully.") }
        }
    case "list":
        let filter = args.count > 2 ? args[2].lowercased() : ""
        for path in game.files.keys.sorted() where filter.isEmpty || path.contains(filter) { print(path) }
    case "verify":
        let filter = args.count > 2 ? args[2].lowercased() : ""
        var checked = 0, errors: [[String: String]] = []
        for path in game.files.keys.sorted() where filter.isEmpty || path.contains(filter) {
            checked += 1
            do { _ = try game.read(path) } catch { errors.append(["resource": path, "error": String(describing: error)]) }
        }
        guard checked > 0 else { throw PortError("No resources match the verification filter") }
        try json(["checked": checked, "passed": checked - errors.count - game.transformedResources.count, "transformedWebP": game.transformedResources.sorted(), "errors": errors])
        if !errors.isEmpty { throw PortError("Resource verification failed: \(errors.count) of \(checked)") }
    case "disassemble":
        guard args.count == 3 else { throw PortError("disassemble requires a virtual script path") }
        print(try NutScript(game.read(args[2])).disassembly())
    case "read":
        guard args.count == 3 else { throw PortError("read requires a virtual path") }
        FileHandle.standardOutput.write(try game.read(args[2]))
    case "--boot-steps":
        guard args.count == 3, let count = Int(args[2]), (1...1000).contains(count) else { throw PortError("--boot-steps requires a step count from 1 to 1000") }
        let session = try ScriptSession(script: NutScript(game.read("media/script/main.nut")), files: game)
        for step in 1...count {
            let state = try session.step()
            FileHandle.standardOutput.write(Data("Step \(step): \(state)\n".utf8))
            if state == .finished { return true }
        }
        throw PortError("Step limit reached with the script suspended; this is not completion")
    case "--dump-scene":
        guard args.count == 3, let count = Int(args[2]), (1...20000).contains(count) else { throw PortError("--dump-scene requires a step count from 1 to 20000") }
        // ponytail: blind autoplay (Enter mash plus periodic center click) to reach deep menus for layout inspection; choices take defaults.
        let dumpSession = try ScriptSession(script: NutScript(game.read("media/script/main.nut")), files: game)
        let size = try game.screenSize()
        // ponytail: TOTONO_CLICK=x,y overrides the autoplay click point (default: screen center).
        var click = (x: Double(size.0) / 2, y: Double(size.1) / 2)
        if let spec = ProcessInfo.processInfo.environment["TOTONO_CLICK"] {
            let parts = spec.split(separator: ",").compactMap { Double($0) }
            if parts.count == 2 { click = (parts[0], parts[1]) }
        }
        let hotspots = [(512.0, 500.0), click, (127.0, 423.0)]
        var spot = 0
        dumpSession.mouseMove(x: click.x, y: click.y)
        do {
            // ponytail: TOTONO_NOINPUT disables autoplay taps for control runs; choices then stay open.
            // TOTONO_NOENTER drops Enter taps (clicks only) to isolate input-driven branches.
            let blind = getenv("TOTONO_NOINPUT") != nil
            let noEnter = getenv("TOTONO_NOENTER") != nil
            for step in 1...count {
                if !blind {
                    if !noEnter && step % 3 == 0 { dumpSession.key(28, down: true) }
                    if step % 8 == 0 {
                        let point = hotspots[spot % hotspots.count]; spot += 1
                        dumpSession.mouseMove(x: point.0, y: point.1)
                        dumpSession.key(251, down: true)
                    }
                }
                let state = try dumpSession.step()
                if !blind { dumpSession.key(28, down: false); dumpSession.key(251, down: false) }
                if step % 1000 == 0 { FileHandle.standardError.write(Data("step \(step) sprites=\(dumpSession.spriteCount)\n".utf8)) }
                if state == .finished { print("finished at step \(step)"); break }
            }
        } catch {
            print(dumpSession.dump)
            throw error
        }
        print(dumpSession.dump)
    case "--probe-script", "--boot":
        let path = args.count > 2 ? args[2] : "media/script/main.nut"
        let script = try NutScript(game.read(path)); try script.probe(execute: command == "--boot", files: command == "--boot" ? game : nil)
        print("Squirrel 2.2.5 ARM64: \(command == "--boot" ? "executed" : "loaded") \(path)")
    case "movies":
        // Converts the WMV movies for AVFoundation ahead of time; the app does the same in the background.
        guard MovieCache.converter != nil else { throw PortError("ffmpeg not found. Install it with: brew install ffmpeg") }
        for resource in MovieCache.movies(in: game) {
            let cached = MovieCache.isReady(resource)
            try MovieCache.prepare(resource, files: game)
            print("\(resource): \(cached ? "already converted" : "converted")")
        }
        print("Movies in \(MovieCache.defaultRoot.path)")
    case "constants":
        var seen = Set<String>()
        for path in game.files.keys.sorted() where path.hasSuffix(".nut") {
            for (name, value) in try NutScript(game.read(path)).constants where seen.insert(name).inserted {
                print("\(name)=\(value)")
            }
        }
    case "scripts":
        var ops: [String: Int] = [:], calls: [String: Int] = [:], errors: [[String: String]] = [], source: [String] = [], binary = 0, trailers = 0, constants = 0
        for path in game.files.keys.sorted() where path.hasSuffix(".nut") {
            do {
                let script = try NutScript(game.read(path))
                if script.isSource { try script.probe(); source.append(path) } else { binary += 1 }
                if script.trailerBytes > 0 { trailers += 1 }; constants += script.constantCount
                ops.merge(script.opcodes, uniquingKeysWith: +); calls.merge(script.staticCalls, uniquingKeysWith: +)
            } catch { errors.append(["script": path, "error": String(describing: error)]) }
        }
        try json(["binaryScripts": binary, "sourceScripts": source, "scriptsWithSCRPTrailer": trailers, "serializedConstants": constants, "vmOpcodes": ops, "staticMethodLookups": calls, "errors": errors, "note": "PREPCALLK names include script methods and native APIs. Source files are compiled with Squirrel 2.2.5 and included in counts. Runtime support is not implied by parsing."])
        if !errors.isEmpty { throw PortError("Script scan incomplete: \(errors.count) errors") }
    default: throw PortError("Unknown option: \(command)")
    }
    return true
}

do {
    let args = Array(CommandLine.arguments.dropFirst())
    if try !cli(args) {
        let app = NSApplication.shared
        app.setActivationPolicy(.regular)
        let delegate = AppDelegate(arguments: args)
        app.delegate = delegate
        withExtendedLifetime(delegate) { app.run() }
    }
} catch {
    FileHandle.standardError.write(Data("\(error)\n".utf8)); exit(1)
}
