import Foundation

public enum GamePath {
    public static func normalize(_ path: String) throws -> String {
        let path = path.replacingOccurrences(of: "\\", with: "/").precomposedStringWithCanonicalMapping
        guard !path.isEmpty, !path.hasPrefix("/"), !path.contains(":"), !path.contains("\0") else { throw PortError("Invalid virtual path: \(path)") }
        let parts = path.split(separator: "/", omittingEmptySubsequences: false)
        guard parts.allSatisfy({ !$0.isEmpty && $0 != "." && $0 != ".." }) else { throw PortError("Unsafe virtual path: \(path)") }
        return path.lowercased()
    }
}

public final class GameFiles {
    public let allowTransformedWebP: Bool
    public private(set) var transformedResources = Set<String>()
    public let root: URL
    public let archives: [NPKArchive]
    public private(set) var files: [String: (NPKArchive, NPKEntry)] = [:]
    public private(set) var overrides = 0
    public init(root: URL, allowTransformedWebP: Bool = false) throws {
        self.allowTransformedWebP = allowTransformedWebP
        self.root = root.standardizedFileURL
        let fm = FileManager.default
        let base = try fm.contentsOfDirectory(at: root, includingPropertiesForKeys: nil).filter { $0.pathExtension.lowercased() == "npk" }.sorted { $0.lastPathComponent < $1.lastPathComponent }
        let patch = root.appendingPathComponent("patch")
        let patches = fm.fileExists(atPath: patch.path) ? try fm.contentsOfDirectory(at: patch, includingPropertiesForKeys: nil).filter { $0.pathExtension.lowercased() == "npk" }.sorted { $0.lastPathComponent < $1.lastPathComponent } : []
        archives = try (base + patches).map { try NPKArchive(url: $0) }
        guard !archives.isEmpty else { throw PortError("No NPK3 archives found. NPA editions are not supported by this Mware runtime.") }
        for archive in archives {
            for entry in archive.entries {
                let key = try GamePath.normalize(entry.path)
                if let previous = files[key] {
                    guard archive.url.deletingLastPathComponent().lastPathComponent == "patch" else { throw PortError("Ambiguous base resource \(entry.path) in \(previous.0.url.lastPathComponent) and \(archive.url.lastPathComponent)") }
                    overrides += 1
                }
                files[key] = (archive, entry)
            }
        }
    }
    public func read(_ path: String) throws -> Data {
        guard let (archive, entry) = files[try GamePath.normalize(path)] else { throw PortError("Missing game resource: \(path)") }
        let bytes = try archive.read(entry, allowTransformedWebP: allowTransformedWebP)
        if bytes.sha256 != entry.digest { transformedResources.insert(try GamePath.normalize(path)) }
        return bytes
    }
    public func fontFiles() throws -> [String: String] {
        let text = String(decoding: try read("setting.ini"), as: UTF8.self)
        var section = "", result: [String: String] = [:]
        for raw in text.components(separatedBy: .newlines) {
            let line = raw.trimmingCharacters(in: .whitespaces)
            if line.hasPrefix("[") { section = line; continue }
            guard section == "[Font]", !line.isEmpty, !line.hasPrefix("#") else { continue }
            let parts = line.split(separator: "=", maxSplits: 1).map { $0.trimmingCharacters(in: .whitespaces) }
            guard parts.count == 2, !parts[0].isEmpty, !parts[0].contains("\0"), parts[1].hasPrefix("\""), parts[1].hasSuffix("\""), parts[1].count > 2,
                  result[parts[0]] == nil, result.count < 128 else { throw PortError("Invalid or duplicate font mapping in setting.ini") }
            result[parts[0]] = try GamePath.normalize(String(parts[1].dropFirst().dropLast()))
        }
        return result
    }
    public func screenSize() throws -> (Int32, Int32) {
        let text = String(decoding: try read("setting.ini"), as: UTF8.self)
        var values: [String: Int32] = [:], section = ""
        for raw in text.components(separatedBy: .newlines) {
            let line = raw.trimmingCharacters(in: .whitespaces)
            if line.hasPrefix("[") { section = line; continue }
            guard section == "[Init]" else { continue }
            let parts = line.split(separator: "=", maxSplits: 1).map { $0.trimmingCharacters(in: .whitespaces) }
            if parts.count == 2, ["SCREEN_WIDTH", "SCREEN_HEIGHT"].contains(parts[0]), let n = Int32(parts[1]) { values[parts[0]] = n }
        }
        guard let w = values["SCREEN_WIDTH"], let h = values["SCREEN_HEIGHT"], (1...8192).contains(w), (1...8192).contains(h) else { throw PortError("Invalid or missing screen dimensions in setting.ini") }
        return (w, h)
    }
    public func validate() throws {
        _ = try screenSize()
        for path in ["setting.ini", "media/script/main.nut", "media/script/system/boot.nut"] { _ = try read(path) }
        for prefix in ["media/cg/", "media/font/", "media/voice/", "media/sound/", "media/dx/"] {
            guard files.keys.contains(where: { $0.hasPrefix(prefix) }) else { throw PortError("Missing resource category: \(prefix)") }
        }
    }
    public var counts: [String: Int] {
        Dictionary(grouping: files.keys, by: { URL(fileURLWithPath: $0).pathExtension.lowercased() }).mapValues(\.count)
    }
}
