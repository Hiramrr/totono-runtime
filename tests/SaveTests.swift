import XCTest
import Native
@testable import Core

final class SaveTests: XCTestCase {
    func testGraphRoundtripAcrossVMsPreservesCyclesAndSharedReferences() {
        XCTAssertEqual(tn_graph_codec_selfcheck(), 1)
    }
    // Opt-in local fixtures; never copy private game data into the test suite.
    func testLocalWindowsExamplesReadOnly() throws {
        guard let directory = ProcessInfo.processInfo.environment["TOTONO_WINDOWS_SAVES"] else {
            throw XCTSkip("Set TOTONO_WINDOWS_SAVES to the directory containing 0001 and 0070")
        }
        for (slot, sizes, snapshotOffset) in [("0001", [79, 795, 16220787], 210061), ("0070", [48, 774, 10402108], 763162)] {
            let root = URL(fileURLWithPath: directory).appendingPathComponent(slot)
            let names = ["info.npf", "val.npf", "frames.npf"]
            let originals = try names.map { try Data(contentsOf: root.appendingPathComponent($0)) }
            let source = """
            local f = SQFile("windows"), root = GetSavePathRoot();
            if(f.open(root + "/info.npf", 0, 1) != 0 || f.getFileSize() != \(sizes[0]) || f.readString(0) != "NPFS") throw "info";
            f.close();
            if(f.open(root + "/val.npf", 0, 1) != 0 || f.getFileSize() != \(sizes[1]) || f.readString(0) != "NPFS") throw "variables";
            f.close();
            if(f.open(root + "/frames.npf", 0, 1) != 0 || f.getFileSize() != \(sizes[2])) throw "frames size";
            if(f.readInteger() != 2 || f.readInteger() != 2 || f.readString(0) != "Version") throw "frames metadata";
            f.seekStart(\(snapshotOffset));
            if(f.readString(0) != "ROOT") throw "snapshot boundary";
            f.close();
            // Known blocker, not a successful load: the native entry point rejects
            // restoration before looking up the file or invoking any callback.
            local failure = null, callbacks = 0;
            local callback = function(o) { callbacks++; };
            try { DeserializeRootTable("::LOADFILE::", callback, callback, callback); }
            catch(e) { failure = e; }
            if(failure != "VM snapshot load is not implemented; saved frames cannot be restored yet" || callbacks != 0)
                throw "snapshot blocker changed: replace this check with a restore roundtrip";
            """
            XCTAssertEqual(try ScriptSession(script: NutScript(Data(source.utf8)), saveRoot: root).step(), .finished)
            for (index, name) in names.enumerated() {
                XCTAssertEqual(try Data(contentsOf: root.appendingPathComponent(name)), originals[index])
            }
        }
    }
    func testWindowsContainerAndMalformedBlocks() throws {
        let root = FileManager.default.temporaryDirectory.appendingPathComponent(UUID().uuidString)
        try FileManager.default.createDirectory(at: root, withIntermediateDirectories: true)
        defer { try? FileManager.default.removeItem(at: root) }
        // Synthetic Zstandard frame containing 1000 A bytes, reused from ArchiveTests.
        let packed = Data.fromHex("28b52ffd60e8024d00001041410100e32b8005")
        var block = Data("BLCK\0".utf8)
        block.appendLE(UInt32(packed.count)); block.appendLE(UInt32(1000)); block.append(packed)
        var valid = Data("MWCF\0".utf8)
        valid.appendLE(UInt32(2000)); valid.append(block); valid.append(block)
        try valid.write(to: root.appendingPathComponent("valid.npf"))
        var badSize = valid; badSize[18] = 0xff
        var badMagic = valid; badMagic[9] = 0
        var badZstd = valid; badZstd[22] = 0
        var tooLarge = valid; tooLarge[8] = 0xff
        let malformed = [Data(valid.prefix(8)), Data(valid.dropLast()), badSize, badMagic, badZstd, tooLarge, valid + Data([0])]
        for (i, bytes) in malformed.enumerated() {
            try bytes.write(to: root.appendingPathComponent("bad\(i).npf"))
        }
        let source = """
        local f = SQFile("test"), root = GetSavePathRoot();
        for(local i = 0; i < 7; i++) {
            local caught = false;
            try { f.open(root + "/bad" + i + ".npf", 0, 1); } catch(e) { caught = true; }
            if(!caught) throw "malformed container accepted";
        }
        if(f.open(root + "/valid.npf", 0, 1) != 0 || f.getFileSize() != 2000) throw "decoded size";
        for(local i = 0; i < 500; i++) if(f.readInteger() != 1094795585) throw "decoded data";
        f.close();
        if(f.open(root + "/valid.npf", 0, 0) != 0 || f.readInteger() != 1178818381) throw "raw access";
        f.close();
        """
        XCTAssertEqual(try ScriptSession(script: NutScript(Data(source.utf8)), saveRoot: root).step(), .finished)
        XCTAssertEqual(try Data(contentsOf: root.appendingPathComponent("valid.npf")), valid)
    }
    func testEncodedWriteProducesMWCFRoundtrip() throws {        let root = FileManager.default.temporaryDirectory.appendingPathComponent(UUID().uuidString)
        try FileManager.default.createDirectory(at: root, withIntermediateDirectories: true)
        defer { try? FileManager.default.removeItem(at: root) }
        try Data("previous\0".utf8).write(to: root.appendingPathComponent("enc.npf"))
        let source = """
        local f = SQFile("w"), root = GetSavePathRoot();
        if(f.open(root + "/enc.npf", 1, 1) != 0) throw "write open failed";
        if(f.writeString("NPFS") != 0 || f.writeInteger(-42) != 0 || f.writeFloat(1.5) != 0) throw "write failed";
        if(f.getFileSize() != 13) throw "buffered size";
        if(f.setStringCodePage(65001) != 0) throw "codepage";
        local previous = SQFile("previous");
        if(previous.open(root + "/enc.npf", 0, 0) != 0 || previous.readString(0) != "previous") throw "old save changed before close";
        previous.close();
        f.close();
        if(f.open(root + "/enc.npf", 0, 1) != 0) throw "read open failed";
        if(f.getFileSize() != 13 || f.readString(0) != "NPFS" || f.readInteger() != -42 || f.readFloat() != 1.5) throw "roundtrip failed";
        f.close();
        // Dropped without close(): Delete() in game code relies on GC flush.
        local g = SQFile("leak");
        if(g.open(root + "/dropped.npf", 1, 1) != 0 || g.writeString("NPFS") != 0) throw "leak write failed";
        g = null; collectgarbage();
        local h = SQFile("r");
        if(h.open(root + "/dropped.npf", 0, 1) != 0 || h.readString(0) != "NPFS") throw "destructor flush failed";
        h.close();
        """
        XCTAssertEqual(try ScriptSession(script: NutScript(Data(source.utf8)), saveRoot: root).step(), .finished)
        for name in ["enc.npf", "dropped.npf"] {
            let raw = try Data(contentsOf: root.appendingPathComponent(name))
            XCTAssertEqual(raw.prefix(5), Data("MWCF\0".utf8), "\(name) must be MWCF-encoded like Windows")
        }
        XCTAssertFalse(try FileManager.default.contentsOfDirectory(atPath: root.path).contains { $0.hasPrefix(".totono-") })
    }
    func testFailedSnapshotDoesNotReplaceExistingFrames() throws {
        let root = FileManager.default.temporaryDirectory.appendingPathComponent(UUID().uuidString)
        try FileManager.default.createDirectory(at: root, withIntermediateDirectories: true)
        defer { try? FileManager.default.removeItem(at: root) }
        let original = Data("previous save".utf8)
        try original.write(to: root.appendingPathComponent("frames.npf"))
        // A snapshot that names a file which is not open for writing fails; the pending write must be dropped.
        let source = """
        local root = GetSavePathRoot(), f = SQFile("frames");
        if (f.open(root + "/frames.npf", 1, 1) != 0 || f.writeInteger(42) != 0) throw "write failed";
        local caught = false;
        try { SerializeRootTable("other", function(a) {}, function(a) {}); } catch(e) { caught = true; }
        if (!caught) throw "snapshot of an unopened file succeeded";
        f.close();
        local g = SQFile("new");
        if (g.open(root + "/new.npf", 1, 1) != 0 || g.writeInteger(7) != 0) throw "second write failed";
        caught = false;
        try { SerializeRootTable("other", function(a) {}, function(a) {}); } catch(e) { caught = true; }
        if (!caught) throw "second snapshot succeeded";
        g = null; collectgarbage();
        """
        let session = try ScriptSession(script: NutScript(Data(source.utf8)), saveRoot: root)
        XCTAssertEqual(try session.step(), .finished)
        XCTAssertTrue(session.saveError.contains("not open with the expected mode"), session.saveError)
        XCTAssertEqual(try Data(contentsOf: root.appendingPathComponent("frames.npf")), original)
        XCTAssertFalse(FileManager.default.fileExists(atPath: root.appendingPathComponent("new.npf").path))
    }
    // The game's LoadVMState only resumes on 0 (SerializeRootTable's success value too); any other value shows the load-failed dialog.
    func testSnapshotRoundtripReturnsZeroAndRestoresState() throws {
        let save = FileManager.default.temporaryDirectory.appendingPathComponent(UUID().uuidString)
        try FileManager.default.createDirectory(at: save, withIntermediateDirectories: true)
        defer { try? FileManager.default.removeItem(at: save) }
        let writer = """
        class Box { value = 0; }
        ::saved <- Box(); ::saved.value = 42; ::note <- "kept";
        local f = SQFile("frames"), path = GetSavePathRoot() + "/frames.npf";
        if(f.open(path, 1, 1) != 0) throw "open write";
        if(SerializeRootTable("frames", function(o) : (f) { f.writeString("Box"); }, function(o) : (f) { f.writeInteger(o.value); }) != 0) throw "save must return 0";
        f.close();
        """
        XCTAssertEqual(try ScriptSession(script: NutScript(Data(writer.utf8)), saveRoot: save).step(), .finished)
        let reader = """
        class Box { value = 0; }
        local f = SQFile("frames"), path = GetSavePathRoot() + "/frames.npf";
        if(f.open(path, 0, 1) != 0) throw "open read";
        local result = DeserializeRootTable("frames", function() : (f) { if(f.readString(0) != "Box") throw "class"; return Box(); }, function(o) : (f) { o.value = f.readInteger(); }, function(o) {});
        if(result != 0) throw "load must return 0, got " + result;
        if(::saved.value != 42 || ::note != "kept") throw "state";
        f.close();
        """
        XCTAssertEqual(try ScriptSession(script: NutScript(Data(reader.utf8)), saveRoot: save).step(), .finished)
    }
    // recreateNative hands back the live CNutFile (the open load file). Its saved fields describe the save-time
    // handle (closed), so loading must not overwrite the live handle the reset callbacks read from.
    func testSnapshotLoadKeepsLiveNutFileHandle() throws {
        let save = FileManager.default.temporaryDirectory.appendingPathComponent(UUID().uuidString)
        try FileManager.default.createDirectory(at: save, withIntermediateDirectories: true)
        defer { try? FileManager.default.removeItem(at: save) }
        let writer = """
        class CNutFile { m_File = null; }
        ::nutfile <- CNutFile();
        local f = SQFile("frames"), path = GetSavePathRoot() + "/frames.npf";
        if(f.open(path, 1, 1) != 0) throw "open write";
        if(SerializeRootTable("frames", function(o) {}, function(o) {}) != 0) throw "save";
        f.close();
        """
        XCTAssertEqual(try ScriptSession(script: NutScript(Data(writer.utf8)), saveRoot: save).step(), .finished)
        let reader = """
        class CNutFile { m_File = null; }
        ::live <- CNutFile(); ::live.m_File = "open handle";
        local f = SQFile("frames"), path = GetSavePathRoot() + "/frames.npf";
        if(f.open(path, 0, 1) != 0) throw "open read";
        if(DeserializeRootTable("frames", function() { return CNutFile(); }, function(o) {}, function(o) {}) != 0) throw "load";
        if(::live.m_File != "open handle") throw "live handle overwritten by the snapshot: " + ::live.m_File;
        f.close();
        """
        XCTAssertEqual(try ScriptSession(script: NutScript(Data(reader.utf8)), saveRoot: save).step(), .finished)
    }
    func testFramesSummaryDistinguishesSnapshotPresence() throws {
        var prefixOnly = Data("Version\0".utf8)
        prefixOnly.append(contentsOf: [0x02, 0x00, 0x00, 0x00])
        prefixOnly.append(Data("backlog\0".utf8))
        let noSnap = try framesSummary(prefixOnly)
        XCTAssertEqual(noSnap["HAS_SNAPSHOT"], "0")
        XCTAssertEqual(noSnap["DECODED"], String(prefixOnly.count))
        XCTAssertEqual(noSnap["PREFIX"], String(prefixOnly.count))
        XCTAssertEqual(noSnap["SNAPSHOT"], "0")
        var withSnap = prefixOnly
        withSnap.append(Data("ROOT\0".utf8))
        withSnap.append(Data(count: 13))
        let snap = try framesSummary(withSnap)
        XCTAssertEqual(snap["HAS_SNAPSHOT"], "1")
        XCTAssertEqual(snap["DECODED"], String(withSnap.count))
        XCTAssertEqual(snap["PREFIX"], String(prefixOnly.count))
        XCTAssertEqual(snap["SNAPSHOT"], String(withSnap.count - prefixOnly.count))
    }
    func testWriteSaveDataValidateLocksStateGrammar() throws {
        func le(_ v: UInt32) -> Data {
            Data([UInt8(v & 0xFF), UInt8((v >> 8) & 0xFF), UInt8((v >> 16) & 0xFF), UInt8((v >> 24) & 0xFF)])
        }
        var valid = le(3)
        valid.append(le(0)); valid.append(le(7)); valid.append(le(0)); valid.append(le(42))
        valid.append(le(2)); valid.append(Data("name\0".utf8)); valid.append(le(2)); valid.append(Data("miyuki\0".utf8))
        valid.append(le(0)); valid.append(le(9)); valid.append(le(4)); valid.append(le(2))
        valid.append(le(0)); valid.append(le(1)); valid.append(le(8))
        XCTAssertEqual(try writeSaveDataValidate(valid)["ENTRIES"], "3")
        var badKey = le(1); badKey.append(le(1))
        XCTAssertThrowsError(try writeSaveDataValidate(badKey))
        XCTAssertThrowsError(try writeSaveDataValidate(valid.dropLast()))
        XCTAssertThrowsError(try writeSaveDataValidate(valid + Data([0x00])))
        XCTAssertThrowsError(try writeSaveDataValidate(Data()))
    }
    func testSnapshotSummaryAcceptsMinimalHeader() throws {
        var header = Data("ROOT\0".utf8)
        header.append(contentsOf: [0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00])
        header.append(Data("INSC\0".utf8))
        let summary = try snapshotSummary(header)
        XCTAssertEqual(summary["ROOT_B"], "0")
        XCTAssertEqual(summary["CLEAN"], String(header.count))
        XCTAssertEqual(summary["WALKED_INSI"], "0")
    }
    func testSnapshotSummaryWalksReferenceTable() throws {
        func le(_ v: UInt32) -> Data {
            Data([UInt8(v & 0xFF), UInt8((v >> 8) & 0xFF), UInt8((v >> 16) & 0xFF), UInt8((v >> 24) & 0xFF)])
        }
        var snapshot = Data("ROOT\0".utf8) + Data(count: 8) + Data("INSC\0".utf8)
        snapshot.append(Data("STRI\0".utf8)); snapshot.append(le(1)); snapshot.append(le(1)); snapshot.append(UInt8(ascii: "x"))
        snapshot.append(Data("REFT\0".utf8)); snapshot.append(le(0x08000010)); snapshot.append(le(0x08002000))
        let summary = try snapshotSummary(snapshot)
        XCTAssertEqual(summary["CLEAN"], String(snapshot.count))
        XCTAssertEqual(summary["WALKED_REFT"], "1")
        let bad = snapshot.dropLast(8) + le(0x08000040) + le(0x08002000)
        XCTAssertTrue((try snapshotSummary(Data(bad))["NOTE"] ?? "").contains("Invalid REFT string type"))
    }
    func testSnapshotSummaryWalksFunctionBody() throws {
        func le(_ v: UInt32) -> Data {
            Data([UInt8(v & 0xFF), UInt8((v >> 8) & 0xFF), UInt8((v >> 16) & 0xFF), UInt8((v >> 24) & 0xFF)])
        }
        var snapshot = Data("ROOT\0".utf8) + Data(count: 8) + Data("INSC\0".utf8)
        snapshot.append(Data("FNCI\0".utf8)); snapshot.append(le(0)); snapshot.append(Data(count: 32)); snapshot.append(le(0x08002000))
        snapshot.append(Data("REFT\0".utf8)); snapshot.append(le(0x08002000))
        snapshot.append(Data("FUNC\0".utf8)); snapshot.append(le(0))
        snapshot.append(le(0)); snapshot.append(le(0x01000001))
        snapshot.append(le(0)); snapshot.append(le(0x01000001))
        snapshot.append(le(0)); snapshot.append(Data(count: 32 + 12))
        snapshot.append(le(0x0a008000))
        snapshot.append(Data("INST\0".utf8)); snapshot.append(le(0)); snapshot.append(le(1))
        snapshot.append(le(1)); snapshot.append(UInt8(ascii: "x"))
        snapshot.append(le(0)); snapshot.append(le(0x05000002)); snapshot.append(le(42))
        snapshot.append(le(0x08000100))
        snapshot.append(Data("CLOS\0".utf8)); snapshot.append(le(0))
        snapshot.append(le(0)); snapshot.append(le(0x01000001)); snapshot.append(le(0)); snapshot.append(le(0))
        snapshot.append(le(0x08000040))
        snapshot.append(Data("ARRY\0".utf8)); snapshot.append(le(0)); snapshot.append(le(1))
        snapshot.append(le(0)); snapshot.append(le(0x01000008)); snapshot.append(le(1))
        snapshot.append(le(0x0a000020))
        snapshot.append(Data("TABL\0".utf8)); snapshot.append(le(0)); snapshot.append(le(1))
        snapshot.append(le(0)); snapshot.append(le(0x05000002)); snapshot.append(le(7))
        snapshot.append(le(0)); snapshot.append(le(0x01000001))
        snapshot.append(le(0)); snapshot.append(le(0x01000001))
        let summary = try snapshotSummary(snapshot)
        XCTAssertEqual(summary["CLEAN"], String(snapshot.count))
        XCTAssertEqual(summary["WALKED_FUNC"], "1")
        XCTAssertEqual(summary["WALKED_INST"], "1")
        XCTAssertEqual(summary["WALKED_CLOS"], "1")
        XCTAssertEqual(summary["WALKED_ARRY"], "1")
    }
    func testSnapshotSummaryWalksSaveTail() throws {
        func le(_ v: UInt32) -> Data {
            Data([UInt8(v & 0xFF), UInt8((v >> 8) & 0xFF), UInt8((v >> 16) & 0xFF), UInt8((v >> 24) & 0xFF)])
        }
        var snapshot = Data("ROOT\0".utf8) + Data(count: 8) + Data("INSC\0".utf8)
        let stringAt = snapshot.count
        snapshot.append(Data("STRI\0".utf8)); snapshot.append(le(0)); snapshot.append(le(1)); snapshot.append(UInt8(ascii: "x"))
        snapshot.replaceSubrange(stringAt + 5..<stringAt + 9, with: le(UInt32(snapshot.count)))
        snapshot.append(Data("INSR\0".utf8)); snapshot.append(le(0))
        let stateAt = snapshot.count
        snapshot.append(Data("INRE\0".utf8)); snapshot.append(le(UInt32(stateAt + 9))); snapshot.append(le(12))
        let finalAt = snapshot.count
        snapshot.append(Data("INRE\0".utf8)); snapshot.append(le(UInt32(finalAt + 9)))
        let summary = try snapshotSummary(snapshot)
        XCTAssertEqual(summary["CLEAN"], String(snapshot.count))
        XCTAssertEqual(summary["WALKED_INRE"], "2")
        snapshot.replaceSubrange(finalAt + 5..<finalAt + 9, with: le(0))
        XCTAssertTrue((try snapshotSummary(snapshot)["NOTE"] ?? "").contains("Invalid final INRE sentinel"))
    }
    func testSnapshotRejectsBrokenNativeLink() throws {
        func le(_ v: UInt32) -> Data {
            Data([UInt8(v & 0xFF), UInt8((v >> 8) & 0xFF), UInt8((v >> 16) & 0xFF), UInt8((v >> 24) & 0xFF)])
        }
        var snapshot = Data("ROOT\0".utf8) + Data(count: 8) + Data("INSC\0".utf8)
        snapshot.append(Data("STRI\0".utf8)); snapshot.append(le(0)); snapshot.append(le(1)); snapshot.append(UInt8(ascii: "x"))
        snapshot.replaceSubrange(23..<27, with: le(UInt32(snapshot.count)))
        snapshot.append(Data("INSI\0".utf8)); snapshot.append(le(0))
        snapshot.append(Data("CNutBase\0CNutText\0text0\0".utf8)); snapshot.append(le(0x0A008000))
        snapshot.append(Data("INSR\0".utf8)); snapshot.append(le(0))
        let record = snapshot.count
        snapshot.append(Data("INRE\0".utf8)); snapshot.append(le(UInt32(record + 25)))
        snapshot.append(le(0)) // empty script table
        let native = snapshot.count
        snapshot.append(le(UInt32(native + 12))); snapshot.append(le(UInt32(native + 4))); snapshot.append(le(0))
        snapshot.append(le(42))
        snapshot.append(Data("INRE\0".utf8)); snapshot.append(le(UInt32(snapshot.count + 4)))
        XCTAssertEqual(try snapshotSummary(snapshot)["NATIVE_BODIES"], "1")
        snapshot.replaceSubrange(native..<native + 4, with: le(0))
        XCTAssertTrue((try snapshotSummary(snapshot)["NOTE"] ?? "").contains("Invalid INRE native header"))
    }
    func testSnapshotSummaryRejectsCorruptFraming() throws {
        func throwsContaining(_ data: Data, _ fragment: String, file: StaticString = #file, line: UInt = #line) {
            do {
                _ = try snapshotSummary(data)
            } catch {
                XCTAssertTrue(String(describing: error).contains(fragment), "\(error)", file: file, line: line)
                return
            }
            XCTFail("corrupt snapshot accepted", file: file, line: line)
        }
        func le(_ v: UInt32) -> Data {
            Data([UInt8(v & 0xFF), UInt8((v >> 8) & 0xFF), UInt8((v >> 16) & 0xFF), UInt8((v >> 24) & 0xFF)])
        }
        throwsContaining(Data("NOPE\0".utf8), "does not start with ROOT")
        throwsContaining(Data("ROOT\0".utf8) + Data([0x01, 0x02]), "Truncated ROOT header")
        var dup = Data("ROOT\0".utf8) + Data(count: 8) + Data("INSC\0".utf8) + Data("ROOT\0".utf8)
        throwsContaining(dup, "Duplicate ROOT")
        var badOt = Data("ROOT\0".utf8) + Data(count: 8) + Data("INSC\0".utf8)
        badOt.append(Data("INSI\0".utf8)); badOt.append(le(1)); badOt.append(Data("CFont\0".utf8)); badOt.append(le(0x12345678))
        throwsContaining(badOt, "INSI not followed by OT node")
        var cut = Data("ROOT\0".utf8) + Data(count: 8) + Data("INSC\0".utf8)
        cut.append(Data("STRI\0".utf8)); cut.append(le(7))
        let frontier = try snapshotSummary(cut)
        XCTAssertEqual(frontier["WALKED_STRI"], "1")
        XCTAssertTrue((frontier["NOTE"] ?? "").contains("Truncated STRI"), "\(frontier)")
    }
    func testWindowsSnapshotStructure() throws {
        guard let directory = ProcessInfo.processInfo.environment["TOTONO_WINDOWS_SAVES"] else {
            throw XCTSkip("Set TOTONO_WINDOWS_SAVES to the directory containing 0001 and 0070")
        }
        // Golden structure verified against totono_en.exe's tag table and
        // both saves (see docs/SNAPSHOT.md). THRD interiors and CNutBase
        // native bodies remain opaque, though their boundaries are checked.
        let expected: [String: [String: String]] = [
            "0001": ["ROOT_A": "27475", "ROOT_B": "1031", "STRI": "9739", "TABI": "4208",
                     "TABL": "4208", "ARRY": "2340", "NTCI": "1815", "CLSI": "160",
                     "INST": "1031", "WEKI": "327", "FUNC": "3962", "FNCI": "3962",
                     "CLOS": "3893", "CLOI": "3893", "THRD": "15", "THRI": "15",
                     "INSI": "1031", "INRE": "1031", "INSR": "1", "REFT": "1"],
            "0070": ["ROOT_A": "25399", "ROOT_B": "341", "STRI": "9175", "TABI": "1458",
                     "TABL": "1458", "ARRY": "4662", "NTCI": "1807", "CLSI": "160",
                     "INST": "341", "WEKI": "92", "FUNC": "3897", "FNCI": "3897",
                     "CLOS": "3783", "CLOI": "3783", "THRD": "9", "THRI": "9",
                     "INSI": "341", "INRE": "341", "INSR": "1", "REFT": "1"],
        ]
        let tails: [String: [String: String]] = [
            // INRE tail census by section length: 13-byte compact (empty
            // state + order), longer stateful, 9-byte terminator at EOF.
            "0001": ["INRE": "1031", "COMPACT": "703", "STATEFUL": "327", "TERM": "1"],
            "0070": ["INRE": "341", "COMPACT": "248", "STATEFUL": "92", "TERM": "1"],
        ]
        // The structural walk must reach EOF in both Windows saves.
        let walks: [String: [String: String]] = [
            "0001": ["CLEAN": "16010726", "WALKED_STRI": "9735", "WALKED_FNS": "3952", "WALKED_FUNC": "3952", "WALKED_INST": "1031", "WALKED_INSI": "1031", "WALKED_INRE": "1031", "WALKED_REFT": "1", "NATIVE_BODIES": "215", "NATIVE_BYTES": "4771660"],
            "0070": ["CLEAN": "9638946", "WALKED_STRI": "9172", "WALKED_FNS": "3887", "WALKED_FUNC": "3887", "WALKED_INST": "341", "WALKED_INSI": "341", "WALKED_INRE": "341", "WALKED_REFT": "1", "NATIVE_BODIES": "33", "NATIVE_BYTES": "2371272"],
        ]
        for (slot, sizes) in ["0001": 16220787, "0070": 10402108] {
            let raw = try Data(contentsOf: URL(fileURLWithPath: directory).appendingPathComponent(slot).appendingPathComponent("frames.npf"))
            let decoded = try mwcfDecode(raw)
            XCTAssertEqual(decoded.count, sizes, "\(slot) decoded size")
            guard let range = decoded.range(of: Data("ROOT\0".utf8)) else {
                XCTFail("\(slot) snapshot missing ROOT"); continue
            }
            let snapshot = decoded[range.lowerBound...]
            let summary = try snapshotSummary(Data(snapshot))
            for (key, value) in expected[slot]! {
                XCTAssertEqual(summary[key], value, "\(slot) \(key)")
            }
            XCTAssertEqual(summary["INSI"], summary["ROOT_B"], "\(slot) instance records match header")
            XCTAssertEqual(summary["INRE"], summary["ROOT_B"], "\(slot) state records match header")
            for (key, value) in walks[slot]! {
                XCTAssertEqual(summary[key], value, "\(slot) walk \(key)")
            }
            let tail = try snapshotTailSummary(Data(snapshot))
            for (key, value) in tails[slot]! {
                XCTAssertEqual(tail[key], value, "\(slot) tail \(key)")
            }
            XCTAssertEqual(Int(tail["COMPACT"]!)! + Int(tail["STATEFUL"]!)! + Int(tail["TERM"]!)!,
                           Int(tail["INRE"]!)!, "\(slot) tail census adds up")
        }
    }
}
