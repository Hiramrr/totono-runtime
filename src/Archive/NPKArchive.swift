import Foundation
import Native
import ImageIO

public struct NPKSegment {
    public let offset: UInt64
    public let encryptedSize: Int
    public let storedSize: Int
    public let originalSize: Int
}
public struct NPKEntry {
    public let path: String
    public let size: Int
    public let digest: Data
    public let segments: [NPKSegment]
}
public final class NPKArchive {
    public let url: URL
    public let profile: String
    public let entries: [NPKEntry]
    public let indexDigest: String
    private let key: Data
    private let iv: Data
    // Public compatibility profiles from MwareStuff, Unlicense. See docs/DEPENDENCIES.md.
    static let profiles: [(String, Data)] = [
        ("Totono JAST-compatible", .fromHex("e7e8a5f99baf7c73ae6bdf3d8c90262ff25025a12db539f9cfd6e8e57975b798")),
        ("Totono Steam-compatible", .fromHex("f8370f24ca4e844c6eebf8b860195b6d7226b07d201f40319cbc111d96e1c131"))
    ]
    public init(url: URL, customKey: Data? = nil) throws {
        self.url = url
        let handle = try FileHandle(forReadingFrom: url); defer { try? handle.close() }
        let length = try handle.seekToEnd(); try handle.seek(toOffset: 0)
        guard length >= 32 else { throw PortError("Truncated NPK header: \(url.lastPathComponent)") }
        let header = try Self.exact(handle, 32)
        var r = BinaryReader(data: header)
        try r.expect(Data("NPK3".utf8))
        let version: UInt32 = try r.integer()
        guard version == 1 else { throw PortError("Unsupported NPK3 minor version: \(version)") }
        iv = try r.take(16)
        let count = Int(try r.integer(UInt32.self)), indexSize = Int(try r.integer(UInt32.self))
        guard count <= 1_000_000, indexSize > 0, indexSize <= 64 * 1024 * 1024, indexSize % 16 == 0, UInt64(indexSize) <= length - 32 else { throw PortError("Invalid NPK index bounds") }
        let encrypted = try Self.exact(handle, indexSize)
        indexDigest = (header + encrypted).sha256.hex
        let candidates = customKey.map { [("custom", $0)] } ?? Self.profiles
        var selected: (String, Data, [NPKEntry])?
        var failures: [String] = []
        for (name, candidate) in candidates {
            do {
                let table = try aes(encrypted, key: candidate, iv: iv)
                let parsed = try Self.parse(table, count: count, dataStart: UInt64(32 + indexSize), length: length)
                selected = (name, candidate, parsed); break
            } catch { failures.append("\(name): \(error)") }
        }
        guard let selected else { throw PortError("Cannot open \(url.lastPathComponent). " + failures.joined(separator: "; ")) }
        (profile, key, entries) = selected
    }
    private static func exact(_ h: FileHandle, _ n: Int) throws -> Data {
        let bytes = try h.read(upToCount: n) ?? Data()
        guard bytes.count == n else { throw PortError("Short archive read: expected \(n), got \(bytes.count)") }
        return bytes
    }
    private static func parse(_ data: Data, count: Int, dataStart: UInt64, length: UInt64) throws -> [NPKEntry] {
        var r = BinaryReader(data: data), result: [NPKEntry] = [], names = Set<String>()
        guard count <= data.count / 43 else { throw PortError("Impossible entry count") }
        for _ in 0..<count {
            let mode: UInt8 = try r.integer(), nameSize = Int(try r.integer(UInt16.self))
            guard mode <= 1, nameSize > 0, let name = String(data: try r.take(nameSize), encoding: .utf8) else { throw PortError("Invalid NPK entry mode or UTF-8 path") }
            let normalized = try GamePath.normalize(name)
            guard names.insert(normalized).inserted else { throw PortError("Duplicate path inside archive: \(name)") }
            let size = Int(try r.integer(UInt32.self)), digest = try r.take(32), n = Int(try r.integer(UInt32.self))
            guard n <= r.remaining / 20 else { throw PortError("Invalid segment count for \(name)") }
            var segments: [NPKSegment] = [], total = 0
            for _ in 0..<n {
                let off: UInt64 = try r.integer(), encrypted = Int(try r.integer(UInt32.self)), stored = Int(try r.integer(UInt32.self)), original = Int(try r.integer(UInt32.self))
                guard off >= dataStart, off <= length, UInt64(encrypted) <= length - off,
                      encrypted > 0, encrypted % 16 == 0, stored < encrypted, encrypted - stored <= 16,
                      stored <= original, original <= 64 * 1024 * 1024 else { throw PortError("Invalid segment bounds for \(name)") }
                total += original
                segments.append(NPKSegment(offset: off, encryptedSize: encrypted, storedSize: stored, originalSize: original))
            }
            guard total == size else { throw PortError("Segment sizes do not match entry size: \(name)") }
            result.append(NPKEntry(path: name, size: size, digest: digest, segments: segments))
        }
        guard r.remaining == 0 else { throw PortError("Trailing NPK table data at \(r.offset)") }
        return result
    }
    static func isDecodableWebP(_ data: Data) -> Bool {
        guard data.count >= 12, data.prefix(4) == Data("RIFF".utf8), data[8..<12] == Data("WEBP".utf8) else { return false }
        let size = UInt32(data[4]) | UInt32(data[5]) << 8 | UInt32(data[6]) << 16 | UInt32(data[7]) << 24
        guard UInt64(size) + 8 == data.count,
              let source = CGImageSourceCreateWithData(data as CFData, nil), CGImageSourceGetCount(source) == 1,
              let properties = CGImageSourceCopyPropertiesAtIndex(source, 0, nil) as? [CFString: Any],
              let width = properties[kCGImagePropertyPixelWidth] as? Int,
              let height = properties[kCGImagePropertyPixelHeight] as? Int,
              (1...16384).contains(width), (1...16384).contains(height), width * height <= 64 * 1024 * 1024,
              CGImageSourceCreateImageAtIndex(source, 0, [kCGImageSourceShouldCacheImmediately: true] as CFDictionary) != nil,
              CGImageSourceGetStatusAtIndex(source, 0) == .statusComplete else { return false }
        return true
    }
    public func read(_ entry: NPKEntry, allowTransformedWebP: Bool = false) throws -> Data {
        // ponytail: whole resources are buffered up to 256 MiB; replace with segment streaming for larger media.
        guard entry.size <= 256 * 1024 * 1024 else { throw PortError("Resource exceeds current 256 MiB in-memory limit: \(entry.path). Streaming support required.") }
        let h = try FileHandle(forReadingFrom: url); defer { try? h.close() }
        var result = Data(); result.reserveCapacity(entry.size)
        for s in entry.segments {
            try h.seek(toOffset: s.offset)
            let raw = try aes(Self.exact(h, s.encryptedSize), key: key, iv: iv)
            guard raw.count == s.storedSize else { throw PortError("Decrypted segment size mismatch: \(entry.path)") }
            if s.storedSize < s.originalSize {
                var output = [UInt8](repeating: 0, count: s.originalSize)
                let status = raw.withUnsafeBytes { tn_zstd($0.bindMemory(to: UInt8.self).baseAddress, raw.count, &output, output.count) }
                guard status == 0 else { throw PortError("Zstandard decode failed: \(entry.path)") }
                result.append(contentsOf: output)
            } else { result.append(raw) }
        }
        let mismatch = "SHA-256 mismatch: \(entry.path)\nExpected: \(entry.digest.hex)\nActual: \(result.sha256.hex)\nContent signature: \(result.prefix(12).hex)"
        if result.count == entry.size, result.sha256 != entry.digest,
           url.lastPathComponent.lowercased() == "cg-001.npk", entry.path.lowercased().hasPrefix("media/cg/"),
           ["png", "jpg"].contains(URL(fileURLWithPath: entry.path).pathExtension.lowercased()), Self.isDecodableWebP(result) {
            if allowTransformedWebP { return result }
            // ponytail: same shape the opt-in accepts; hint it instead of failing silently about integrity.
            throw PortError(mismatch + "\nLocal WebP with a stale hash; retry with --allow-transformed-webp or the in-app checkbox.")
        }
        guard result.count == entry.size, result.sha256 == entry.digest else { throw PortError(mismatch) }
        return result
    }
}
