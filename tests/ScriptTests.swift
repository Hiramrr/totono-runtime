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
        XCTAssertTrue(try NutScript(nutFixture(opcode: 0x3d)).disassembly().contains("UNKNOWN_0x3D"))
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
        let script = try NutScript(nutFixture(opcode: 0x3d))
        XCTAssertEqual(script.opcodes["UNKNOWN_0x3D"], 1)
        XCTAssertThrowsError(try script.probe(execute: true)) {
            let message = String(describing: $0)
            for field in ["Unsupported opcode", "synthetic.nut", "Line: 1", "Offset:", "Arguments:", "0x3D"] { XCTAssertTrue(message.contains(field), message) }
        }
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
