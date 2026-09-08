import Foundation
import Native

public struct PortError: Error, CustomStringConvertible {
    public let description: String
    public init(_ text: String) { description = text }
}

struct BinaryReader {
    let data: Data
    var offset = 0
    var remaining: Int { data.count - offset }
    mutating func take(_ count: Int) throws -> Data {
        guard count >= 0, count <= remaining else { throw PortError("Truncated data at offset \(offset), requested \(count), remaining \(remaining)") }
        defer { offset += count }
        return data.subdata(in: offset..<offset + count)
    }
    mutating func integer<T: FixedWidthInteger>(_ type: T.Type = T.self) throws -> T {
        let bytes = try take(MemoryLayout<T>.size)
        return bytes.withUnsafeBytes { T(littleEndian: $0.loadUnaligned(as: T.self)) }
    }
    mutating func expect(_ bytes: Data) throws {
        let start = offset
        guard try take(bytes.count) == bytes else { throw PortError("Unexpected signature at offset \(start)") }
    }
}
extension Data {
    mutating func appendLE<T: FixedWidthInteger>(_ value: T) {
        var v = value.littleEndian
        Swift.withUnsafeBytes(of: &v) { append(contentsOf: $0) }
    }
    public var hex: String { map { String(format: "%02x", $0) }.joined() }
    public var sha256: Data {
        var digest = [UInt8](repeating: 0, count: 32)
        withUnsafeBytes { tn_sha256($0.bindMemory(to: UInt8.self).baseAddress, count, &digest) }
        return Data(digest)
    }
    static func fromHex(_ text: String) -> Data {
        let chars = Array(text); return Data(stride(from: 0, to: chars.count, by: 2).map { UInt8(String(chars[$0...$0+1]), radix: 16)! })
    }
}

func aes(_ data: Data, key: Data, iv: Data, encrypt: Bool = false) throws -> Data {
    guard key.count == 32, iv.count == 16 else { throw PortError("AES requires a 32-byte key and 16-byte IV") }
    var out = [UInt8](repeating: 0, count: data.count + 16), size = data.count + 16
    let status = data.withUnsafeBytes { d in key.withUnsafeBytes { k in iv.withUnsafeBytes { v in
        tn_aes(d.bindMemory(to: UInt8.self).baseAddress, data.count, k.bindMemory(to: UInt8.self).baseAddress, v.bindMemory(to: UInt8.self).baseAddress, &out, &size, encrypt ? 1 : 0)
    } } }
    guard status == 0 else { throw PortError("AES-CBC failed, wrong key, padding or damaged data, status \(status)") }
    return Data(out.prefix(size))
}
