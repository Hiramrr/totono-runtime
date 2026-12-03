import Foundation
import Native

public struct Instruction: Codable {
    public let offset: Int
    public let opcode: UInt8
    public let a0: UInt8
    public let a1: Int32
    public let a2: UInt8
    public let a3: UInt8
}
public struct ScriptFunction {
    public let source: String
    public let name: String
    public let instructions: [Instruction]
    public let literals: [String?]
    public let lines: [(Int, Int)]
    public func line(at pc: Int) -> Int { lines.last(where: { $0.1 <= pc })?.0 ?? 0 }
}

public final class NutScript {
    public let isSource: Bool
    public private(set) var functions: [ScriptFunction] = []
    public private(set) var nativeClosure = Data()
    public private(set) var trailerBytes = 0
    public private(set) var constantCount = 0
    public private(set) var constants: [(String, String)] = []
    public let original: Data
    private var r: BinaryReader
    private var width = 4
    private var functionCount = 0
    public static let opcodeNames = [
        "LINE", "LOAD", "LOADINT", "LOADFLOAT", "DLOAD", "TAILCALL", "CALL", "PREPCALL", "PREPCALLK", "GETK", "MOVE", "NEWSLOT", "DELETE", "SET", "GET", "EQ", "NE", "ARITH", "BITW", "RETURN", "LOADNULLS", "LOADROOTTABLE", "LOADBOOL", "DMOVE", "JMP", "JNZ", "JZ", "LOADFREEVAR", "VARGC", "GETVARGV", "NEWTABLE", "NEWARRAY", "APPENDARRAY", "GETPARENT", "COMPARITH", "COMPARITHL", "INC", "INCL", "PINC", "PINCL", "CMP", "EXISTS", "INSTANCEOF", "AND", "OR", "NEG", "NOT", "BWNOT", "CLOSURE", "YIELD", "RESUME", "FOREACH", "POSTFOREACH", "DELEGATE", "CLONE", "TYPEOF", "PUSHTRAP", "POPTRAP", "THROW", "CLASS", "NEWSLOTA", "MWARE_TOSTRING"
    ]
    public static func opcodeName(_ value: UInt8) -> String { Int(value) < opcodeNames.count ? opcodeNames[Int(value)] : String(format: "UNKNOWN_0x%02X", value) }

    public init(_ data: Data, native: Bool = false) throws {
        original = data
        r = BinaryReader(data: data)
        isSource = !data.starts(with: Data("SCRP".utf8)) && !data.starts(with: Data([0xfa, 0xfa]))
        if isSource {
            guard String(data: data, encoding: .utf8) != nil else { throw PortError("Unsupported NUT text encoding") }
            var size = 0, error = [CChar](repeating: 0, count: 4096)
            let pointer = data.withUnsafeBytes { tn_compile($0.bindMemory(to: UInt8.self).baseAddress, data.count, &size, &error, error.count) }
            guard let pointer else { throw PortError("Squirrel compile failed\n" + String(cString: error)) }
            defer { tn_free(pointer) }
            let compiled = try NutScript(Data(bytes: pointer, count: size), native: true)
            functions = compiled.functions; nativeClosure = compiled.nativeClosure
            return
        }
        var closureEnd = data.count
        if data.starts(with: Data("SCRP".utf8)) {
            try r.expect(Data("SCRP".utf8))
            let start = Int(try r.integer(UInt32.self)), length = Int(try r.integer(UInt32.self)), end = Int(try r.integer(UInt32.self))
            guard start == 16, length >= 10, end == start + length, end <= data.count else { throw PortError("Invalid SCRP bytecode bounds") }
            closureEnd = end
        } else { width = native ? 8 : 4 }
        try r.expect(Data([0xfa, 0xfa])); nativeClosure.append(contentsOf: [0xfa, 0xfa])
        try tag(0x53514952)
        guard try wide() == 1 else { throw PortError("Unsupported Squirrel character width") }
        try function(depth: 0)
        try tag(0x5441494c)
        guard r.offset == closureEnd else { throw PortError("SCRP closure length mismatch: parsed \(r.offset), header \(closureEnd)") }
        trailerBytes = data.count - closureEnd
        if trailerBytes > 0 {
            constantCount = Int(try r.integer(UInt32.self))
            guard constantCount <= r.remaining / 8 else { throw PortError("Invalid SCRP constant count") }
            var source = "", names = Set<String>()
            func quoted(_ text: String) -> String {
                "\"" + text.utf8.map { String(format: "\\x%02X", $0) }.joined() + "\""
            }
            func string(_ size: Int) throws -> String {
                let bytes = try r.take(size)
                guard size > 0, bytes.last == 0, let text = String(data: bytes.dropLast(), encoding: .utf8), !text.contains("\0") else {
                    throw PortError("Invalid SCRP constant string")
                }
                return text
            }
            for _ in 0..<constantCount {
                let name = try string(Int(r.integer(UInt16.self)))
                guard !name.isEmpty, names.insert(name).inserted else { throw PortError("Empty or duplicate SCRP constant name") }
                let type = try r.integer(UInt32.self), value: String
                switch type {
                case 0x05000002: value = String(try r.integer(Int32.self))
                case 0x05000004:
                    let number = Float(bitPattern: try r.integer(UInt32.self))
                    guard number.isFinite else { throw PortError("Nonfinite SCRP constant") }
                    value = String(number)
                case 0x08000010: value = try quoted(string(Int(r.integer(UInt32.self))))
                default: throw PortError(String(format: "Unsupported SCRP constant type 0x%08X", type))
                }
                constants.append((name, value))
                source += "getroottable()[\(quoted(name))] <- \(value);\n"
            }
            guard r.remaining == 0 else { throw PortError("Trailing bytes after SCRP constants") }
            // Native payload: original closure followed by a constant initializer closure.
            if !source.isEmpty { nativeClosure.append(try NutScript(Data(source.utf8)).nativeClosure) }
        }
    }
    private func wide(signed: Bool = false) throws -> Int64 {
        let value: Int64
        if width == 4 {
            let bits: UInt32 = try r.integer()
            value = signed ? Int64(Int32(bitPattern: bits)) : Int64(bits)
        } else { value = try r.integer(Int64.self) }
        nativeClosure.appendLE(value)
        return value
    }
    private func count() throws -> Int {
        let n = try wide()
        guard n >= 0, n <= 2_000_000, n <= r.data.count else { throw PortError("Invalid Squirrel count at \(r.offset - width)") }
        return Int(n)
    }
    private func tag(_ expected: Int64 = 0x50415254) throws {
        let off = r.offset
        guard try wide() == expected else { throw PortError("Invalid Squirrel section at \(off)") }
    }
    private func copy(_ n: Int) throws -> Data {
        let bytes = try r.take(n); nativeClosure.append(bytes); return bytes
    }
    private func object() throws -> String? {
        let type: UInt32 = try r.integer(); nativeClosure.appendLE(type)
        switch type {
        case 0x08000010:
            let n = try count(), bytes = try copy(n)
            // Preserve original bytes in the native stream. Fallback is for debug names only.
            return String(data: bytes, encoding: .utf8) ?? String(data: bytes, encoding: .shiftJIS)
        case 0x05000002: _ = try wide(signed: true); return nil
        case 0x05000004: _ = try copy(4); return nil
        case 0x01000001: return nil
        default: throw PortError(String(format: "Unsupported Squirrel literal 0x%08X at %d", type, r.offset - 4))
        }
    }
    private func function(depth: Int) throws {
        functionCount += 1
        guard depth < 128, functionCount <= 100_000 else { throw PortError("Squirrel function nesting/count limit") }
        try tag(); let source = try object() ?? "?", name = try object() ?? "<anonymous>"
        try tag()
        let nl = try count(), np = try count(), no = try count(), nv = try count(), ni = try count(), nd = try count(), nc = try count(), nf = try count()
        try tag(); var literals: [String?] = []
        for _ in 0..<nl { literals.append(try object()) }
        try tag(); for _ in 0..<np { _ = try object() }
        try tag(); for _ in 0..<no { _ = try wide(); _ = try object(); _ = try object() }
        try tag(); for _ in 0..<nv { _ = try object(); for _ in 0..<3 { _ = try wide() } }
        try tag(); var lines: [(Int, Int)] = []
        for _ in 0..<ni { lines.append((Int(try wide()), Int(try wide()))) }
        try tag(); for _ in 0..<nd { _ = try wide(signed: true) }
        try tag(); var instructions: [Instruction] = []
        guard nc <= r.remaining / 8 else { throw PortError("Truncated instruction array") }
        for _ in 0..<nc {
            let offset = r.offset
            var ins = BinaryReader(data: try copy(8))
            let a1: Int32 = try ins.integer(), op: UInt8 = try ins.integer(), a0: UInt8 = try ins.integer(), a2: UInt8 = try ins.integer(), a3: UInt8 = try ins.integer()
            if [1, 4, 8, 9].contains(op) && (a1 < 0 || Int(a1) >= nl) { throw PortError("Invalid literal index at \(offset)") }
            if op == 4 && Int(a3) >= nl { throw PortError("Invalid second DLOAD literal index at \(offset)") }
            instructions.append(Instruction(offset: offset, opcode: op, a0: a0, a1: a1, a2: a2, a3: a3))
        }
        try tag(); for _ in 0..<nf { try function(depth: depth + 1) }
        let stack = try wide(); let flags = try copy(2)
        guard stack >= 0, stack <= 255, flags.allSatisfy({ $0 <= 1 }) else { throw PortError("Invalid function stack or flags") }
        functions.append(ScriptFunction(source: source, name: name, instructions: instructions, literals: literals, lines: lines))
    }
    public func probe(execute: Bool = false, files: GameFiles? = nil) throws {
        let data = nativeClosure
        let resolution = try files?.screenSize() ?? (0, 0)
        let loader = files.map { ScriptLoader(files: $0) }
        let context = loader.map { Unmanaged.passUnretained($0).toOpaque() }
        var error = [CChar](repeating: 0, count: 16384)
        let result = data.withUnsafeBytes { tn_squirrel($0.bindMemory(to: UInt8.self).baseAddress, data.count, execute ? 1 : 0, resolution.0, resolution.1, loader == nil ? nil : loadScript, context, &error, error.count) }
        withExtendedLifetime(loader) {}
        guard result == 0 else { throw PortError("Squirrel \(execute ? "execution" : "load") failed\n" + String(cString: error)) }
    }
    public var opcodes: [String: Int] {
        var result: [String: Int] = [:]
        for f in functions { for i in f.instructions { result[Self.opcodeName(i.opcode), default: 0] += 1 } }
        return result
    }
    public func disassembly() -> String {
        functions.map { fn in
            let header = "Script: \(fn.source)\nFunction: \(fn.name)"
            let rows = fn.instructions.enumerated().map { pc, i in
                var note = ""
                if [1, 4, 8, 9, 15, 16].contains(i.opcode), Int(i.a1) < fn.literals.count, let literal = fn.literals[Int(i.a1)] {
                    note = " " + String(reflecting: literal)
                }
                if i.opcode == 4, let literal = fn.literals[Int(i.a3)] { note += " " + String(reflecting: literal) }
                return "\(pc) line=\(fn.line(at: pc)) offset=\(i.offset) \(Self.opcodeName(i.opcode)) [\(i.a0), \(i.a1), \(i.a2), \(i.a3)]\(note)"
            }
            return ([header] + rows).joined(separator: "\n")
        }.joined(separator: "\n\n")
    }
    public var staticCalls: [String: Int] {
        var result: [String: Int] = [:]
        for f in functions { for i in f.instructions where i.opcode == 8 {
            if let name = f.literals[Int(i.a1)] { result[name, default: 0] += 1 }
        } }
        return result
    }
}

/// A persistent session. Each step advances native actions by the host-supplied frame time.
public final class ScriptSession {
    public enum State { case suspended, finished }
    private let handle: OpaquePointer
    private let loader: ScriptLoader?
    private let saveFolder: URL
    public init(script: NutScript, files: GameFiles? = nil, saveRoot: URL? = nil, movieRoot: URL? = MovieCache.defaultRoot) throws {
        let root = saveRoot ?? FileManager.default.urls(for: .applicationSupportDirectory, in: .userDomainMask)[0].appendingPathComponent("Totono/Save", isDirectory: true)
        guard root.isFileURL, !root.path.contains("\0") else { throw PortError("Save root must be a local file URL without NUL") }
        let loader = files.map { ScriptLoader(files: $0) }
        self.loader = loader
        let resolution = try files?.screenSize() ?? (0, 0)
        let fonts = try files?.fontFiles() ?? [:]
        let context = loader.map { Unmanaged.passUnretained($0).toOpaque() }
        var error = [CChar](repeating: 0, count: 16384)
        let data = script.nativeClosure
        guard let vm = data.withUnsafeBytes({ tn_session_open($0.bindMemory(to: UInt8.self).baseAddress, data.count, resolution.0, resolution.1, loader == nil ? nil : loadScript, context, &error, error.count) }) else {
            throw PortError("Squirrel session load failed\n" + String(cString: error))
        }
        handle = vm
        tn_session_set_resource_loader(vm, loader == nil ? nil : loadResource)
        for (face, path) in fonts { face.withCString { name in path.withCString { tn_session_add_font(vm, name, $0) } } }
        saveFolder = root.standardizedFileURL.resolvingSymlinksInPath()
        saveFolder.path.withCString { tn_session_set_save_root(vm, $0) }
        if let movieRoot, movieRoot.isFileURL { movieRoot.standardizedFileURL.path.withCString { tn_session_set_movie_root(vm, $0) } }
    }
    deinit { tn_session_close(handle); withExtendedLifetime(loader) {} }
    public func requestClose() throws -> Bool {
        var error = [CChar](repeating: 0, count: 4096)
        let result = tn_session_request_close(handle, &error, error.count)
        if result == 2 { throw PortError(String(cString: error)) }
        return result == 1
    }
    public var spriteCount: Int { Int(tn_session_sprite_count(handle)) }
    public var dump: String { String(cString: tn_session_dump(handle)) }
    public func evalProbe(_ source: String) -> String {
        var error = [CChar](repeating: 0, count: 4096)
        return source.withCString { tn_session_eval_probe(handle, $0, &error, error.count) == 0 ? "ok" : String(cString: error) }
    }
    public func key(_ code: Int32, down: Bool) { tn_session_key(handle, code, down ? 1 : 0) }
    public func mouseMove(x: Double, y: Double) { tn_session_mouse(handle, x, y) }
    public func wheel(_ notches: Int32) { tn_session_wheel(handle, notches) }
    public func render(width: Int32, height: Int32) throws -> CGImage {
        var error = [CChar](repeating: 0, count: 4096)
        guard let image = tn_session_render(handle, width, height, &error, error.count) else { throw PortError(String(cString: error)) }
        return image
    }
    public var windowTitle: String { String(cString: tn_session_window_title(handle)) }
    public var saveError: String { String(cString: tn_session_save_error(handle)) }
    /// Window settings chosen in the game's configuration screen. `width` and `height` are 0 until a size is chosen.
    public struct DisplayConfig: Equatable {
        public var fullScreen: Bool, fixedAspect: Bool, width: Int32, height: Int32
        public init(fullScreen: Bool = false, fixedAspect: Bool = true, width: Int32 = 0, height: Int32 = 0) {
            self.fullScreen = fullScreen; self.fixedAspect = fixedAspect; self.width = width; self.height = height
        }
    }
    /// The settings and a revision that changes each time the script applies them.
    public var displayConfig: (config: DisplayConfig, revision: UInt32) {
        var full: Int32 = 0, fixed: Int32 = 0, width: Int32 = 0, height: Int32 = 0
        let revision = tn_session_display_config(handle, &full, &fixed, &width, &height)
        return (DisplayConfig(fullScreen: full != 0, fixedAspect: fixed != 0, width: width, height: height), revision)
    }
    /// Tells the script the host's current settings without counting as a script-side apply.
    public func setDisplayConfig(_ config: DisplayConfig) {
        tn_session_set_display_config(handle, config.fullScreen ? 1 : 0, config.fixedAspect ? 1 : 0, config.width, config.height)
    }
    /// True once the script asked the application to quit; `step` then reports `.finished`.
    public var exitRequested: Bool { tn_session_exit_requested(handle) != 0 }
    /// True once the script asked for a restart; `step` then reports `.finished` and the host opens a new session.
    public var rebootRequested: Bool { tn_session_reboot_requested(handle) != 0 }
    /// Game coordinates the script moved the pointer to since the previous call.
    public func takeCursorWarp() -> (x: Double, y: Double)? {
        var x = 0.0, y = 0.0
        return tn_session_take_cursor_warp(handle, &x, &y) != 0 ? (x, y) : nil
    }
    /// The web link the script asked to open since the previous call.
    public func takeOpenURL() -> URL? {
        let text = String(cString: tn_session_take_open_url(handle))
        guard !text.isEmpty else { return nil }
        // The only local target is the save folder itself (F1 shows it).
        if text.hasPrefix("file://") { let url = URL(fileURLWithPath: String(text.dropFirst(7)), isDirectory: true); return url.path == saveFolder.path ? url : nil }
        guard let url = URL(string: text), ["http", "https"].contains(url.scheme?.lowercased() ?? "") else { return nil }
        return url
    }
    public func step(elapsed: TimeInterval = 1.0 / 60.0) throws -> State {
        guard elapsed.isFinite, elapsed >= 0, elapsed <= 60 else { throw PortError("Frame interval must be in 0...60 seconds") }
        tn_session_frame_time(handle, elapsed)
        var error = [CChar](repeating: 0, count: 16384)
        switch tn_session_step(handle, &error, error.count) {
        case 0: return .finished
        case 2: return .suspended
        default: throw PortError("Squirrel execution failed\n" + String(cString: error))
        }
    }
}

private final class ScriptLoader {
    let files: GameFiles
    init(files: GameFiles) { self.files = files }
    func read(_ path: String) throws -> Data {
        let path = try GamePath.normalize(path)
        if files.files[path] != nil { return try files.read(path) }
        return try files.read("media/script/" + path)
    }
}
private let loadScript: @convention(c) (UnsafeMutableRawPointer?, UnsafePointer<CChar>?, UnsafeMutablePointer<Int>?, UnsafeMutablePointer<CChar>?, Int) -> UnsafeMutablePointer<UInt8>? = { context, path, size, error, capacity in
    guard let context, let path, let size else { return nil }
    do {
        let loader = Unmanaged<ScriptLoader>.fromOpaque(context).takeUnretainedValue()
        // The session loads these bytes right away and reports any defect itself; a separate trial load
        // in a throwaway VM doubled the cost of every scene change.
        let script = try NutScript(loader.read(String(cString: path)))
        let bytes = script.nativeClosure
        guard let output = malloc(bytes.count)?.assumingMemoryBound(to: UInt8.self) else { throw PortError("Script allocation failed") }
        bytes.copyBytes(to: output, count: bytes.count); size.pointee = bytes.count
        return output
    } catch let problem {
        if let error, capacity > 0 { String(describing: problem).withCString { _ = strncpy(error, $0, capacity - 1) }; error[capacity - 1] = 0 }
        return nil
    }
}

private let loadResource: TNLoadScript = { context, path, size, error, capacity in
    guard let context, let path, let size else { return nil }
    do {
        let files = Unmanaged<ScriptLoader>.fromOpaque(context).takeUnretainedValue().files
        let bytes = try files.read(String(cString: path))
        guard let output = malloc(max(1, bytes.count))?.assumingMemoryBound(to: UInt8.self) else { throw PortError("Resource allocation failed") }
        bytes.copyBytes(to: output, count: bytes.count); size.pointee = bytes.count
        return output
    } catch let problem {
        if let error, capacity > 0 { String(describing: problem).withCString { _ = strncpy(error, $0, capacity - 1) }; error[capacity - 1] = 0 }
        return nil
    }
}
