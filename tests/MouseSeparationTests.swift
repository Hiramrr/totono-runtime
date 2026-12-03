import XCTest
@testable import Core

final class MouseSeparationTests: XCTestCase {
    func testMouseButtonsDoNotPolluteKeyboard() throws {
        let session = try ScriptSession(script: NutScript(Data("""
        local app=SQApp("App");
        if(app.getKeyState(1)!=0 || app.getMouseButtonStateL()!=0 || app.getMouseButtonStateR()!=0) throw "initial";
        suspend();
        if(app.getMouseButtonStateL()!=2) throw "left down";
        if(app.getKeyState(1)!=0 || app.getKeyState(2)!=0) throw "key polluted by mouse";
        suspend();
        if(app.getMouseButtonStateL()!=3) throw "left hold";
        if(app.getKeyState(1)!=1) throw "esc down";
        if(app.getMouseButtonStateR()!=2) throw "right down";
        suspend();
        if(app.getMouseButtonStateL()!=1) throw "left up";
        """.utf8)))
        XCTAssertEqual(try session.step(), .suspended)
        session.key(251, down: true)
        XCTAssertEqual(try session.step(), .suspended)
        session.key(1, down: true)
        session.key(252, down: true)
        XCTAssertEqual(try session.step(), .suspended)
        session.key(251, down: false)
        XCTAssertEqual(try session.step(), .finished)
    }
    func testWheelShowsOneNotchPerFrame() throws {
        let session = try ScriptSession(script: NutScript(Data("""
        local app=SQApp("App");
        if(app.getMouseWheelState()!=4) throw "static";
        suspend();
        if(app.getMouseWheelState()!=6) throw "up 1";
        suspend();
        if(app.getMouseWheelState()!=6) throw "up 2";
        suspend();
        if(app.getMouseWheelState()!=4) throw "spent";
        suspend();
        if(app.getMouseWheelState()!=5) throw "down";
        """.utf8)))
        XCTAssertEqual(try session.step(), .suspended)
        session.wheel(2)
        XCTAssertEqual(try session.step(), .suspended)
        XCTAssertEqual(try session.step(), .suspended)
        XCTAssertEqual(try session.step(), .suspended)
        session.wheel(-1)
        XCTAssertEqual(try session.step(), .finished)
    }
}
