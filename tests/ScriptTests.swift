import XCTest
@testable import Core

func nutFixture(opcode: UInt8 = 0x13) -> Data {
    var closure = Data([0xfa, 0xfa])
    func tag() { closure.appendLE(UInt32(0x50415254)) }
    func string(_ s: String) {
        closure.appendLE(UInt32(0x08000010)); closure.appendLE(UInt32(s.utf8.count)); closure.append(contentsOf: s.utf8)
    }
    closure.appendLE(UInt32(0x53514952)); closure.appendLE(UInt32(1))
    tag(); string("synthetic.nut"); string("main")
    tag(); for n: UInt32 in [0, 1, 0, 0, 1, 0, 1, 0] { closure.appendLE(n) }
    tag(); tag(); string("this"); tag(); tag(); tag()
    closure.appendLE(UInt32(1)); closure.appendLE(UInt32(0))
    tag(); tag()
    closure.appendLE(Int32(0)); closure.append(contentsOf: [opcode, 0xff, 0, 0])
    tag(); closure.appendLE(UInt32(1)); closure.append(contentsOf: [0, 0]); closure.appendLE(UInt32(0x5441494c))
    var data = Data("SCRP".utf8); data.appendLE(UInt32(16)); data.appendLE(UInt32(closure.count)); data.appendLE(UInt32(16 + closure.count)); data.append(closure)
    data.appendLE(UInt32(0))
    return data
}
final class ScriptTests: XCTestCase {
    func testPlatformStateSurvivesSuspension() throws {
        let root = FileManager.default.temporaryDirectory.appendingPathComponent(UUID().uuidString)
        let source = """
        local app = SQApp("App"), start = app.getMilliTime();
        if (typeof start != "integer" || start < 0) throw "invalid clock";
        local root = GetSavePathRoot();
        if (root.len() == 0) throw "empty save root";
        if (app.getProductName() != "You and Me and Her: A Love Story") throw "wrong edition";
        if (app.setWindowTitle("Título de prueba") != 0) throw "title failed";
        suspend();
        if (app.getMilliTime() <= start) throw "clock did not advance";
        if (GetSavePathRoot() != root) throw "save root changed";
        app.setWindowTitle("Segundo título");
        """
        let session = try ScriptSession(script: NutScript(Data(source.utf8)), saveRoot: root)
        XCTAssertEqual(try session.step(), .suspended)
        XCTAssertEqual(session.windowTitle, "Título de prueba")
        Thread.sleep(forTimeInterval: 0.01)
        XCTAssertEqual(try session.step(), .finished)
        XCTAssertEqual(session.windowTitle, "Segundo título")
        XCTAssertFalse(FileManager.default.fileExists(atPath: root.path))
        XCTAssertThrowsError(try ScriptSession(script: NutScript(Data("GetSavePathRoot();".utf8)), saveRoot: URL(string: "https://example.com/save")!))
    }
    func testProcessFlagsAndActionPowerAreIndependent() throws {
        try NutScript(Data("""
        local a = SQProcess("first"), b = SQProcess("second");
        a.setLock(1); a.setDisused(1);
        if (!a._locked || !a._disused || b._locked || b._disused) throw "process state shared";
        a.setLock(0); a.setDisused(0);
        if (a._locked || a._disused) throw "process flags stuck";
        local action = SQAction1D("power"); action.setAction(0, 3, 0, 0); action.setPower(0.5);
        if (action.getNow() != 1.5 || action.getNowNoPower() != 3 || action.getPower() != 0.5) throw "wrong power";
        """.utf8)).probe(execute: true)
        for statement in ["SQProcess(null)", "SQProcess(\"\")", "SQProcess(\"p\").setLock(2)", "SQProcess(\"p\").setDisused(true)", "SQAction1D(\"a\").setPower(0.0 / 0.0)", "SQApp(\"App\").getMilliTime(1)", "SQApp(\"App\").setWindowTitle(null)"] {
            XCTAssertThrowsError(try NutScript(Data((statement + ";").utf8)).probe(execute: true), statement)
        }
    }
    func testPersistentSessionResumesLocalsAndClosures() throws {
        let session = try ScriptSession(script: NutScript(Data("""
        local count = 7;
        function add(x) { return x + 2; }
        suspend();
        count = add(count);
        if (count != 9) throw "state lost";
        suspend();
        if (count != 9) throw "second resume lost state";
        """.utf8)))
        XCTAssertEqual(try session.step(), .suspended)
        XCTAssertEqual(try session.step(), .suspended)
        XCTAssertEqual(try session.step(), .finished)
        XCTAssertEqual(try session.step(), .finished)
    }
    func testSessionFailureIsTerminalAndSessionsAreIsolated() throws {
        let first = try ScriptSession(script: NutScript(Data("Shared <- 12; suspend(); throw \"terminal error\";".utf8)))
        XCTAssertEqual(try first.step(), .suspended)
        let second = try ScriptSession(script: NutScript(Data("if (\"Shared\" in getroottable()) throw \"shared root\";".utf8)))
        XCTAssertEqual(try second.step(), .finished)
        for _ in 0..<2 {
            XCTAssertThrowsError(try first.step()) { XCTAssertTrue(String(describing: $0).contains("terminal error")) }
        }
    }
    func testChildThreadErrorRetainsItsLocation() throws {
        let script = try NutScript(Data("function child() { throw \"child failure\"; } newthread(child).call();".utf8))
        XCTAssertThrowsError(try script.probe(execute: true)) {
            let error = String(describing: $0)
            XCTAssertTrue(error.contains("child failure"), error)
            XCTAssertTrue(error.contains("Function: child"), error)
        }
    }
    func testSoundGroupsDeduplicateAndBelongToApp() throws {
        try NutScript(Data("""
        local app = SQApp("App");
        for (local i = 0; i < 128; i++) app.defineSoundGroup("group" + i);
        app.defineSoundGroup("group0");
        local rejected = false;
        try { app.defineSoundGroup("overflow"); } catch (e) { rejected = e == "Sound group limit reached"; }
        if (!rejected) throw "missing sound group bound";
        SQApp("App").defineSoundGroup("independent");
        """.utf8)).probe(execute: true)
        for argument in ["null", "12", "\"\"", "\"a\\x00\\x62\""] {
            XCTAssertThrowsError(try NutScript(Data(("SQApp(\"App\").defineSoundGroup(" + argument + ");").utf8)).probe(execute: true), argument)
        }
    }
    func testSuspendedProbeDoesNotReportCompletion() throws {
        XCTAssertThrowsError(try NutScript(Data("suspend(); throw \"must not resume\";".utf8)).probe(execute: true)) {
            XCTAssertTrue(String(describing: $0).contains("Script suspended"))
        }
    }
    func testImmediateActionsAndIndependentSceneState() throws {
        try NutScript(Data("""
        local action = SQAction1D("test");
        action.setAction(2.0, 7.0, 0, 0);
        if (action.getNow() != 7.0 || action.getNowNoPower() != 7.0) throw "wrong destination";
        if (action.isActive() || action.getTimer() != 0 || action.getActionTime() != 0) throw "instant action remains active";
        action.setTimer(0);
        action.setTimeScale(0.5);
        action.setAction(7.0, -2.0, 0, 0);
        if (action.getNow() != -2.0) throw "replacement failed";
        try { action.setAction(-2.0, 99.0, 10, 0); } catch (e) {}
        if (action.getNow() != -2.0) throw "rejected action changed state";
        local other = SQAction1D("other");
        other.setAction(0.0, 1.0, 0, 0);
        if (action.getNow() != -2.0) throw "shared action state";
        local scene = SQScene("Scene"), second = SQScene("Scene");
        scene.setEnable(0); scene.setTimeScale(0.5);
        scene.setEffectTimeScale(0.25); scene.setLightTimeScale(2.0);
        if (scene._enabled || scene._timeScale != 0.5 || scene._effectTimeScale != 0.25 || scene._lightTimeScale != 2.0) throw "scene state lost";
        if (!second._enabled || second._timeScale != 1.0) throw "shared scene state";
        """.utf8)).probe(execute: true)
    }
    func testActionsRejectUnsupportedAndInvalidInputs() throws {
        for statement in [
            "SQScene(12)", "SQScene(\"Other\")", "SQAction1D(\"\")", "SQAction1D(null)",
            "a.getNow()", "a.setAction(0, 1, 1, 0)", "a.setAction(0, 1, -1, 0)",
            "a.setAction(0, 1, 0, 1)", "a.setAction(0, 1, 0.0, 0)",
            "a.setAction(\"0\", 1, 0, 0)", "a.setAction(0, 1.0 / 0.0, 0, 0)",
            "a.setAction(0, 0.0 / 0.0, 0, 0)", "a.setTimer(1)", "a.setTimeScale(-1)",
            "s.setTimeScale(-1)", "s.setEffectTimeScale(null)", "s.setLightTimeScale(\"1\")",
            "s.setEnable(2)", "s.setEnable(true)", "s.setCamera(null)"
        ] {
            XCTAssertThrowsError(try NutScript(Data(("local a = SQAction1D(\"test\"); local s = SQScene(\"Scene\"); " + statement + ";").utf8)).probe(execute: true), statement)
        }
    }
    func testSystemFontsAndUnsupportedProfiles() throws {
        try NutScript(Data("""
        local app = SQApp("App");
        app.loadSystemFont("body", "ＭＳ Ｐゴシック", 26, 400, 10, 0, 0);
        app.loadSystemFont("ruby", "ＭＳ Ｐゴシック", 12, 400, 10, 0, 0);
        app.loadSystemFont("body", "ＭＳ Ｐゴシック", 24, 400, 10, 0, 0);
        """.utf8)).probe(execute: true)
        for statement in [
            "SQApp(42)", "SQApp(\"Other\")", "a.constructor(\"App\")",
            "a.loadSystemFont(\"body\", \"ＭＳ Ｐゴシック\", 0, 400, 10, 0, 0)",
            "a.loadSystemFont(\"body\", \"ＭＳ Ｐゴシック\", 26, 400, 10, 1, 0)",
            "a.loadSystemFont(\"body\", \"Unknown\", 26, 400, 10, 0, 0)",
            "a.loadSystemFont(\"body\")", "a.callTask(null)"
        ] {
            XCTAssertThrowsError(try NutScript(Data(("local a = SQApp(\"App\"); " + statement + ";").utf8)).probe(execute: true), statement)
        }
    }
    func testDisassemblyShowsCallAndUnknownInstruction() throws {
        let output = try NutScript(Data("MissingMwareAPI(42);".utf8)).disassembly()
        for field in ["Function:", "line=1", "offset=", "PREPCALLK", "MissingMwareAPI"] { XCTAssertTrue(output.contains(field), output) }
        XCTAssertTrue(try NutScript(nutFixture(opcode: 0x3e)).disassembly().contains("UNKNOWN_0x3E"))
    }
    func testBothDLOADLiteralIndexesAreValidated() throws {
        let script = try NutScript(Data("local t = { one = \"two\" };".utf8))
        let instruction = try XCTUnwrap(script.functions.flatMap(\.instructions).first { $0.opcode == 4 })
        var first = script.nativeClosure
        first.replaceSubrange(instruction.offset..<instruction.offset + 4, with: [255, 255, 255, 127])
        XCTAssertThrowsError(try NutScript(first, native: true))
        var second = script.nativeClosure; second[instruction.offset + 7] = 255
        XCTAssertThrowsError(try NutScript(second, native: true))
    }
    func test32BitSerializedClosureRunsInARM64VM() throws {
        let script = try NutScript(nutFixture()); XCTAssertEqual(script.trailerBytes, 4)
        XCTAssertEqual(script.functions.count, 1); XCTAssertEqual(script.opcodes["RETURN"], 1)
        try script.probe(execute: true)
    }
    func testEveryTruncatedClosureFailsParsing() throws {
        let bytes = nutFixture()
        for end in 4..<bytes.count - 4 { XCTAssertThrowsError(try NutScript(bytes.prefix(end)), "truncated length \(end)") }
    }
    func testUnknownOpcodeIncludesLocationAndArguments() throws {
        let script = try NutScript(nutFixture(opcode: 0x3e))
        XCTAssertEqual(script.opcodes["UNKNOWN_0x3E"], 1)
        XCTAssertThrowsError(try script.probe(execute: true)) {
            let message = String(describing: $0)
            for field in ["Unsupported opcode", "synthetic.nut", "Line: 1", "Offset:", "Arguments:", "0x3E"] { XCTAssertTrue(message.contains(field), message) }
        }
    }
    func testUnusedUnknownOpcodeLoadsButExecutionFails() throws {
        for call in ["", "risky();"] {
            let compiled = try NutScript(Data(("function risky() { return 7; } " + call).utf8))
            let fn = try XCTUnwrap(compiled.functions.first { $0.name == "risky" })
            var bytes = compiled.nativeClosure
            bytes[try XCTUnwrap(fn.instructions.first).offset + 4] = 0x3e
            let script = try NutScript(bytes, native: true)
            try script.probe()
            if call.isEmpty { try script.probe(execute: true) }
            else {
                XCTAssertThrowsError(try script.probe(execute: true)) {
                    let error = String(describing: $0)
                    for field in ["Unsupported opcode", "0x3E", "Function: risky", "Arguments:", "Offset:"] { XCTAssertTrue(error.contains(field), error) }
                }
            }
        }
    }
    func testMwareToStringOpcodeExecutes() throws {
        let compiled = try NutScript(Data("local x=7, y=x; if(typeof y != \"string\" || y != \"7\") throw \"conversion failed\";".utf8))
        let move = try XCTUnwrap(compiled.functions.flatMap(\.instructions).first { $0.opcode == 0x0a })
        var bytes = compiled.nativeClosure
        bytes[move.offset + 4] = 0x3d
        let script = try NutScript(bytes, native: true)
        XCTAssertEqual(script.opcodes["MWARE_TOSTRING"], 1)
        try script.probe(execute: true)
    }
    func testSourceScanIncludesRealCalls() throws {
        let script = try NutScript(Data("MissingMwareAPI(42);\n".utf8))
        XCTAssertTrue(script.isSource)
        XCTAssertEqual(script.staticCalls["MissingMwareAPI"], 1)
        XCTAssertNotNil(script.opcodes["CALL"])
    }
    func testBadSourceReportsLineAndColumn() {
        XCTAssertThrowsError(try NutScript(Data("local x = ;".utf8))) {
            XCTAssertTrue(String(describing: $0).contains("Column:"))
        }
    }
    func testClosuresGeneratorsAndExceptions() throws {
        try NutScript(Data("""
        function make(x) { return function(y) : (x) { return x + y; }; }
        if (make(4)(5) != 9) { throw "closure failed"; }
        function gen() { yield 7; }
        local g = gen();
        if ((resume g) != 7) { throw "generator failed"; }
        local caught = false;
        try { throw "expected"; } catch (e) { caught = e == "expected"; }
        if (!caught) { throw "exception failed"; }
        """.utf8)).probe(execute: true)
    }
}
