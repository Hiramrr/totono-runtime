import Foundation
import Native

// Test/diagnostic surface for the Mware save containers. Production game
// flows go through SQFile; these helpers expose the same native decoders so
// tests can assert structural properties of real Windows saves.
public func mwcfDecode(_ data: Data) throws -> Data {
    var outSize = 0
    var error = [CChar](repeating: 0, count: 1024)
    guard let ptr = data.withUnsafeBytes({ raw -> UnsafeMutablePointer<UInt8>? in
        guard let base = raw.bindMemory(to: UInt8.self).baseAddress else { return nil }
        return tn_mwcf_decode(base, data.count, &outSize, &error, error.count)
    }) else {
        throw PortError("MWCF decode failed: " + String(cString: error))
    }
    defer { tn_free(ptr) }
    return Data(bytes: ptr, count: outSize)
}

private func parseSummary(_ text: String) -> [String: String] {
    var out: [String: String] = [:]
    for part in text.split(separator: ";") {
        let kv = part.split(separator: "=", maxSplits: 1)
        if kv.count == 2 { out[String(kv[0])] = String(kv[1]) }
    }
    return out
}

public func snapshotSummary(_ snapshot: Data) throws -> [String: String] {
    var error = [CChar](repeating: 0, count: 1024)
    guard let ptr = snapshot.withUnsafeBytes({ raw -> UnsafeMutablePointer<CChar>? in
        guard let base = raw.bindMemory(to: UInt8.self).baseAddress else { return nil }
        return tn_snapshot_summary(base, snapshot.count, &error, error.count)
    }) else {
        throw PortError("Snapshot parse failed: " + String(cString: error))
    }
    defer { tn_free(ptr) }
    return parseSummary(String(cString: ptr))
}

public func snapshotTailSummary(_ snapshot: Data) throws -> [String: String] {
    var error = [CChar](repeating: 0, count: 1024)
    guard let ptr = snapshot.withUnsafeBytes({ raw -> UnsafeMutablePointer<CChar>? in
        guard let base = raw.bindMemory(to: UInt8.self).baseAddress else { return nil }
        return tn_snapshot_tail_summary(base, snapshot.count, &error, error.count)
    }) else {
        throw PortError("Snapshot tail parse failed: " + String(cString: error))
    }
    defer { tn_free(ptr) }
    return parseSummary(String(cString: ptr))
}

public func framesSummary(_ frames: Data) throws -> [String: String] {
    var error = [CChar](repeating: 0, count: 1024)
    guard let ptr = frames.withUnsafeBytes({ raw -> UnsafeMutablePointer<CChar>? in
        guard let base = raw.bindMemory(to: UInt8.self).baseAddress else { return nil }
        return tn_frames_summary(base, frames.count, &error, error.count)
    }) else {
        throw PortError("Frames parse failed: " + String(cString: error))
    }
    defer { tn_free(ptr) }
    return parseSummary(String(cString: ptr))
}

public func writeSaveDataValidate(_ table: Data) throws -> [String: String] {
    var error = [CChar](repeating: 0, count: 1024)
    guard let ptr = table.withUnsafeBytes({ raw -> UnsafeMutablePointer<CChar>? in
        guard let base = raw.bindMemory(to: UInt8.self).baseAddress else { return nil }
        return tn_writesavedata_validate(base, table.count, &error, error.count)
    }) else {
        throw PortError("Table parse failed: " + String(cString: error))
    }
    defer { tn_free(ptr) }
    return parseSummary(String(cString: ptr))
}
