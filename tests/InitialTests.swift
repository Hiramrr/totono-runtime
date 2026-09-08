import XCTest
@testable import Core
final class InitialTests: XCTestCase {
    func testPaths() throws { XCTAssertEqual(try GamePath.normalize("Media\\Script\\MAIN.nut"), "media/script/main.nut") }
    func testTraversal() { for path in ["../x", "/x", "C:\\x", "a/../b", "a//b"] { XCTAssertThrowsError(try GamePath.normalize(path)) } }
    func testSquirrelSourceVariablesAndBranches() throws {
        try NutScript(Data("""
        local n = 4;
        if (n * 2 != 8) { throw "bad arithmetic"; }
        local t = { x = 3 };
        if (t.x != 3) { throw "bad table"; }
        """.utf8)).probe(execute: true)
    }
    func testUnknownBindingFails() throws {
        XCTAssertThrowsError(try NutScript(Data("MissingMwareAPI(42);".utf8)).probe(execute: true)) { XCTAssertTrue(String(describing: $0).contains("MissingMwareAPI")) }
    }
}
