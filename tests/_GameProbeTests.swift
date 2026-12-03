import XCTest
@testable import Core

final class GameProbeTests: XCTestCase {
    func testSnapshotAcrossSessions() throws {
        let save = FileManager.default.temporaryDirectory.appendingPathComponent(UUID().uuidString)
        try FileManager.default.createDirectory(at: save, withIntermediateDirectories: true)
        defer { try? FileManager.default.removeItem(at: save) }
        let writer = """
        class Box { value = 0; }
        ::saved <- Box(); ::saved.value = 42;
        local f = SQFile("frames"), path = GetSavePathRoot() + "/frames.npf";
        if(f.open(path, 1, 1) != 0) throw "open write";
        if(SerializeRootTable("frames", function(o) : (f) { f.writeString("Box"); }, function(o) : (f) { f.writeInteger(o.value); }) != 0) throw "save";
        f.close();
        """
        XCTAssertEqual(try ScriptSession(script: NutScript(Data(writer.utf8)), saveRoot: save).step(), .finished)
        let reader = """
        class Box { value = 0; }
        local f = SQFile("frames"), path = GetSavePathRoot() + "/frames.npf";
        if(f.open(path, 0, 1) != 0) throw "open read";
        if(DeserializeRootTable("frames", function() : (f) { if(f.readString(0) != "Box") throw "class"; return Box(); }, function(o) : (f) { o.value = f.readInteger(); }, function(o) {}) != 0) throw "load";
        if(::saved.value != 42) throw "state";
        f.close();
        """
        XCTAssertEqual(try ScriptSession(script: NutScript(Data(reader.utf8)), saveRoot: save).step(), .finished)
    }
    func testProbe() throws {
        // Needs the user's own game installation next to Package.swift; skipped in clean clones and CI.
        let root = URL(fileURLWithPath: FileManager.default.currentDirectoryPath)
        try XCTSkipUnless(FileManager.default.fileExists(atPath: root.appendingPathComponent("script.npk").path), "Game files not present")
        let game = try GameFiles(root: root, allowTransformedWebP: true)
        let save = FileManager.default.temporaryDirectory.appendingPathComponent(UUID().uuidString)
        try FileManager.default.createDirectory(at: save, withIntermediateDirectories: true)
        defer { try? FileManager.default.removeItem(at: save) }
        let session = try ScriptSession(script: NutScript(game.read("media/script/main.nut")), files: game, saveRoot: save)
        for i in 1...1800 {
            if i % 60 == 0 { session.key(28, down: true) }
            _ = try session.step()
            session.key(28, down: false)
        }
        print("Game probe save error: \(session.saveError)")
        print(session.dump.prefix(300))
        let probe = #"local c = CCommandClass(); c.CreateFile("::SAVEFILE::", GetSavePathRoot() + "/probe.npf", FILE_OPEN_MODE_WRITE, true); SerializeRootTable("::SAVEFILE::", CCommand.InstanceRecreateSaveCallback, CCommand.InstanceResetSaveCallback);"#
        let result = session.evalProbe(probe)
        XCTAssertEqual(result, "ok")
        print("Game probe eval: \(result)")
    }
}
