import XCTest
import ImageIO
@testable import Core

final class HostTests: XCTestCase {
    func testTextUsesLoadedFontAndRendersIntoItsField() throws {
        let source = """
        local app=SQApp("App"), text=SQText("text");
        app.loadSystemFont("body", "ＭＳ Ｐゴシック", 24, 400, 10, 0, 0);
        app.clearFontCache("body");
        text.initialize(0); text.setFont("body"); text.setFontColor(0,1,1,1,0,0);
        text.setField(120,50,0); text.move(4,4,0,0); text.create("Hello"); suspend();
        if(text.getString()!="Hello" || text.getPriority()!=0) throw "text state lost";
        text.setTypingSpeed(2); text.setMinTypingTime(0.1); text.setMaxTypingTime(0.5);
        text.setTypingThreshold(0.2); text.setTypingTimer(0.3);
        if(text.getTypingSpeed()!=2 || text.getMinTypingTime()!=0.1 || text.getMaxTypingTime()!=0.5 || text.getTypingTimer()!=0.3) throw "typing state lost";
        text.clear();
        """
        let session = try ScriptSession(script: NutScript(Data(source.utf8)))
        XCTAssertEqual(try session.step(), .suspended)
        let image = try session.render(width: 128, height: 64)
        let pixels = Array(try XCTUnwrap(image.dataProvider?.data) as Data)
        XCTAssertTrue(stride(from: 0, to: pixels.count, by: 4).contains { pixels[$0] > 0 || pixels[$0 + 1] > 0 || pixels[$0 + 2] > 0 })
        XCTAssertEqual(try session.step(), .finished)
    }
    func testItalicTagsAreNotDrawnAsText() throws {
        func ink(_ string: String) throws -> Int {
            let session = try ScriptSession(script: NutScript(Data("""
            local app=SQApp("App"), text=SQText("text");
            app.loadSystemFont("body", "ＭＳ Ｐゴシック", 24, 400, 10, 0, 0);
            text.initialize(0); text.setFont("body"); text.setFontColor(0,1,1,1,0,0);
            text.setField(300,40,0); text.move(0,0,0,0); text.create("\(string)");
            if (text.getString() != "\(string)") throw "string changed";
            suspend();
            """.utf8)))
            XCTAssertEqual(try session.step(), .suspended)
            let pixels = Array(try XCTUnwrap(try session.render(width: 300, height: 40).dataProvider?.data) as Data)
            return stride(from: 3, to: pixels.count, by: 4).filter { pixels[$0] > 0 }.count
        }
        let plain = try ink("lll"), tagged = try ink("<I>lll</I>")
        XCTAssertGreaterThan(plain, 0)
        XCTAssertTrue((plain * 7 / 10...plain * 13 / 10).contains(tagged), "tags drawn as text: \(tagged) against \(plain)")
    }
    func testTextWritesItselfOutOverTime() throws {
        // Speed 1 is a tenth of a second per character: ten characters take one second.
        let source = """
        local app=SQApp("App"), text=SQText("text");
        app.loadSystemFont("body", "ＭＳ Ｐゴシック", 24, 400, 10, 0, 0);
        text.initialize(0); text.setFont("body"); text.setFontColor(0,1,1,1,0,0);
        text.setField(300,40,0); text.move(0,0,0,0);
        if(text.isTyping()) throw "typing before beginType";
        text.setTypingSpeed(1); text.print("MMMMMMMMMM"); text.beginType(true);
        if(!text.isTyping() || text.getTypingTimer()!=0) throw "typing did not start";
        suspend();
        if(!text.isTyping()) throw "typing ended early";
        suspend();
        if(text.isTyping()) throw "typing did not end";
        text.setMaxTypingTime(0.5); text.print("MMMMMMMMMM"); text.beginType(true);
        suspend();
        if(text.isTyping()) throw "max typing time ignored";
        text.print("MMMMMMMMMM"); text.beginType(true); text.pushAll();
        if(text.isTyping()) throw "pushAll did not finish";
        text.setTypingSpeed(0); text.print("M"); text.beginType(true);
        if(text.isTyping()) throw "speed 0 types";
        """
        let session = try ScriptSession(script: NutScript(Data(source.utf8)))
        func inked(_ image: CGImage) throws -> Int {
            let pixels = Array(try XCTUnwrap(image.dataProvider?.data) as Data)
            return stride(from: 3, to: pixels.count, by: 4).filter { pixels[$0] > 0 }.count
        }
        XCTAssertEqual(try session.step(), .suspended)
        XCTAssertEqual(try inked(session.render(width: 300, height: 40)), 0, "nothing written yet")
        XCTAssertEqual(try session.step(elapsed: 0.5), .suspended)
        let half = try inked(session.render(width: 300, height: 40))
        XCTAssertEqual(try session.step(elapsed: 0.6), .suspended)
        let full = try inked(session.render(width: 300, height: 40))
        XCTAssertGreaterThan(half, 0); XCTAssertTrue((full * 4 / 10...full * 6 / 10).contains(half), "half the line: \(half) of \(full)")
        XCTAssertEqual(try session.step(elapsed: 0.6), .finished)
    }
    func testSoundEffectsAndActionTimersValidate() throws {
        let session = try ScriptSession(script: NutScript(Data("""
        local s = SQSound("fx2");
        s.setEcho(0.5, 0.3, 10, 12, 0); s.setPresetReverb(1);
        s.setVolumeControlFadeTime(100, 0, 200, 0);
        s.setVolume(0.5, 1000, 0); s.setVolumeTimer(500);
        if (s.getVolumeTimer() != 500 || s.getVolume() != 0.75) throw "volume timer";
        s.setPan(0.5, 1000, 0); s.setPanTimer(250);
        if (s.getPanTimer() != 250) throw "pan timer";
        s.setFrequency(1.5, 1000, 0); s.setFrequencyTimer(1000);
        if (s.getFrequencyTimer() != 1000 || s.getFrequency() != 1.5) throw "frequency timer";
        if (s.getAmplitude() != 0 || s.getPulse() != 0) throw "analysis defaults";
        local caught = false;
        try { s.setEcho(0, 0, 0, 0); } catch (e) { caught = true; }
        if (!caught) throw "echo arity accepted";
        caught = false;
        try { s.setEcho(0.0 / 0.0, 0, 0, 0, 0); } catch (e) { caught = true; }
        if (!caught) throw "nan echo accepted";
        caught = false;
        try { s.setPresetReverb("hall"); } catch (e) { caught = true; }
        if (!caught) throw "string reverb accepted";
        caught = false;
        try { s.setVolumeTimer(-1); } catch (e) { caught = true; }
        if (!caught) throw "negative timer accepted";
        """.utf8)))
        XCTAssertEqual(try session.step(), .finished)
    }
    func testSoundSeekValidatesWithoutLoadedStream() throws {
        let session = try ScriptSession(script: NutScript(Data("""
        local s = SQSound("seeker");
        local caught = false;
        try { s.seek(); } catch (e) { caught = true; }
        if (!caught) throw "seek arity accepted";
        caught = false;
        try { s.seek(1.5); } catch (e) { caught = true; }
        if (!caught) throw "float seek accepted";
        caught = false;
        try { s.seek(0); } catch (e) { caught = true; }
        if (!caught) throw "unloaded seek accepted";
        """.utf8)))
        XCTAssertEqual(try session.step(), .finished)
    }
    func testSoundFrequencySlidesPlaybackRate() throws {
        let session = try ScriptSession(script: NutScript(Data("""
        local s = SQSound("pitch");
        s.setFrequency(0.6, 0, 0);
        if (s.getFrequency() != 0.6) throw "rate lost";
        s.setFrequency(1, 1000, 0); suspend();
        if (s.getFrequency() != 0.8) throw "rate slide";
        s.setFrequency(0, 0, 0);
        if (s.getFrequency() != 1) throw "default rate lost";
        // Observed game values go down to 50/1000 = 0.05 (a1171 MusicStart 400/1000 = 0.4);
        // the original engine accepts them, AVAudioPlayer only clamps playback.
        foreach (good in [0.05, 0.1, 0.3, 0.4]) {
            s.setFrequency(good, 0, 0);
            if (s.getFrequency() != good) throw "game rate rejected";
        }
        s.setFrequency(0.4, 0, null);
        if (s.getFrequency() != 0.4) throw "null tempo rejected";
        s.setFrequency(0.4, null, null);
        if (s.getFrequency() != 0.4) throw "null duration rejected";
        s.setFrequency(1, 0, 0);
        // Extreme pitches are kept (the scripts use them); only the playback rate is clamped.
        s.setFrequency(10, 0, 0); if (s.getFrequency() != 10) throw "wide pitch rejected";
        s.setFrequency(1, 0, 0);
        foreach (bad in [[-0.5, 0, 0], [1, -1, 0], [1, 0, 61]]) {
            local caught = false;
            try { s.setFrequency(bad[0], bad[1], bad[2]); } catch (e) { caught = true; }
            if (!caught || s.getFrequency() != 1) throw "invalid rate accepted";
        }
        """.utf8)))
        XCTAssertEqual(try session.step(), .suspended)
        XCTAssertEqual(try session.step(elapsed: 0.5), .finished)
    }
    func testSoundFadeUsesFrameClockAndCanBeReplaced() throws {
        let source = """
        local sound = SQSound("fade"), other = SQSound("other");
        sound.setVolume(0,0,0); sound.setVolume(1,1000,0);
        other.setPan(1,1000,1); other.setFrequency(1,4000,0);
        suspend();
        if (sound.getVolume()!=0.25 || other.getVolume()!=1) throw "fade step or isolation";
        if (other.getPan()!=0.0625 || other.getFrequency()!=1) throw "quadratic pan or normal frequency";
        sound.setTimeScale(0); suspend();
        if (sound.getVolume()!=0.25) throw "frozen fade advanced";
        sound.setTimeScale(2); suspend();
        if (sound.getVolume()!=0.75) throw "scaled fade";
        sound.setVolume(0.25,500,0); suspend();
        if (sound.getVolume()!=0.25) throw "replacement or endpoint";
        sound.setVolume(1,1000,0); sound.setVolume(0.5,0,0); suspend();
        if (sound.getVolume()!=0.5) throw "immediate volume did not cancel fade";
        if (other.getPan()!=1) throw "pan endpoint";
        local rejected = false;
        try { other.setFrequency(-1,0,0); } catch(e) { rejected = true; }
        if (!rejected) throw "unsupported frequency accepted";
        rejected = false;
        try { other.setPan(2,0,0); } catch(e) { rejected = true; }
        if (!rejected || other.getPan()!=1) throw "invalid pan accepted";
        foreach (parameters in [[-1,0,0],[1,-1,0],[1,86400001,0],[1,1000,61]]) {
            local caught = false;
            try { sound.setVolume(parameters[0], parameters[1], parameters[2]); } catch(e) { caught = true; }
            if (!caught || sound.getVolume()!=0.5) throw "invalid fade changed volume";
        }
        """;
        let session = try ScriptSession(script: NutScript(Data(source.utf8)))
        for _ in 0..<5 { XCTAssertEqual(try session.step(elapsed: 0.25), .suspended) }
        XCTAssertEqual(try session.step(elapsed: 0.25), .finished)
    }
    func testDisconnectedGamepadAcceptsMwareButtonFlags() throws {
        let source = """
        local app = SQApp("App");
        if (abs(-7) != 7 || floor(1.9) != 1) throw "Squirrel math library";
        if (app.getMouseWheelState() != 4) throw "idle mouse wheel";
        for (local i=0; i<20; i++) { local n=RandomI(0,2); if (n<0 || n>2) throw "random range"; }
        if (RandomI(5,5) != 5) throw "fixed random range";
        foreach (button in [1,2,4,8,16,32,64,128,256,512,4096,8192,16384,32768,65536,131072]) {
            if (app.getGamepadButtonState(15, button) != 0) throw "disconnected button is pressed";
        }
        foreach (pair in [[-1,4096],[16,4096],[0,0],[0,-1],[0,1024],[0,262144],[0,4096.5],[0.5,4096]]) {
            local caught = false;
            try { app.getGamepadButtonState(pair[0], pair[1]); } catch (e) { caught = true; }
            if (!caught) throw "invalid gamepad input accepted";
        }
        """;
        XCTAssertEqual(try ScriptSession(script: NutScript(Data(source.utf8))).step(), .finished)
    }
    func testSpriteRenderingOrderAndLifetime() throws {
        let source = """
        local back = SQSprite("back"), front = SQSprite("front");
        front.setActionCompatibleMode(1);
        back.createColor(4,4,1,0,0); back.setPriority(0); back.move(0,0,0,0);
        front.createColor(2,2,0,0,1); front.setPriority(1); front.move(1,1,0,0);
        front.getMove(); if(SQMATH_RET_1!=1||SQMATH_RET_2!=1||SQMATH_RET_3!=0) throw "position lost";
        front.getColor(0); if(SQMATH_RET_3!=1||SQMATH_RET_4!=1) throw "color lost";
        front.move(5,7,1000,0); front.scale(3,5,1000,0);
        if(!front.isMoving()||!front.isScaling()) throw "timed actions inactive";
        suspend();
        front.getMove(); if(SQMATH_RET_1!=2||SQMATH_RET_2!=2.5) throw "move interpolation";
        front.getScale(); if(SQMATH_RET_1!=1.5||SQMATH_RET_2!=2) throw "scale interpolation";
        front.setErase(1); suspend(); front=null; back=null;
        """
        let session = try ScriptSession(script: NutScript(Data(source.utf8)))
        XCTAssertEqual(try session.step(), .suspended)
        XCTAssertEqual(session.spriteCount, 2)
        let rendered = try session.render(width: 4, height: 4)
        let pixels = Array(try XCTUnwrap(rendered.dataProvider?.data) as Data)
        let colors = (0..<4).flatMap { y in (0..<4).map { x -> [UInt8] in
            let offset = y * rendered.bytesPerRow + x * 4
            return Array(pixels[offset..<offset+4])
        } }
        XCTAssertEqual(colors[0], [255,0,0,255])
        XCTAssertEqual(colors[5], [0,0,255,255])
        XCTAssertEqual(colors[15], [255,0,0,255])
        XCTAssertEqual(colors.filter { $0 == [0,0,255,255] }.count, 4)
        XCTAssertEqual(colors.filter { $0 == [255,0,0,255] }.count, 12)
        XCTAssertEqual(try session.step(elapsed: 0.25), .suspended)
        let red = Array(try XCTUnwrap(try session.render(width: 4, height: 4).dataProvider?.data) as Data)
        XCTAssertEqual(stride(from: 0, to: red.count, by: 4).filter { red[$0] == 255 }.count, 16)
        XCTAssertEqual(try session.step(), .finished)
        XCTAssertEqual(session.spriteCount, 0)
        XCTAssertThrowsError(try session.render(width: -1, height: 4))
    }
    func testTextFontColorRoundTripsThroughMathResults() throws {
        let session = try ScriptSession(script: NutScript(Data("""
        local text=SQText("color"); text.initialize(0);
        text.getFontColor(1);
        if(SQMATH_RET_1!=1||SQMATH_RET_2!=1||SQMATH_RET_3!=1||SQMATH_RET_4!=1) throw "default color";
        text.setFontColor(2,1,0.5,0.25,0,0); text.fade(0.5,0,0);
        text.getFontColor(2);
        if(SQMATH_RET_1!=1||SQMATH_RET_2!=0.5||SQMATH_RET_3!=0.25||SQMATH_RET_4!=0.5) throw "stored color";
        text.setFontColor(-1,0,1,0,0,0);
        text.getFontColor(0);
        if(SQMATH_RET_1!=0||SQMATH_RET_2!=1||SQMATH_RET_3!=0) throw "fill all start";
        text.getFontColor(5);
        if(SQMATH_RET_1!=0||SQMATH_RET_2!=1||SQMATH_RET_3!=0) throw "fill all end";
        foreach(index in [-1,6]) {
            local caught=false;
            try { text.getFontColor(index); } catch(e) { caught=true; }
            if(!caught) throw "color index accepted";
        }
        """.utf8)))
        XCTAssertEqual(try session.step(), .finished)
    }
    func testTextCharacterRectMeasuresLaidOutLines() throws {
        let session = try ScriptSession(script: NutScript(Data("""
        local app=SQApp("App");
        app.loadSystemFont("body", "ＭＳ Ｐゴシック", 24, 400, 10, 0, 0);
        local text=SQText("rect"); text.initialize(0); text.setFont("body");
        text.setField(200,100,0); text.move(10,20,0,0); text.create("ABC");
        text.getCharacterRect(0);
        if(typeof SQMATH_RET_1!="float" || SQMATH_RET_3<=0 || SQMATH_RET_4<=0) throw "rect shape";
        if(SQMATH_RET_2<10 || SQMATH_RET_2>=120) throw "rect field";
        local y0=SQMATH_RET_2; local x0=SQMATH_RET_1;
        text.getCharacterRect(1);
        if(SQMATH_RET_2!=y0 || SQMATH_RET_1<=x0) throw "same line order";
        text.getCharacterRect(3); text.getCharacterRect(-1);
        if(SQMATH_RET_1!=0 || SQMATH_RET_2!=0 || SQMATH_RET_3!=0 || SQMATH_RET_4!=0) throw "range zeros";
        text.create("A\\nB"); text.getCharacterRect(2);
        if(SQMATH_RET_2<=y0 || SQMATH_RET_4<=0) throw "next line";
        text.clear(); text.getCharacterRect(0);
        if(SQMATH_RET_1!=0 || SQMATH_RET_4!=0) throw "empty zeros";
        """.utf8)))
        XCTAssertEqual(try session.step(), .finished)
    }
    func testTextSizeScaleRotate() throws {
        let session = try ScriptSession(script: NutScript(Data("""
        local app=SQApp("App");
        app.loadSystemFont("body", "ＭＳ Ｐゴシック", 24, 400, 10, 0, 0);
        local text=SQText("probe"); text.initialize(0); text.setFont("body");
        text.setField(200,100,0); text.create("Hi");
        text.getSize(); if(SQMATH_RET_1<=0||SQMATH_RET_2<=0) throw "size not measured";
        text.getScale(); if(SQMATH_RET_1!=1||SQMATH_RET_2!=1) throw "default scale";
        text.getRotate(); if(SQMATH_RET_1!=0||SQMATH_RET_2!=0||SQMATH_RET_3!=0) throw "default rotate";
        text.scale(2,3,0,0); text.rotate(1,2,3,0,0);
        text.getScale(); if(SQMATH_RET_1!=2||SQMATH_RET_2!=3) throw "scale lost";
        text.getRotate(); if(SQMATH_RET_1!=1||SQMATH_RET_2!=2||SQMATH_RET_3!=3) throw "rotate lost";
        if(text.isMoving()||text.isScaling()||text.isRotating()) throw "phantom action";
        text.setCenter(1,2); text.setPivot(3,4); text.setOriginCoord(0,0); text.setBlendMode(1);
        text.move(0,0,0,0); text.move(8,4,1000,0); suspend();
        text.getMove(); if(SQMATH_RET_1!=8||SQMATH_RET_2!=4) throw "timed move endpoint";
        """.utf8)))
        XCTAssertEqual(try session.step(), .suspended)
        XCTAssertEqual(try session.step(elapsed: 1.0), .finished)
    }
    func testFormatCoversObservedGameSpecifiers() throws {
        let session = try ScriptSession(script: NutScript(Data("""
        if(format("『%s』", "hi")!="『hi』") throw "s format";
        if(format("%s/%s", "a", "b")!="a/b") throw "multi s";
        if(format("ENDRoll%02d", 3)!="ENDRoll03") throw "zero pad";
        if(format("%d", 42)!="42" || format("100 %%")!="100 %") throw "int or escape";
        local caught=false;
        try { format("『%s』"); } catch(e) { caught=true; }
        if(!caught) throw "missing arg accepted";
        caught=false;
        try { format("%q", 1); } catch(e) { caught=true; }
        if(!caught) throw "bad spec accepted";
        """.utf8)))
        XCTAssertEqual(try session.step(), .finished)
    }
    func testSystemDateMatchesLocalCalendar() throws {
        let session = try ScriptSession(script: NutScript(Data("""
        local now=date();
        if(typeof now!="table"||now.month<0||now.month>11||now.day<1||now.day>31) throw "date shape";
        if(now.wday<0||now.wday>6||now.hour<0||now.hour>23||now.min<0||now.min>59) throw "date range";
        local fixed=date(0);
        if(fixed.year<1969||fixed.year>1971) throw "epoch year";
        local caught=false;
        try { date(1,2); } catch(e) { caught=true; }
        if(!caught) throw "date arity accepted";
        """.utf8)))
        XCTAssertEqual(try session.step(), .finished)
    }
    func testCountTextLengthCountsCharacters() throws {
        let session = try ScriptSession(script: NutScript(Data("""
        local empty = CountTextLength("");
        if(typeof empty!="table" || empty.text!=0) throw "empty";
        if(CountTextLength("\\r\\nHello.").text!=8) throw "ascii";
        if(CountTextLength("¿Qué?").text!=5) throw "multibyte";
        local caught=false;
        try { CountTextLength(); } catch(e) { caught=true; }
        if(!caught) throw "arity";
        caught=false;
        try { CountTextLength(42); } catch(e) { caught=true; }
        if(!caught) throw "type";
        """.utf8)))
        XCTAssertEqual(try session.step(), .finished)
    }
    func testSpriteFadeTimerRestoresProgress() throws {
        let session = try ScriptSession(script: NutScript(Data("""
        local sprite=SQSprite("fade"); sprite.createColor(1,1,1,1,1);
        sprite.fade(0,1000,0); sprite.setFadeTimer(250);
        if(sprite.getFadeTimer()!=250 || sprite.getFade()!=0.75) throw "timer restore";
        suspend();
        sprite.setFadeTimer(250.5);
        if(sprite.getFadeTimer()!=250) throw "float timer";
        foreach(value in [-1,86400001]) {
            local caught=false;
            try { sprite.setFadeTimer(value); } catch(e) { caught=true; }
            if(!caught || sprite.getFadeTimer()!=250) throw "bounds or state changed";
        }
        sprite.setFadeTimer(1000);
        if(sprite.getFadeTimer()!=1000 || sprite.isFading()) throw "endpoint";
        // Observed game value a3152b:658 Fade(1000,2000) -> 2000/1000 = 2.0; original accepts, host clamps render.
        sprite.fade(2.0,0,0); sprite.fade(2.0,0,null);
        if(sprite.getFade()!=2.0) throw "game fade rejected";
        """.utf8)))
        XCTAssertEqual(try session.step(), .suspended)
        XCTAssertEqual(try session.step(), .finished)
        let axl = try ScriptSession(script: NutScript(Data("""
        local sprite=SQSprite("axl"); sprite.createColor(1,1,1,1,1);
        sprite.fade(0,1000,49); suspend();
        if(sprite.getFade()!=0.75) throw "Axl1d fade easing";
        """.utf8)))
        XCTAssertEqual(try axl.step(), .suspended)
        XCTAssertEqual(try axl.step(elapsed: 0.5), .finished)
    }
    func testSpriteImageDrawsTopDown() throws {
        let root = FileManager.default.temporaryDirectory.appendingPathComponent(UUID().uuidString)
        try FileManager.default.createDirectory(at: root, withIntermediateDirectories: true)
        defer { try? FileManager.default.removeItem(at: root) }
        // 2x2 PNG: white top row, black bottom row. No game content.
        let image = Data(base64Encoded: "iVBORw0KGgoAAAANSUhEUgAAAAIAAAACCAIAAAD91JpzAAAAD0lEQVR4nGP8//8/AxwAACP4Av/40GF2AAAAAElFTkSuQmCC")!
        let entries = [("setting.ini", Data("[Init]\nSCREEN_WIDTH=1024\nSCREEN_HEIGHT=576\n".utf8)), ("media/w.png", image)]
        try npkFixture(entries).write(to: root.appendingPathComponent("test.npk"))
        let session = try ScriptSession(script: NutScript(Data("""
        local sprite=SQSprite("orient"); sprite.create("media/w.png",0,0,-1,-1); sprite.move(0,0,0,0); suspend();
        """.utf8)), files: GameFiles(root: root))
        XCTAssertEqual(try session.step(), .suspended)
        let rendered = try session.render(width: 2, height: 2)
        let pixels = Array(rendered.dataProvider?.data as Data? ?? Data())
        var stride = rendered.bytesPerRow
        XCTAssertEqual(Array(pixels[0..<8]), [255,255,255,255,255,255,255,255])
        XCTAssertEqual(Array(pixels[(stride*(rendered.height-1))..<(stride*(rendered.height-1)+8)]), [0,0,0,255,0,0,0,255])
        let placed = try ScriptSession(script: NutScript(Data("""
        local sprite=SQSprite("placed"); sprite.create("media/w.png",0,0,-1,-1); sprite.move(0,4,0,0); suspend();
        """.utf8)), files: GameFiles(root: root))
        XCTAssertEqual(try placed.step(), .suspended)
        let canvas = try placed.render(width: 2, height: 6)
        let bytes = Array(canvas.dataProvider?.data as Data? ?? Data())
        stride = canvas.bytesPerRow
        for row in [0, 1, 2, 3] {
            XCTAssertEqual(Array(bytes[(stride*row)..<(stride*row+8)]), [0,0,0,0,0,0,0,0], "row \(row)")
        }
        XCTAssertEqual(Array(bytes[(stride*4)..<(stride*4+8)]), [255,255,255,255,255,255,255,255])
        XCTAssertEqual(Array(bytes[(stride*5)..<(stride*5+8)]), [0,0,0,255,0,0,0,255])
    }
    func testScreenCaptureKeepsOrientationAndCropCoordinates() throws {
        let root = FileManager.default.temporaryDirectory.appendingPathComponent(UUID().uuidString)
        try FileManager.default.createDirectory(at: root, withIntermediateDirectories: true)
        defer { try? FileManager.default.removeItem(at: root) }
        try npkFixture([("setting.ini", Data("[Init]\nSCREEN_WIDTH=1024\nSCREEN_HEIGHT=576\n".utf8))]).write(to: root.appendingPathComponent("test.npk"))
        let files = try GameFiles(root: root)
        let session = try ScriptSession(script: NutScript(Data("""
        local top=SQSprite("top"), bottom=SQSprite("bottom"), capture=SQSprite("capture");
        top.createColor(4,2,1,0,0); bottom.createColor(4,2,0,0,1);
        bottom.move(0,2,0,0); capture.setPriority(10); suspend();
        capture.createScreen(0,0,4,4); top.setErase(1); bottom.setErase(1); suspend();
        """.utf8)), files: files)
        XCTAssertEqual(try session.step(), .suspended)
        let original = try session.render(width: 1024, height: 576)
        let originalBytes = Array(try XCTUnwrap(original.dataProvider?.data) as Data)
        XCTAssertEqual(Array(originalBytes[0..<4]), [255,0,0,255])
        XCTAssertEqual(try session.step(), .suspended)
        let captured = try session.render(width: 1024, height: 576)
        XCTAssertEqual(try XCTUnwrap(captured.dataProvider?.data) as Data, Data(originalBytes))

        let cropped = try ScriptSession(script: NutScript(Data("""
        local top=SQSprite("top"), bottom=SQSprite("bottom"), capture=SQSprite("crop");
        top.createColor(4,2,1,0,0); bottom.createColor(4,2,0,0,1); bottom.move(0,2,0,0);
        capture.createScreen(0,2,4,2); top.setErase(1); bottom.setErase(1); suspend();
        """.utf8)), files: files)
        XCTAssertEqual(try cropped.step(), .suspended)
        let image = try cropped.render(width: 4, height: 2)
        let bytes = Array(try XCTUnwrap(image.dataProvider?.data) as Data)
        XCTAssertEqual(Array(bytes[0..<4]), [0,0,255,255])
        XCTAssertEqual(Array(bytes[image.bytesPerRow..<image.bytesPerRow+4]), [0,0,255,255])
    }
    func testSpriteDxl2ScaleAdvancesLinear() throws {
        let session = try ScriptSession(script: NutScript(Data("""
        local zoom=SQSprite("zoom"); zoom.createColor(1,1,1,1,1); zoom.scale(1,1,0,0); zoom.scale(3,5,1000,4);
        local ease=SQSprite("ease"); ease.createColor(1,1,1,1,1); ease.scale(1,1,0,0); ease.scale(5,5,1000,1);
        suspend();
        zoom.getScale(); if(SQMATH_RET_1!=2||SQMATH_RET_2!=3) throw "Dxl2 linear scale failed";
        ease.getScale(); if(SQMATH_RET_1!=2||SQMATH_RET_2!=2) throw "tempo 1 quadratic scale failed";
        local caught=false; try { zoom.scale(1,1,1000,61); } catch(e) { caught=true; }
        if(!caught) throw "unknown scale tempo accepted";
        """.utf8)))
        XCTAssertEqual(try session.step(), .suspended)
        XCTAssertEqual(try session.step(elapsed: 0.5), .finished)
    }
    func testSpriteTransitionValidatesArguments() throws {
        let session = try ScriptSession(script: NutScript(Data("""
        local sprite=SQSprite("wipe"); sprite.createColor(4,4,1,1,1);
        sprite.transition(1.0,0.0,1.0,"cg/data/slide_04_00_1.png",300,0);
        if(!sprite.isTransitioning()) throw "timed transition should be running";
        foreach(bad in [[1.0,0.0,1.0,"",300,0],[1.0,0.0,1.0,"cg/data/slide_04_00_1.png",-1,0],[1.0,0.0,1.0,"cg/data/slide_04_00_1.png",300,61]]) {
            local caught=false;
            try { sprite.transition(bad[0],bad[1],bad[2],bad[3],bad[4],bad[5]); } catch(e) { caught=true; }
            if(!caught) throw "invalid transition accepted";
        }
        """.utf8)))
        XCTAssertEqual(try session.step(), .finished)
    }
    func testSpriteDxl1dMoveAdvances() throws {
        let session = try ScriptSession(script: NutScript(Data("""
        local sprite=SQSprite("ease"); sprite.createColor(1,1,1,1,1); sprite.move(0,0,0,0); sprite.move(8,4,1000,50); suspend();
        sprite.getMove(); if(SQMATH_RET_1!=6||SQMATH_RET_2!=3) throw "Dxl1d easing failed";
        """.utf8)))
        XCTAssertEqual(try session.step(), .suspended)
        XCTAssertEqual(try session.step(elapsed: 0.5), .finished)
        let menu = try ScriptSession(script: NutScript(Data("""
        local sprite=SQSprite("menu"); sprite.createColor(1,1,1,1,1); sprite.move(0,0,0,0); sprite.move(8,4,1000,2); suspend();
        sprite.getMove(); if(SQMATH_RET_1!=6||SQMATH_RET_2!=3) throw "tempo 2 easing failed";
        """.utf8)))
        XCTAssertEqual(try menu.step(), .suspended)
        XCTAssertEqual(try menu.step(elapsed: 0.5), .finished)
        let linear = try ScriptSession(script: NutScript(Data("""
        local sprite=SQSprite("linear"); sprite.createColor(1,1,1,1,1); sprite.move(0,0,0,0); sprite.move(8,4,1000,4); suspend();
        sprite.getMove(); if(SQMATH_RET_1!=4||SQMATH_RET_2!=2) throw "Dxl2 linear move failed";
        """.utf8)))
        XCTAssertEqual(try linear.step(), .suspended)
        XCTAssertEqual(try linear.step(elapsed: 0.5), .finished)
    }
    func testKeyTransitionsAreStableWithinEachStep() throws {
        let session = try ScriptSession(script: NutScript(Data("""
        local app=SQApp("App");
        if(app.getKeyState(13)!=0) { throw "initial key"; }
        suspend();
        if(app.getKeyState(13)!=1||app.getKeyState(13)!=1) { throw "down edge"; }
        suspend();
        if(app.getKeyState(13)!=2) { throw "hold"; }
        suspend();
        if(app.getKeyState(13)!=3) { throw "up edge"; }
        suspend();
        if(app.getKeyState(13)!=0) { throw "free"; }
        """.utf8)))
        XCTAssertEqual(try session.step(), .suspended)
        session.key(13, down: true); XCTAssertEqual(try session.step(), .suspended)
        session.key(13, down: true); XCTAssertEqual(try session.step(), .suspended)
        session.key(13, down: false); XCTAssertEqual(try session.step(), .suspended)
        XCTAssertEqual(try session.step(), .finished)

        let tap = try ScriptSession(script: NutScript(Data("""
        local app=SQApp("App");
        suspend();
        if(app.getKeyState(13)!=1) throw "tap lost";
        suspend();
        if(app.getKeyState(13)!=3) throw "release lost";
        """.utf8)))
        XCTAssertEqual(try tap.step(), .suspended)
        tap.key(13, down: true); tap.key(13, down: false)
        XCTAssertEqual(try tap.step(), .suspended)
        XCTAssertEqual(try tap.step(), .finished)
    }
    func testConfigValuesRoundTrip() throws {
        let session = try ScriptSession(script: NutScript(Data("""
        local app = SQApp("App");
        if (app.getConfig_FullScreen() != 0 || app.isFullScreen() != 0) throw "defaults";
        if (app.getFrameRate() != 60 || app.getFrameRate() != app.getConfig_FrameRate()) throw "rate default";
        app.setFullScreen(1); app.setConfig_FixedAspect(0); app.setFrameRate(30);
        app.setConfig_ScreenSize(800, 600); app.applyPresetConfig(2);
        if (app.isFullScreen() != 1 || app.getConfig_FixedAspect() != 0) throw "stored";
        if (app.getFrameRate() != 30) throw "rate stored";
        app.getConfig_ScreenSize();
        if (SQMATH_RET_1 != 800 || SQMATH_RET_2 != 600) throw "screen stored";
        local caught = false;
        try { app.setFullScreen(1, 2); } catch (e) { caught = true; }
        if (!caught) throw "config arity accepted";
        """.utf8)))
        XCTAssertEqual(try session.step(), .finished)
    }
    func testApplySystemConfigPublishesDisplaySettings() throws {
        let session = try ScriptSession(script: NutScript(Data("""
        local app = SQApp("App");
        if (app.getConfig_FullScreen() != 1 || app.getConfig_FixedAspect() != 0) throw "seed";
        app.getConfig_ScreenSize();
        if (SQMATH_RET_1 != 1280 || SQMATH_RET_2 != 720) throw "seeded size";
        app.setConfig_FullScreen(0); app.setConfig_FixedAspect(1); app.setConfig_ScreenSize(800, 450);
        suspend();
        app.applySystemConfig();
        suspend();
        if (app.getConfig_FullScreen() != 1) throw "host sync";
        local caught = false;
        try { app.applySystemConfig(1); } catch (e) { caught = true; }
        if (!caught) throw "apply arity accepted";
        """.utf8)))
        XCTAssertEqual(session.displayConfig.config, .init())
        let seed = ScriptSession.DisplayConfig(fullScreen: true, fixedAspect: false, width: 1280, height: 720)
        session.setDisplayConfig(seed)
        XCTAssertEqual(try session.step(), .suspended)
        // Setters alone change nothing for the host.
        XCTAssertEqual(session.displayConfig.config, seed); XCTAssertEqual(session.displayConfig.revision, 0)
        XCTAssertEqual(try session.step(), .suspended)
        XCTAssertEqual(session.displayConfig.config, .init(fullScreen: false, fixedAspect: true, width: 800, height: 450))
        XCTAssertEqual(session.displayConfig.revision, 1)
        session.setDisplayConfig(.init(fullScreen: true, fixedAspect: true, width: 800, height: 450))
        XCTAssertEqual(session.displayConfig.revision, 1)
        XCTAssertEqual(try session.step(), .finished)
    }
    func testSystemCallHandsOnlyWebLinksToHost() throws {
        let session = try ScriptSession(script: NutScript(Data("""
        if (SystemCall("https://example.com/a?b=1") != 0) throw "link";
        suspend();
        if (SystemCall("cmd /c dir") == 0 || SystemCall("file:///etc/passwd") == 0 || SystemCall("http://a b") == 0) throw "non-web accepted";
        local caught = false;
        try { SystemCall(1); } catch (e) { caught = true; }
        if (!caught) throw "type accepted";
        """.utf8)))
        XCTAssertNil(session.takeOpenURL())
        XCTAssertEqual(try session.step(), .suspended)
        XCTAssertEqual(session.takeOpenURL()?.absoluteString, "https://example.com/a?b=1")
        XCTAssertNil(session.takeOpenURL())
        XCTAssertEqual(try session.step(), .finished)
        XCTAssertNil(session.takeOpenURL())
    }
    private func pixel(_ image: CGImage, _ x: Int, _ y: Int) throws -> [UInt8] {
        let data = try XCTUnwrap(image.dataProvider?.data) as Data
        let offset = y * image.bytesPerRow + x * 4
        return Array(data[offset..<offset + 4])
    }
    func testSpriteRotationTurnsAroundItsCentre() throws {
        let session = try ScriptSession(script: NutScript(Data("""
        local s = SQSprite("bar"); s.createColor(4, 2, 1, 1, 1); s.move(2, 3, 0, null);
        s.rotate(0, 0, 90, 0, null);
        s.getRotate();
        if (SQMATH_RET_1 != 0 || SQMATH_RET_2 != 0 || SQMATH_RET_3 != 90 || s.isRotating()) throw "immediate rotation";
        suspend();
        s.rotate(0, 0, 180, 1000, null);
        if (!s.isRotating()) throw "timed rotation idle";
        suspend();
        s.getRotate();
        if (SQMATH_RET_3 < 134 || SQMATH_RET_3 > 136 || s.getRotateTimer() != 500) throw "rotation progress " + SQMATH_RET_3;
        s.setRotateTimer(1000);
        s.getRotate();
        if (SQMATH_RET_3 != 180 || s.isRotating()) throw "rotation seek";
        local caught = false;
        try { s.rotate(0, 0, 90, -1, null); } catch (e) { caught = true; }
        if (!caught) throw "negative rotation time accepted";
        """.utf8)))
        XCTAssertEqual(try session.step(), .suspended)
        // The 4x2 bar centred on (4, 4) stands upright after a quarter turn.
        let image = try session.render(width: 8, height: 8)
        XCTAssertEqual(try pixel(image, 3, 2), [255, 255, 255, 255])
        XCTAssertEqual(try pixel(image, 4, 5), [255, 255, 255, 255])
        XCTAssertEqual(try pixel(image, 2, 3)[3], 0)
        XCTAssertEqual(try pixel(image, 5, 4)[3], 0)
        XCTAssertEqual(try session.step(elapsed: 0), .suspended)
        XCTAssertEqual(try session.step(elapsed: 0.5), .finished)
    }
    func testSpriteColoursTintGradeAndAnimate() throws {
        let session = try ScriptSession(script: NutScript(Data("""
        local ramp = SQSprite("ramp"); ramp.createColor(4, 8, 0, 0, 0); ramp.move(4, 0, 0, null);
        ramp.setColor(0, 1, 1, 1, 0, null); ramp.setColor(1, 1, 1, 1, 0, null);
        suspend();
        ramp.setColor(-1, 0, 0, 0, 0, null); ramp.setColor(-1, 1, 1, 1, 1000, null);
        suspend();
        if (ramp.getColorTimer(0) != 500 || ramp.getMoveVertexTimer(3) != 0) throw "colour timer";
        ramp.setMoveVertexTimer(-1, 0); ramp.setColorTimer(2, 500);
        ramp.getColor(0);
        if (SQMATH_RET_1 < 0.49 || SQMATH_RET_1 > 0.51) throw "colour progress " + SQMATH_RET_1;
        suspend();
        """.utf8)))
        XCTAssertEqual(try session.step(), .suspended)
        var image = try session.render(width: 8, height: 8)
        let top = try pixel(image, 6, 0), bottom = try pixel(image, 6, 7)
        XCTAssertGreaterThan(top[0], 200); XCTAssertLessThan(bottom[0], 55)
        XCTAssertEqual(try session.step(elapsed: 0), .suspended)
        XCTAssertEqual(try session.step(elapsed: 0.5), .suspended)
        image = try session.render(width: 8, height: 8)
        let grey = try pixel(image, 6, 4)
        XCTAssertTrue((120...135).contains(grey[0]), "timed colour is halfway: \(grey)")
        XCTAssertEqual(try session.step(elapsed: 0), .finished)
    }
    func testSpriteScrollVertexSplineAndMovieHelpers() throws {
        let session = try ScriptSession(script: NutScript(Data("""
        local s = SQSprite("s"); s.createColor(4, 4, 1, 1, 1);
        s.scroll(3, 4, 0, null); s.getScroll();
        if (SQMATH_RET_1 != 3 || SQMATH_RET_2 != 4) throw "scroll";
        s.moveVertex(2, 5, 6, 0, null); s.getVertexMove(2);
        if (SQMATH_RET_1 != 5 || SQMATH_RET_2 != 6) throw "vertex";
        s.getVertexMove(0);
        if (SQMATH_RET_1 != 0) throw "other vertex moved";
        s.setCenter(1, 1); s.setClickable(1, 0); s.setChangeCursor(1);
        s.splitFace(2, 2, 0.5, 0, 0); s.pushSplitAction({}); s.beginSplitAction(0, 1, 100, null, 0); s.clearSplitAction();
        s.setSpline(10, 20, 0, 0, 0.5); s.setSpline(30, 40, 0, 0, 0.5); s.beginSpline(0, null);
        s.getMove();
        if (SQMATH_RET_1 != 30 || SQMATH_RET_2 != 40) throw "spline end";
        s.resetSpline();
        s.setVolume(0.5, 0, null);
        if (s.getVolume() != 0.5) throw "movie volume";
        s.addSoundGroup("movie", 0, 1.0); s.setVolumeControlFadeTime(100, 0, 100, 0); s.seek(0); s.onResume();
        local t = SQSpriteRenderTarget("t"); t.create(4, 4, 0); t.setCaptureTarget("s"); t.clear();
        local caught = false;
        try { s.getVertexMove(4); } catch (e) { caught = true; }
        if (!caught) throw "vertex index accepted";
        """.utf8)))
        XCTAssertEqual(try session.step(), .finished)
    }
    func testAppExitFinishesSessionAndCursorMovesReachHost() throws {
        let session = try ScriptSession(script: NutScript(Data("""
        local app = SQApp("App");
        if (app.getTouchState(0) != 0 || app.getTouchTime(0) != 0 || app.isTouchMoving(0)) throw "phantom touch";
        app.getTouchPosition(0);
        if (SQMATH_RET_1 != 0 || SQMATH_RET_2 != 0) throw "touch position";
        if (app.loadTexture("a.png") != 0) throw "texture hint";
        app.unloadTexture("a.png"); app.fadeoutScreen(100); app.fadeoutColor(100, 0.0, 0.0, 0.0); app.showCursor(1);
        if (app.getCursor() != 0) throw "cursor";
        app.setCursorPosition(300, 200);
        app.getCursorPosition();
        if (SQMATH_RET_1 != 300 || SQMATH_RET_2 != 200) throw "cursor position not visible to the script";
        suspend();
        local caught = false;
        try { app.exit(1); } catch (e) { caught = true; }
        if (!caught) throw "exit arity accepted";
        app.exit();
        suspend();
        throw "ran past exit";
        """.utf8)))
        XCTAssertNil(session.takeCursorWarp())
        XCTAssertEqual(try session.step(), .suspended)
        let warp = try XCTUnwrap(session.takeCursorWarp())
        XCTAssertEqual(warp.x, 300); XCTAssertEqual(warp.y, 200)
        XCTAssertNil(session.takeCursorWarp())
        XCTAssertFalse(session.exitRequested)
        XCTAssertEqual(try session.step(), .finished)
        XCTAssertTrue(session.exitRequested)
        XCTAssertEqual(try session.step(), .finished)
    }
    func testTextPathsAndEffectCallsAreAccepted() throws {
        let session = try ScriptSession(script: NutScript(Data("""
        local t = SQText("t");
        t.setBezier(10.0, 20.0, 0.0); t.setBezier(50.0, 60.0, 0.0); t.beginBezier(1000, null);
        suspend();
        t.getMove();
        if (SQMATH_RET_1 < 29 || SQMATH_RET_1 > 31 || SQMATH_RET_2 < 39 || SQMATH_RET_2 > 41) throw "path progress " + SQMATH_RET_1;
        t.resetBezier();
        t.setSpline(1.0, 2.0, 0.0, 0, 0.5); t.beginSpline(0, null);
        t.getMove();
        if (SQMATH_RET_1 != 1 || SQMATH_RET_2 != 2) throw "spline end";
        t.link("parent"); t.setMask("m"); t.setSurface("s"); t.setDisplacementMap("d"); t.setTextureFiltering(1);
        t.setBlur(1, 1, 0.5, 1000.0, 0); t.setCharacterColor(0, 3, 1.0, 0.0, 0.0, 0, null);
        t.transition(0.0, 1.0, 0.5, "mask.png", 100, null);
        local cam = SQCamera("c"); cam.shake(17, 0, 100, 0, 0); cam.randomShake(17, 0, 100, 0, 0);
        SQScene("Scene").setRadialBlur(0.5, 0.5, 0.2, 10.0, 0);
        """.utf8)))
        XCTAssertEqual(try session.step(elapsed: 0), .suspended)
        XCTAssertEqual(try session.step(elapsed: 0.5), .finished)
    }
    func testVectorMathAndRebootRequest() throws {
        let save = FileManager.default.temporaryDirectory.appendingPathComponent(UUID().uuidString)
        try FileManager.default.createDirectory(at: save, withIntermediateDirectories: true)
        defer { try? FileManager.default.removeItem(at: save) }
        let session = try ScriptSession(script: NutScript(Data("""
        ::SQMATH_V3_1_X = 1.0; ::SQMATH_V3_1_Y = 2.0; ::SQMATH_V3_1_Z = 3.0;
        ::SQMATH_V3_2_X = 4.0; ::SQMATH_V3_2_Y = 5.0; ::SQMATH_V3_2_Z = 6.0;
        SQMATH_V3_Add(); if (SQMATH_RET_1 != 5 || SQMATH_RET_2 != 7 || SQMATH_RET_3 != 9) throw "add";
        SQMATH_V3_Cross(); if (SQMATH_RET_1 != -3 || SQMATH_RET_2 != 6 || SQMATH_RET_3 != -3) throw "cross";
        SQMATH_V3_Dot(); if (SQMATH_RET_1 != 32) throw "dot";
        SQMATH_V3_MulS(); if (SQMATH_RET_1 != 4 || SQMATH_RET_3 != 12) throw "scale";
        ::SQMATH_V3_1_X = 3.0; ::SQMATH_V3_1_Y = 4.0; ::SQMATH_V3_1_Z = 0.0;
        SQMATH_V3_Len(); if (SQMATH_RET_1 != 5) throw "length";
        // A quarter turn around z carries the x axis onto the y axis.
        ::SQMATH_V3_1_X = 1.0; ::SQMATH_V3_1_Y = 0.0; ::SQMATH_V3_1_Z = 0.0;
        ::SQMATH_V3_2_X = 0.0; ::SQMATH_V3_2_Y = 0.0; ::SQMATH_V3_2_Z = 90.0;
        SQMATH_V3_RotZXY();
        if (SQMATH_RET_1 > 0.001 || SQMATH_RET_1 < -0.001 || SQMATH_RET_2 < 0.999 || SQMATH_RET_2 > 1.001) throw "rotation " + SQMATH_RET_1 + "," + SQMATH_RET_2;
        ::SQMATH_Q_1_X = 0.0; ::SQMATH_Q_1_Y = 0.0; ::SQMATH_Q_1_Z = 0.0; ::SQMATH_Q_1_W = 2.0;
        SQMATH_Q_Norm(); if (SQMATH_RET_4 != 1) throw "quaternion norm";
        local caught = false;
        try { SQMATH_V3_Add(1); } catch (e) { caught = true; }
        if (!caught) throw "math arity accepted";
        if (SystemCall(GetSavePathRoot()) != 0) throw "save folder not shown";
        suspend();
        RebootRequest();
        suspend();
        throw "ran past the reboot";
        """.utf8)), saveRoot: save)
        XCTAssertEqual(try session.step(), .suspended)
        XCTAssertEqual(session.takeOpenURL()?.path, save.standardizedFileURL.resolvingSymlinksInPath().path)
        XCTAssertFalse(session.rebootRequested)
        XCTAssertEqual(try session.step(), .finished)
        XCTAssertTrue(session.rebootRequested); XCTAssertFalse(session.exitRequested)
    }
    func testSpriteTransitionFadesCoverageOverTime() throws {
        let session = try ScriptSession(script: NutScript(Data("""
        local s = SQSprite("wipe"); s.createColor(4, 4, 1, 1, 1);
        if (s.isTransitioning()) throw "idle sprite transitioning";
        s.transition(0.0, 1.0, 0.1, "rule.png", 1000, null);
        if (!s.isTransitioning()) throw "transition not running";
        suspend();
        if (s.getTransitionTimer() != 500) throw "transition timer";
        suspend();
        if (s.isTransitioning()) throw "transition did not end";
        s.transition(1.0, 0.0, 0.1, "rule.png", 0, null);
        suspend();
        """.utf8)))
        XCTAssertEqual(try session.step(elapsed: 0), .suspended)
        XCTAssertEqual(try pixel(try session.render(width: 4, height: 4), 1, 1)[3], 0, "starts hidden")
        XCTAssertEqual(try session.step(elapsed: 0.5), .suspended)
        // No rule image is available here, so the wipe is a plain fade: half coverage halfway through.
        let half = try pixel(try session.render(width: 4, height: 4), 1, 1)[3]
        XCTAssertTrue((120...135).contains(half), "halfway coverage \(half)")
        XCTAssertEqual(try session.step(elapsed: 0.5), .suspended)
        XCTAssertEqual(try pixel(try session.render(width: 4, height: 4), 1, 1)[3], 0, "an immediate wipe-out hides the sprite")
        XCTAssertEqual(try session.step(elapsed: 0), .finished)
    }
    func testFlagsOrderAgainstCountersLikeMware() throws {
        let session = try ScriptSession(script: NutScript(Data("""
        local flag = false, set = true;
        if (flag >= 3 || !(flag < 1) || !(set >= 1) || set > 1 || !(3 > flag)) throw "bool ordering";
        if (flag == 0) throw "equality stays strict";
        local caught = false;
        try { local x = "a" < 1; } catch (e) { caught = true; }
        if (!caught) throw "string ordering against a number accepted";
        """.utf8)))
        XCTAssertEqual(try session.step(), .finished)
    }
    func testAppCursorStaysDefault() throws {
        let session = try ScriptSession(script: NutScript(Data("""
        local app = SQApp("App");
        app.setCursor(1);
        local caught = false;
        try { app.setCursor(); } catch (e) { caught = true; }
        if (!caught) throw "cursor arity accepted";
        """.utf8)))
        XCTAssertEqual(try session.step(), .finished)
    }
    func testAppReportsHostPlatform() throws {
        let session = try ScriptSession(script: NutScript(Data("""
        local app = SQApp("App");
        if (app.getPlatformName() == "Windows") throw "wrong platform";
        local caught = false;
        try { app.getPlatformName(1); } catch (e) { caught = true; }
        if (!caught) throw "platform arity accepted";
        """.utf8)))
        XCTAssertEqual(try session.step(), .finished)
    }
    func testKeyHoldReportsDuration() throws {
        let session = try ScriptSession(script: NutScript(Data("""
        local app=SQApp("App");
        if(app.isKeyDown(28,0)) throw "idle held";
        suspend();
        if(!app.isKeyDown(28,0) || app.isKeyDown(28,500)) throw "hold state";
        suspend();
        if(app.isKeyDown(28,0)) throw "released held";
        local index = 0;
        foreach(args in [[-1,0],[256,0],[28,-1],[28.5,0]]) {
            local caught=false;
            try { app.isKeyDown(args[0], args[1]); } catch(e) { caught=true; }
            if(!caught) throw "case " + index + " accepted";
            index += 1;
        }
        foreach(extra in [1, 3]) {
            local caught=false;
            try { extra == 1 ? app.isKeyDown(28) : app.isKeyDown(28, 0, 0); } catch(e) { caught=true; }
            if(!caught) throw "arity accepted";
        }
        """.utf8)))
        XCTAssertEqual(try session.step(), .suspended)
        session.key(28, down: true)
        XCTAssertEqual(try session.step(), .suspended)
        session.key(28, down: false)
        XCTAssertEqual(try session.step(), .finished)
    }
    func testSoundGroupAcceptsVoicePriority() throws {
        let session = try ScriptSession(script: NutScript(Data("""
        local s = SQSound("voice");
        s.addSoundGroup("voice", 1000, 0);
        s.addSoundGroup("voice", 1000, 0);
        foreach (bad in [["", 0, 1], ["ok", 0, -1], ["ok", 0, 1001], ["ok"]]) {
            local caught = false;
            try { s.addSoundGroup(bad[0], bad[1], bad[2]); } catch (e) { caught = true; }
            if (!caught) throw "invalid group accepted";
        }
        """.utf8)))
        XCTAssertEqual(try session.step(), .finished)
    }
    func testSpriteBlendModesCoverObservedConstants() throws {
        let session = try ScriptSession(script: NutScript(Data("""
        local s = SQSprite("blend"); s.createColor(2, 2, 1, 1, 1);
        foreach (m in [0, 1, 2, 3, 4, 5, 6, 7, 9, 11, 12, 17, 19, 20]) s.setBlendMode(m);
        local caught = false;
        try { s.setBlendMode(23); } catch (e) { caught = true; }
        if (!caught) throw "unknown blend accepted";
        """.utf8)))
        XCTAssertEqual(try session.step(), .finished)
    }
    func testRenderTargetIsBlankWithoutACopySource() throws {
        let session = try ScriptSession(script: NutScript(Data("""
        local t = SQSpriteRenderTarget("surf");
        t.create(320, 180, 0);
        t.setDelayRendering(0); t.createCustomEffect("shader/posteffect/pssimple.cso", 0); t.setCustomEffectParameter(0); t.setCopyTarget("other");
        if (t.isCaptureEnabled() || t.isPlaying()) throw "capture phantom";
        suspend();
        foreach (bad in ["t.create(0, 10, 0)", "t.setDelayRendering(2)", "t.createCustomEffect(1, 0)"]) {
            local caught = false;
            try { compilestring("local t = SQSpriteRenderTarget(\"x\"); " + bad)(); } catch (e) { caught = true; }
            if (!caught) throw "target input accepted";
        }
        """.utf8)))
        XCTAssertEqual(try session.step(), .suspended)
        let image = try session.render(width: 64, height: 64)
        let pixels = Array(try XCTUnwrap(image.dataProvider?.data) as Data)
        XCTAssertTrue(pixels.allSatisfy { $0 == 0 })
        XCTAssertEqual(try session.step(), .finished)
    }
    func testMovieValidatesAndCompletesInstantly() throws {
        let session = try ScriptSession(script: NutScript(Data("""
        local m = SQSprite("movie");
        if (m.isPlaying()) throw "playing phantom";
        m.setLoop(1); m.play(1); m.pause(); m.stop(); m.setVolume(0.5, 0, 0);
        local badVolume = false;
        try { m.setVolume(2000, 0, 0); } catch (e) { badVolume = true; }
        if (!badVolume) throw "movie volume accepted";
        // A bare play() is the capture-target form and is accepted on any sprite.
        m.play();
        local caught = false;
        try { m.play(1, 2); } catch (e) { caught = true; }
        if (!caught) throw "play arity accepted";
        """.utf8)))
        XCTAssertEqual(try session.step(), .finished)
    }
    func testMaskSkipsSelfDrawAndLinksByName() throws {
        let session = try ScriptSession(script: NutScript(Data("""
        local m = SQSpriteMask("stencil");
        m.setDiffuseOnly(1);
        local s = SQSprite("masked"); s.createColor(4, 4, 1, 0, 0);
        s.setMask("stencil");
        local caught = false;
        try { m.setDiffuseOnly(3); } catch (e) { caught = true; }
        if (!caught) throw "diffuse arity accepted";
        suspend();
        """.utf8)))
        XCTAssertEqual(try session.step(), .suspended)
        let image = try session.render(width: 4, height: 4)
        let pixels = Array(try XCTUnwrap(image.dataProvider?.data) as Data)
        XCTAssertTrue(pixels.contains(255), "masked sprite went blank")
        XCTAssertEqual(try session.step(), .finished)
    }
    func testScaleHoldsThePivotStill() throws {
        let session = try ScriptSession(script: NutScript(Data("""
        local s = SQSprite("zoom"); s.createColor(2, 2, 1, 0, 0); s.move(2, 2, 0, null); s.scale(2, 2, 0, null);
        suspend();
        s.setPivot(-1, -1);
        suspend();
        """.utf8)))
        XCTAssertEqual(try session.step(), .suspended)
        var image = try session.render(width: 6, height: 6)
        // A 2x2 sprite at (2,2) doubled around its middle covers 1...4.
        XCTAssertEqual(try pixel(image, 1, 1)[3], 255); XCTAssertEqual(try pixel(image, 4, 4)[3], 255)
        XCTAssertEqual(try pixel(image, 0, 0)[3], 0); XCTAssertEqual(try pixel(image, 5, 5)[3], 0)
        // The pivot is an offset from the middle: (-1,-1) is the top-left corner, so the sprite grows down and right.
        XCTAssertEqual(try session.step(), .suspended)
        image = try session.render(width: 6, height: 6)
        XCTAssertEqual(try pixel(image, 1, 1)[3], 0); XCTAssertEqual(try pixel(image, 2, 2)[3], 255); XCTAssertEqual(try pixel(image, 5, 5)[3], 255)
        XCTAssertEqual(try session.step(), .finished)
    }
    func testMovedVerticesReshapeTheSprite() throws {
        let session = try ScriptSession(script: NutScript(Data("""
        local s = SQSprite("plate"); s.createColor(4, 4, 1, 0, 0); s.move(2, 2, 0, null);
        s.moveVertex(2, -2, 0, 0, null); s.moveVertex(3, 2, 0, 0, null);
        suspend();
        """.utf8)))
        XCTAssertEqual(try session.step(), .suspended)
        let image = try session.render(width: 8, height: 8)
        // The bottom edge is pulled two pixels out on each side: a trapezoid over columns 2...5 at the top, 0...7 at the bottom.
        XCTAssertEqual(try pixel(image, 3, 2)[3], 255); XCTAssertEqual(try pixel(image, 0, 2)[3], 0); XCTAssertEqual(try pixel(image, 7, 2)[3], 0)
        XCTAssertGreaterThan(try pixel(image, 0, 5)[3], 100); XCTAssertGreaterThan(try pixel(image, 7, 5)[3], 100)
        XCTAssertEqual(try pixel(image, 3, 6)[3], 0, "nothing below the sprite")
        XCTAssertEqual(try session.step(), .finished)
    }
    func testLinkedSpritesFollowTheirParentsZoomAndPan() throws {
        // The scripts' camera: a zoom node scaled around the screen centre, a pan node linked to it, pictures linked to the pan node.
        let session = try ScriptSession(script: NutScript(Data("""
        local zoom = SQSprite("zoom"); zoom.createColor(0, 0, 0, 0, 0); zoom.setPivot(4, 4);
        local pan = SQSprite("pan"); pan.createColor(0, 0, 0, 0, 0); pan.link("zoom");
        local s = SQSprite("picture"); s.createColor(2, 2, 1, 0, 0); s.move(3, 3, 0, null); s.link("pan");
        suspend();
        zoom.scale(2, 2, 0, null);
        suspend();
        pan.move(1, 0, 0, null);
        suspend();
        """.utf8)))
        XCTAssertEqual(try session.step(), .suspended)
        var image = try session.render(width: 8, height: 8)
        XCTAssertEqual(try pixel(image, 3, 3)[3], 255); XCTAssertEqual(try pixel(image, 2, 2)[3], 0)
        // Zoomed twice around (4,4): the 2x2 picture in the middle now covers 2...5.
        XCTAssertEqual(try session.step(), .suspended)
        image = try session.render(width: 8, height: 8)
        XCTAssertEqual(try pixel(image, 2, 2)[3], 255); XCTAssertEqual(try pixel(image, 5, 5)[3], 255); XCTAssertEqual(try pixel(image, 1, 1)[3], 0); XCTAssertEqual(try pixel(image, 6, 6)[3], 0)
        // Panning one pixel inside the zoomed space moves the picture two on screen.
        XCTAssertEqual(try session.step(), .suspended)
        image = try session.render(width: 8, height: 8)
        XCTAssertEqual(try pixel(image, 2, 3)[3], 0); XCTAssertEqual(try pixel(image, 4, 3)[3], 255); XCTAssertEqual(try pixel(image, 7, 3)[3], 255)
        XCTAssertEqual(try session.step(), .finished)
    }
    func testMaskClipsSpritesToItsCoverage() throws {
        let session = try ScriptSession(script: NutScript(Data("""
        local window = SQSpriteMask("window"); window.createColor(2, 2, 1, 1, 1); window.move(1, 1, 0, null);
        local s = SQSprite("masked"); s.createColor(4, 4, 1, 0, 0); s.setMask("window");
        suspend();
        window.move(2, 0, 0, null); window.fade(0.5, 0, null);
        suspend();
        s.setMask("null");
        suspend();
        """.utf8)))
        XCTAssertEqual(try session.step(), .suspended)
        var image = try session.render(width: 4, height: 4)
        XCTAssertEqual(try pixel(image, 1, 1)[0], 255); XCTAssertEqual(try pixel(image, 2, 2)[0], 255)
        XCTAssertEqual(try pixel(image, 0, 0)[3], 0, "outside the window"); XCTAssertEqual(try pixel(image, 3, 1)[3], 0)
        XCTAssertEqual(try pixel(image, 1, 3)[3], 0, "mask rows are not flipped")
        // The mask moves and fades like a sprite, and takes the masked sprite with it.
        XCTAssertEqual(try session.step(), .suspended)
        image = try session.render(width: 4, height: 4)
        XCTAssertEqual(try pixel(image, 1, 1)[3], 0)
        let faded = try pixel(image, 3, 0)
        XCTAssertTrue((120...135).contains(faded[3]), "half-faded mask: \(faded)")
        XCTAssertEqual(try session.step(), .suspended)
        image = try session.render(width: 4, height: 4)
        XCTAssertEqual(try pixel(image, 0, 3)[3], 255, "mask removed")
        XCTAssertEqual(try session.step(), .finished)
    }
    func testShaderEffectDefaultsAndValidation() throws {
        let session = try ScriptSession(script: NutScript(Data("""
        local s = SQSprite("fx"); s.createColor(4, 4, 1, 1, 1);
        s.setColorBalance(0, 0, 0, 0, 0); s.setBlur(0, 0, 0, 0, 0);
        if (s.getColorHue() != 0 || s.getLensPower() != 0) throw "effect defaults";
        s.getColorBalance(); s.getLensCenter();
        if (SQMATH_RET_1 != 0 || SQMATH_RET_2 != 0 || SQMATH_RET_3 != 0) throw "color slots";
        s.setColorHueTimer(10);
        if (s.getColorHueTimer() != 0) throw "timer moved";
        local caught = false;
        try { s.setColorHue(0.5, 0, 0, 0, 0, 0, 0, 0, 0); } catch (e) { caught = true; }
        if (!caught) throw "effect arity accepted";
        caught = false;
        try { s.setBlur(0.0 / 0.0, 0, 0); } catch (e) { caught = true; }
        if (!caught) throw "nan accepted";
        """.utf8)))
        XCTAssertEqual(try session.step(), .finished)
    }
    func testShadingSoftensAndGradesChangeColour() throws {
        // A red square on a 16x16 clear picture, saved as a PNG the sprite can load.
        var pixels = [UInt8](repeating: 0, count: 16 * 16 * 4)
        for y in 4..<12 { for x in 4..<12 { pixels[(y * 16 + x) * 4] = 255; pixels[(y * 16 + x) * 4 + 3] = 255 } }
        let context = try XCTUnwrap(CGContext(data: &pixels, width: 16, height: 16, bitsPerComponent: 8, bytesPerRow: 64, space: CGColorSpace(name: CGColorSpace.sRGB)!, bitmapInfo: CGImageAlphaInfo.premultipliedLast.rawValue))
        let png = NSMutableData()
        let destination = try XCTUnwrap(CGImageDestinationCreateWithData(png, "public.png" as CFString, 1, nil))
        CGImageDestinationAddImage(destination, try XCTUnwrap(context.makeImage()), nil); XCTAssertTrue(CGImageDestinationFinalize(destination))
        let root = FileManager.default.temporaryDirectory.appendingPathComponent(UUID().uuidString)
        try FileManager.default.createDirectory(at: root, withIntermediateDirectories: true)
        defer { try? FileManager.default.removeItem(at: root) }
        try npkFixture([("setting.ini", Data("[Init]\nSCREEN_WIDTH=1024\nSCREEN_HEIGHT=576\n".utf8)), ("media/square.png", png as Data)]).write(to: root.appendingPathComponent("test.npk"))
        let session = try ScriptSession(script: NutScript(Data("""
        local s = SQSprite("fx"); s.create("media/square.png", 0, 0, -1, -1);
        suspend();
        s.setShadingParameter(0, 1); s.setShadingPower(1, 0, null);
        if (s.getShadingPower() != 1 || s.getShadingLevel() != 0 || s.getShadingDensity() != 1) throw "shading state";
        suspend();
        s.setShadingPower(0, 0, null); s.setMonochromePower(1, 0, 0, 0, null);
        suspend();
        s.setMonochromePower(0, 0, 0, 0, null); s.setNegaposiPower(1, 1000, null);
        suspend();
        if (s.getNegaposiPowerTimer() != 500 || s.getNegaposiPower() != 0.5) throw "timed power " + s.getNegaposiPower();
        s.setNegaposiPowerTimer(1000);
        suspend();
        """.utf8)), files: GameFiles(root: root))
        XCTAssertEqual(try session.step(), .suspended)
        var image = try session.render(width: 16, height: 16)
        XCTAssertEqual(try pixel(image, 2, 8)[3], 0); XCTAssertEqual(try pixel(image, 8, 8), [255, 0, 0, 255])
        XCTAssertEqual(try session.step(), .suspended)
        image = try session.render(width: 16, height: 16)
        XCTAssertGreaterThan(try pixel(image, 2, 8)[3], 0, "the blur spills past the square"); XCTAssertLessThan(try pixel(image, 4, 8)[3], 255)
        XCTAssertEqual(try session.step(), .suspended)
        let grey = try pixel(try session.render(width: 16, height: 16), 8, 8)
        XCTAssertEqual(grey[0], grey[1]); XCTAssertEqual(grey[1], grey[2]); XCTAssertTrue((70...82).contains(grey[0]), "red as grey: \(grey)")
        XCTAssertEqual(try session.step(elapsed: 0), .suspended)
        XCTAssertEqual(try session.step(elapsed: 0.5), .suspended)
        XCTAssertEqual(try pixel(try session.render(width: 16, height: 16), 8, 8), [0, 255, 255, 255], "negative of red")
        XCTAssertEqual(try session.step(), .finished)
    }
    func testShakeOffsetsTheSpriteWhileItRuns() throws {
        let session = try ScriptSession(script: NutScript(Data("""
        local a = Vector3D(); a.x = 4; a.y = 0;
        local b = Vector3D(); b.x = 4;
        local s = SQSprite("shaker"); s.createColor(2, 2, 1, 1, 1); s.move(4, 4, 0, null);
        s.randomShake(a, b, 10, 0, 250, 0, 0); s.shake(a, b, 100, 0, 250, 0, 0);
        if (!s.isShaking()) throw "shake not running";
        suspend();
        // The shake displaces the drawing, not the position the script reads back.
        s.getMove(); if (SQMATH_RET_1 != 4 || SQMATH_RET_2 != 4) throw "moved";
        if (s.getShakeTimer() != 50) throw "shake timer";
        suspend();
        if (s.isShaking()) throw "shake did not end";
        local caught = false;
        try { s.shake(a, b, 10, 0, 250, 0); } catch (e) { caught = true; }
        if (!caught) throw "shake arity accepted";
        caught = false;
        try { a.x = 0.0 / 0.0; s.shake(a, b, 10, 0, 250, 0, 0); } catch (e) { caught = true; }
        if (!caught) throw "nan vector accepted";
        suspend();
        """.utf8)))
        XCTAssertEqual(try session.step(elapsed: 0), .suspended)
        XCTAssertEqual(try session.step(elapsed: 0.05), .suspended)
        // First beat of the plain shake: four points to the right of (4, 4).
        var image = try session.render(width: 12, height: 8)
        XCTAssertEqual(try pixel(image, 8, 4)[3], 255); XCTAssertEqual(try pixel(image, 4, 4)[3], 0)
        XCTAssertEqual(try session.step(elapsed: 0.3), .suspended)
        image = try session.render(width: 12, height: 8)
        XCTAssertEqual(try pixel(image, 4, 4)[3], 255, "the sprite returns to rest")
    }
    func testCameraStoresVectorsAndStaysStill() throws {
        let session = try ScriptSession(script: NutScript(Data("""
        local c = SQCamera("main");
        c.create(60, 1.78, 1, 1000); c.createOrtho(1024, 576, 1, 1000);
        c.lookAt(0, 0, -5); c.setUp(0, 1, 0);
        c.move3D(10, 20, 30); c.moveDelta(1, 2, 3); c.rotate(0, 90, 0);
        c.getMove(); if (SQMATH_RET_1 != 11 || SQMATH_RET_2 != 22 || SQMATH_RET_3 != 33) throw "pos";
        c.getRotate(); if (SQMATH_RET_1 != 0 || SQMATH_RET_2 != 90) throw "rot";
        c.getLookAt(); if (SQMATH_RET_1 != 0 || SQMATH_RET_3 != -5) throw "look";
        if (c.getFov() != 60 || c.isMoving() || c.isRotating()) throw "flags";
        c.setFixedLookAt(1);
        if (!c.isFixedLookAt()) throw "fixed";
        c.setSceneCamera(); c.shake3D({x=1,y=2,z=3}, {x=0,y=0,z=0}, 17, 0, 100, 0, 0);
        if (c.getMoveTimer() != 0) throw "timer";
        local caught = false;
        try { c.lookAt(0, 0); } catch (e) { caught = true; }
        if (!caught) throw "vec arity accepted";
        """.utf8)))
        XCTAssertEqual(try session.step(), .finished)
    }
    func testSpriteCameraAssociationValidatesAndStays2D() throws {
        let session = try ScriptSession(script: NutScript(Data("""
        local s = SQSprite("cam"); s.createColor(4, 4, 1, 1, 1);
        s.setCamera("CL", 0, 35); s.setCamera(null, 0, 0);
        s.setCamera("CL", 10, -1000);
        local caught = false;
        try { s.setCamera("", 0, 0); } catch (e) { caught = true; }
        if (!caught) throw "empty camera accepted";
        caught = false;
        try { s.setCamera("CL", 0); } catch (e) { caught = true; }
        if (!caught) throw "camera arity accepted";
        caught = false;
        try { s.setCamera("CL", 0.0 / 0.0, 0); } catch (e) { caught = true; }
        if (!caught) throw "nan depth accepted";
        suspend();
        """.utf8)))
        XCTAssertEqual(try session.step(), .suspended)
        let image = try session.render(width: 4, height: 4)
        XCTAssertEqual(image.width, 4)
        XCTAssertEqual(try session.step(), .finished)
    }
    func testSpriteMove3DSlidesXYAndStays2D() throws {
        let session = try ScriptSession(script: NutScript(Data("""
        local s = SQSprite("m3"); s.createColor(2, 2, 1, 1, 1);
        s.move3D(10, 20, -5, 1000, 0); suspend();
        s.getMove(); if (SQMATH_RET_1 != 5 || SQMATH_RET_2 != 10) throw "midpoint";
        if (!s.isMoving()) throw "moving flag";
        local caught = false;
        try { s.move3D(0, 0, 0, 0); } catch (e) { caught = true; }
        if (!caught) throw "move3D arity accepted";
        caught = false;
        try { s.move3D(0.0 / 0.0, 0, 0, 0, 0); } catch (e) { caught = true; }
        if (!caught) throw "nan accepted";
        """.utf8)))
        XCTAssertEqual(try session.step(elapsed: 0.5), .suspended)
        XCTAssertEqual(try session.step(elapsed: 0.5), .finished)
    }
    func testSpriteSurfaceLinkKeepsOwnImage() throws {
        let session = try ScriptSession(script: NutScript(Data("""
        local s = SQSprite("linked"); s.createColor(4, 4, 1, 0, 0);
        s.setSurface("suf_0"); s.setSurface("");
        local caught = false;
        try { s.setSurface(); } catch (e) { caught = true; }
        if (!caught) throw "surface arity accepted";
        suspend();
        """.utf8)))
        XCTAssertEqual(try session.step(), .suspended)
        let image = try session.render(width: 4, height: 4)
        let pixels = Array(try XCTUnwrap(image.dataProvider?.data) as Data)
        XCTAssertTrue(pixels.contains(255), "linked sprite went blank")
        XCTAssertEqual(try session.step(), .finished)
    }
    func testSpriteBezierSlidesThroughPoints() throws {
        let session = try ScriptSession(script: NutScript(Data("""
        local s = SQSprite("curve"); s.createColor(2, 2, 1, 1, 1);
        s.setBezier(0, 0); s.setBezier(10, 0, 0); s.setBezier(10, 10);
        s.beginBezier(1000, 0); suspend();
        s.getMove(); if (SQMATH_RET_1 != 5 || SQMATH_RET_2 != 0) throw "midpoint";
        if (s.getBezierTimer() != 250) throw "timer";
        s.setBezierTimer(1000);
        s.getMove(); if (SQMATH_RET_1 != 10 || SQMATH_RET_2 != 10) throw "endpoint";
        s.resetBezier();
        if (s.getBezierTimer() != 0) throw "reset timer";
        local caught = false;
        try { s.beginBezier(-1, 0); } catch (e) { caught = true; }
        if (!caught) throw "bad duration accepted";
        """.utf8)))
        XCTAssertEqual(try session.step(elapsed: 0.25), .suspended)
        XCTAssertEqual(try session.step(elapsed: 0.25), .finished)
    }
    func testSpriteFilteringFlagRoundTrips() throws {
        let session = try ScriptSession(script: NutScript(Data("""
        local s = SQSprite("filter"); s.createColor(2, 2, 1, 1, 1);
        s.setTextureFiltering(1); s.setTextureFiltering(0);
        foreach (bad in [[2], [1, 2]]) {
            local caught = false;
            try { s.setTextureFiltering(bad[0], bad[1]); } catch (e) { caught = true; }
            if (!caught) throw "filtering arity accepted";
        }
        """.utf8)))
        XCTAssertEqual(try session.step(), .finished)
    }
    func testSpriteHoverNeedsMouseAndReportsEdges() throws {
        let session = try ScriptSession(script: NutScript(Data("""
        local s = SQSprite("hit");
        s.createColor(10, 10, 1, 1, 1); s.move(5, 5, 0, 0);
        if (s.isOver(0) || s.isDown(0) || s.isUp()) throw "hover without mouse";
        if (s.isOver(1) || s.isDown(1)) throw "touch phantom";
        suspend();
        if (!s.isOver(0) || !s.isDown(0) || s.isUp()) throw "press state";
        suspend();
        if (!s.isOver(0) || s.isDown(0) || !s.isUp()) throw "release state";
        suspend();
        if (s.isOver(0) || s.isUp()) throw "hover after leave";
        s.setErase(1);
        suspend();
        if (s.isOver(0)) throw "erased hover";
        local caught = false;
        try { s.isOver(); } catch (e) { caught = true; }
        if (!caught) throw "arity0";
        caught = false;
        try { s.isOver(2); } catch (e) { caught = true; }
        if (!caught) throw "flag range";
        caught = false;
        try { s.isOver(0, 0); } catch (e) { caught = true; }
        if (!caught) throw "arity2";
        caught = false;
        try { s.isUp(0); } catch (e) { caught = true; }
        if (!caught) throw "up arity";
        """.utf8)))
        XCTAssertEqual(try session.step(), .suspended)
        session.mouseMove(x: 10, y: 10); session.key(251, down: true)
        XCTAssertEqual(try session.step(), .suspended)
        session.key(251, down: false)
        XCTAssertEqual(try session.step(), .suspended)
        session.mouseMove(x: 100, y: 100)
        XCTAssertEqual(try session.step(), .suspended)
        XCTAssertEqual(try session.step(), .finished)
    }
    func testMousePositionReportsHostPosition() throws {
        let session = try ScriptSession(script: NutScript(Data("""
        local app=SQApp("App");
        app.getMouseMove();
        if(SQMATH_RET_1!=0||SQMATH_RET_2!=0) throw "default mouse";
        app.getCursorPosition();
        if(SQMATH_RET_1!=0||SQMATH_RET_2!=0) throw "default cursor";
        suspend();
        app.getMouseMove();
        if(SQMATH_RET_1!=123.5||SQMATH_RET_2!=456.25) throw "mouse position lost";
        app.getCursorPosition();
        if(SQMATH_RET_1!=123.5||SQMATH_RET_2!=456.25) throw "cursor follows mouse";
        local caught=false; try { app.getMouseMove(1); } catch(e) { caught=true; }
        if(!caught) throw "mouse args accepted";
        caught=false; try { app.getCursorPosition(1); } catch(e) { caught=true; }
        if(!caught) throw "cursor args accepted";
        """.utf8)))
        XCTAssertEqual(try session.step(), .suspended)
        session.mouseMove(x: 123.5, y: 456.25)
        XCTAssertEqual(try session.step(), .finished)
    }
    func testButtonDownReportsReleasedWithStrictValidation() throws {
        let session = try ScriptSession(script: NutScript(Data("""
        local app=SQApp("App");
        if(typeof app.isButtonDown(0,4,0)!="bool" || app.isButtonDown(0,4,0)) throw "phantom press";
        if(app.isButtonDown(15,131072,1)) throw "phantom press 2";
        if(app.getGamepadButtonState(0,4)!=0) throw "gamepad parity";
        foreach(args in [[-1,4,0],[16,4,0],[0,0,0],[0,262144,0],[0,4,2],[0,4],[0.5,4,0],[0,4,true]]) {
            local caught=false;
            try { app.isButtonDown(args[0], args[1], args[2]); } catch(e) { caught=true; }
            if(!caught) throw "invalid button input accepted";
        }
        local extra=false;
        try { app.isButtonDown(0,4,0,0); } catch(e) { extra=true; }
        if(!extra) throw "extra button arg accepted";
        """.utf8)))
        XCTAssertEqual(try session.step(), .finished)
    }
    func testSoundGroupAndTypeVolumesFadeOnFrameClock() throws {
        let session = try ScriptSession(script: NutScript(Data("""
        local app=SQApp("App");
        app.defineSoundGroup("se");
        app.setSoundGroupVolume("se",0.5,0,0);
        app.setSoundTypeVolume(2,0.5,0,0);
        foreach(bad in [[2,2,0,0],[2,0.5,-1,0],[2,0.5,1000,61]]) {
            local caught=false;
            try { app.setSoundTypeVolume(bad[0],bad[1],bad[2],bad[3]); } catch(e) { caught=true; }
            if(!caught) throw "invalid type volume accepted";
        }
        local unknown=false;
        try { app.setSoundGroupVolume("nope",1,0,0); } catch(e) { unknown=true; }
        if(!unknown) throw "unknown group accepted";
        app.setSoundGroupVolume("se",1,1000,0);
        app.setSoundTypeVolume(2,1,1000,1);
        suspend();
        """.utf8)))
        XCTAssertEqual(try session.step(), .suspended)
        XCTAssertEqual(try session.step(elapsed: 1.0), .finished)
    }
    func testScriptFrameLimitCannotRatchetHostClock() throws {
        let session = try ScriptSession(script: NutScript(Data("""
        local app=SQApp("App"); app.setMaxFrameTime(0.25); suspend();
        if(app.getFrameSpeed()<0.99) throw "host clock was clamped by the previous frame";
        app.setMaxFrameTime(-1);
        local caught=false; try { app.setMaxFrameTime(-2); } catch(e) { caught=true; }
        if(!caught) throw "invalid frame limit accepted";
        """.utf8)))
        XCTAssertEqual(try session.step(elapsed: 0.00025), .suspended)
        XCTAssertEqual(try session.step(), .finished)
    }
    func testFileReadsBoundsAndPathIsolation() throws {        let base = FileManager.default.temporaryDirectory.appendingPathComponent(UUID().uuidString).resolvingSymlinksInPath()
        let root = base.appendingPathComponent("save")
        defer { try? FileManager.default.removeItem(at: base) }
        let directories = """
        local app=SQApp("App"), root=GetSavePathRoot();
        if(app.createDirectory(root+"/common")!=0 || app.createDirectory(root+"/common")!=0) throw "directory creation failed";
        local caught=false; try { app.createDirectory(root+"/../escape"); } catch(e) { caught=true; }
        if(!caught) throw "unsafe directory accepted";
        """
        XCTAssertEqual(try ScriptSession(script: NutScript(Data(directories.utf8)), saveRoot: root).step(), .finished)
        var isDirectory: ObjCBool = false
        XCTAssertTrue(FileManager.default.fileExists(atPath: root.appendingPathComponent("common").path, isDirectory: &isDirectory))
        XCTAssertTrue(isDirectory.boolValue)
        var data = Data(); data.appendLE(Int32(-42)); data.appendLE(Float(1.5).bitPattern)
        try data.write(to: root.appendingPathComponent("plain.bin"))
        try FileManager.default.createSymbolicLink(atPath: root.appendingPathComponent("escape").path, withDestinationPath: "/etc")
        let source = """
        local f = SQFile("read"), root = GetSavePathRoot();
        if (f.open(root + "/missing", 0, 1) != -1) throw "missing encoded save reported present";
        if (f.open(root + "/plain.bin", 0, 0) != 0) throw "open failed";
        if (f.getFileSize() != 8 || f.readInteger() != -42 || f.readFloat() != 1.5) throw "numeric data differs";
        local caught = false; try { f.readInteger(); } catch (e) { caught = true; }
        if (!caught) throw "missing EOF error";
        f.seekStart(4); if (f.readFloat() != 1.5) throw "seekStart failed";
        f.seekEnd(-8); if (f.readInteger() != -42) throw "seekEnd failed";
        f.seek(-4); if (f.readInteger() != -42) throw "relative seek failed";
        f.close();
        foreach (path in [root + "/../escape", root + "/escape/passwd", root + "/./plain.bin", root + "suffix/file", "/etc/passwd"]) {
            caught = false; try { f.open(path, 0, 0); } catch (e) { caught = true; }
            if (!caught) throw "unsafe path accepted";
        }
        local out=SQFile("write");
        if(out.open(root+"/roundtrip.npf",1,1)!=0) throw "write open failed";
        if(out.writeString("NPFS")!=0||out.writeInteger(-42)!=0||out.writeFloat(1.5)!=0||out.getFileSize()!=13) throw "write failed";
        out.close();
        if(out.open(root+"/roundtrip.npf",0,1)!=0||out.readString(0)!="NPFS"||out.readInteger()!=-42||out.readFloat()!=1.5) throw "save roundtrip failed";
        out.close();
        caught=false; try { out.open(root+"/plain.bin",2,0); } catch(e) { caught=true; }
        if(!caught) throw "unsupported file mode accepted";
        """
        XCTAssertEqual(try ScriptSession(script: NutScript(Data(source.utf8)), saveRoot: root).step(), .finished)
        XCTAssertEqual(try Data(contentsOf: root.appendingPathComponent("plain.bin")), data)
    }
    func testFileWriteTextAliasRoundTrips() throws {
        // ponytail: SaveNutFunction.nut WriteSaveDataString calls SQFile.writeText; it must behave like writeString.
        let base = FileManager.default.temporaryDirectory.appendingPathComponent(UUID().uuidString).resolvingSymlinksInPath()
        let root = base.appendingPathComponent("save")
        defer { try? FileManager.default.removeItem(at: base) }
        let source = """
        local app = SQApp("App"), root = GetSavePathRoot();
        if (app.createDirectory(root) != 0) throw "mkdir failed";
        local f = SQFile("t");
        if (f.open(root + "/text.npf", 1, 0) != 0) throw "write open failed";
        if (f.writeText("hello") != 0) throw "writeText failed";
        f.close();
        if (f.open(root + "/text.npf", 0, 0) != 0 || f.readString(0) != "hello") throw "writeText roundtrip failed";
        f.close();
        """
        XCTAssertEqual(try ScriptSession(script: NutScript(Data(source.utf8)), saveRoot: root).step(), .finished)
    }
    func testReferenceTableDefaultsNonInstancesWithoutCallingFactory() throws {
        let source = """
        class Probe {};
        ::refSeen <- [];
        local factory = function(o) { ::refSeen.append(1); return 7; };
        if (CreateReferenceTable(factory, [10, "s", null, {a=1}, [1]]) != 0) throw "all-plain rejected";
        if (::refSeen.len() != 0) throw "factory called for non-instances";
        if (ClearReferenceTable() != 0) throw "clear";
        local inst = Probe();
        if (CreateReferenceTable(factory, [inst]) != 0 || ::refSeen.len() != 1) throw "instance skipped";
        if (ClearReferenceTable() != 0) throw "clear2";
        """;
        XCTAssertEqual(try ScriptSession(script: NutScript(Data(source.utf8))).step(), .finished)
    }
    func testSaveSnapshotTrapsInsteadOfKillingSession() throws {
        let base = FileManager.default.temporaryDirectory.appendingPathComponent(UUID().uuidString).resolvingSymlinksInPath()
        let root = base.appendingPathComponent("save")
        defer { try? FileManager.default.removeItem(at: base) }
        let source = """
        ::refCalls <- 0;
        local countFac = function(o) { ::refCalls++; return 1; };
        if (CreateReferenceTable(countFac, [{v=10}, {v=20}]) != 0 || ::refCalls != 0) throw "reference stub";
        class RefProbe {};
        if (CreateReferenceTable(countFac, [RefProbe()]) != 0 || ::refCalls != 1) throw "instance factory";
        if (ClearReferenceTable() != 0) throw "clear";
        local badCaught = false;
        try { CreateReferenceTable(function(o) { return null; }, [RefProbe()]); } catch (e) { badCaught = true; }
        if (!badCaught) throw "bad factory result accepted";
        local caught = false;
        try { SerializeRootTable("f", function(a) {}, function(a) {}); } catch (e) { caught = true; }
        if (!caught) throw "serialize accepted";
        caught = false;
        try { DeserializeRootTable("f", function(a) {}, function(a) {}, function(a) {}); } catch (e) { caught = true; }
        if (!caught) throw "deserialize accepted";
        local app = SQApp("App"), r = GetSavePathRoot();
        if (app.createDirectory(r + "/slot") != 0) throw "mkdir";
        local f = SQFile("w");
        if (f.open(r + "/slot/x.npf", 1, 0) != 0 || f.writeInteger(7) != 0) throw "write";
        f.close();
        if (FileDelete(r + "/slot/x.npf") != 0) throw "delete";
        if (FileDelete(r + "/slot/x.npf") != -1) throw "delete missing";
        caught = false;
        try { FileDelete(r + "/../escape"); } catch (e) { caught = true; }
        if (!caught) throw "unsafe delete accepted";
        suspend();
        """
        let session = try ScriptSession(script: NutScript(Data(source.utf8)), saveRoot: root)
        XCTAssertEqual(try session.step(), .suspended)
        XCTAssertEqual(try session.step(), .finished)
    }
    func testFileOpensArchivedResourcesReadOnly() throws {
        let root = FileManager.default.temporaryDirectory.appendingPathComponent(UUID().uuidString)
        try FileManager.default.createDirectory(at: root, withIntermediateDirectories: true)
        defer { try? FileManager.default.removeItem(at: root) }
        let voice = Data([0x52, 0x49, 0x46, 0x46, 0x00, 0x01, 0x02, 0x03])
        let entries = [("setting.ini", Data("[Init]\nSCREEN_WIDTH=1024\nSCREEN_HEIGHT=576\n".utf8)), ("media/vc/sample.ogg", voice)]
        try npkFixture(entries).write(to: root.appendingPathComponent("test.npk"))
        let source = """
        local f = SQFile("voice");
        if (f.open("media/vc/sample.ogg", 0, 0) != 0) throw "resource open failed";
        if (f.getFileSize() != 8) throw "resource size differs";
        f.close();
        if (f.open("media/vc/missing.ogg", 0, 0) != -1) throw "missing resource reported present";
        local w = SQFile("write");
        local caught = false;
        try { w.open("media/vc/sample.ogg", 1, 0); } catch (e) { caught = true; }
        if (!caught) throw "resource write accepted";
        """
        let saveRoot = FileManager.default.temporaryDirectory.appendingPathComponent(UUID().uuidString)
        defer { try? FileManager.default.removeItem(at: saveRoot) }
        XCTAssertEqual(try ScriptSession(script: NutScript(Data(source.utf8)), files: GameFiles(root: root), saveRoot: saveRoot).step(), .finished)
    }
    func testAudioUsesVerifiedResourceAndNativePlayback() throws {
        // TOTONO_SILENT never starts playback, so this test needs a real audio device.
        try XCTSkipIf(ProcessInfo.processInfo.environment["TOTONO_SILENT"] != nil, "Needs real audio playback; TOTONO_SILENT is set")
        let root = FileManager.default.temporaryDirectory.appendingPathComponent(UUID().uuidString)
        try FileManager.default.createDirectory(at: root, withIntermediateDirectories: true)
        defer { try? FileManager.default.removeItem(at: root) }
        // Silent PCM WAV generated here, half a second, mono, 8000 Hz.
        var wav = Data("RIFF".utf8); wav.appendLE(UInt32(8036)); wav.append(Data("WAVEfmt ".utf8))
        wav.appendLE(UInt32(16)); wav.appendLE(UInt16(1)); wav.appendLE(UInt16(1))
        wav.appendLE(UInt32(8000)); wav.appendLE(UInt32(16000)); wav.appendLE(UInt16(2)); wav.appendLE(UInt16(16))
        wav.append(Data("data".utf8)); wav.appendLE(UInt32(8000)); wav.append(Data(repeating: 0, count: 8000))
        let entries = [("setting.ini", Data("[Init]\nSCREEN_WIDTH=1024\nSCREEN_HEIGHT=576\n".utf8)), ("media/silence.wav", wav)]
        try npkFixture(entries).write(to: root.appendingPathComponent("test.npk"))
        let source = """
        local s = SQSound("test"); s.setTimeScale(1); s.setType(0);
        if (s.load("media/silence.wav") != 0) throw "load failed";
        if (s.getTotalTime() != 500) throw "wrong duration";
        s.setVolume(0, 0, 0); s.setPan(0.25, 0, 0);
        if (s.getVolume() != 0 || s.getPan() != 0.25) throw "audio properties lost";
        s.setLoop(1, 0, 0); s.play();
        if (!s.isPlaying()) throw "not playing";
        s.pause(); if (!s.isPaused() || s.isPlaying()) throw "pause failed";
        s.onResume(); if (!s.isPlaying()) throw "resume failed";
        s.stop(); if (s.isPlaying() || s.isPaused() || s.getDurationTime() != 0) throw "stop failed";
        s.setLoop(-1, 10, 30); s.play(); suspend();
        if (!s.isPlaying() || s.getDurationTime() > 100) throw "segment loop failed";
        s.setVolume(1, 0, 0); s.setVolume(0, 300, 0); suspend();
        if (!s.isPlaying()) throw "fade stopped before its endpoint";
        suspend();
        if (s.isPlaying()) throw "faded loop never stopped";
        """
        let session = try ScriptSession(script: NutScript(Data(source.utf8)), files: GameFiles(root: root))
        XCTAssertEqual(try session.step(), .suspended)
        RunLoop.main.run(until: Date().addingTimeInterval(0.12))
        XCTAssertEqual(try session.step(), .suspended)
        XCTAssertEqual(try session.step(elapsed: 0.15), .suspended)
        XCTAssertEqual(try session.step(elapsed: 0.15), .finished)
        try npkFixture([entries[0]]).write(to: root.appendingPathComponent("test.npk"))
        try npkFixture([entries[1]], badHash: true).write(to: root.appendingPathComponent("audio.npk"))
        XCTAssertThrowsError(try ScriptSession(script: NutScript(Data("SQSound(\"test\").load(\"media/silence.wav\");".utf8)), files: GameFiles(root: root)).step()) {
            XCTAssertTrue(String(describing: $0).contains("SHA-256"), String(describing: $0))
        }
    }
    // Restoring a save replays the stored seek position, which may be negative (unset) or past the end.
    func testSoundSeekClampsToTheLoadedStream() throws {
        let root = FileManager.default.temporaryDirectory.appendingPathComponent(UUID().uuidString)
        try FileManager.default.createDirectory(at: root, withIntermediateDirectories: true)
        defer { try? FileManager.default.removeItem(at: root) }
        var wav = Data("RIFF".utf8); wav.appendLE(UInt32(8036)); wav.append(Data("WAVEfmt ".utf8))
        wav.appendLE(UInt32(16)); wav.appendLE(UInt16(1)); wav.appendLE(UInt16(1))
        wav.appendLE(UInt32(8000)); wav.appendLE(UInt32(16000)); wav.appendLE(UInt16(2)); wav.appendLE(UInt16(16))
        wav.append(Data("data".utf8)); wav.appendLE(UInt32(8000)); wav.append(Data(repeating: 0, count: 8000))
        try npkFixture([("setting.ini", Data("[Init]\nSCREEN_WIDTH=1024\nSCREEN_HEIGHT=576\n".utf8)), ("media/silence.wav", wav)]).write(to: root.appendingPathComponent("test.npk"))
        let source = """
        local s = SQSound("seeker");
        if (s.load("media/silence.wav") != 0) throw "load failed";
        s.seek(200); if (s.getDurationTime() != 200) throw "in-range seek lost";
        s.seek(-1); if (s.getDurationTime() != 0) throw "negative seek not clamped to the start";
        s.seek(999999); if (s.getDurationTime() != 500) throw "past-the-end seek not clamped to the end";
        local caught = false;
        try { s.seek(1.5); } catch (e) { caught = true; }
        if (!caught) throw "float seek accepted";
        """
        XCTAssertEqual(try ScriptSession(script: NutScript(Data(source.utf8)), files: GameFiles(root: root)).step(), .finished)
    }
    // CNutText.setFadeTimer forwards to SQText when a save is restored.
    func testTextFadeTimerRestoresProgress() throws {
        let session = try ScriptSession(script: NutScript(Data("""
        local text = SQText("fade");
        text.fade(0, 1000, 0); text.setFadeTimer(250);
        if (text.getFadeTimer() != 250 || text.getFade() != 0.75) throw "timer restore";
        foreach (bad in [-1, 1e309]) {
            local caught = false;
            try { text.setFadeTimer(bad); } catch (e) { caught = true; }
            if (!caught || text.getFadeTimer() != 250) throw "bad timer accepted or state changed";
        }
        text.setFadeTimer(5000);
        if (text.getFadeTimer() != 1000 || text.isFading() || text.getFade() != 0) throw "timer not clamped to the fade end";
        """.utf8)))
        XCTAssertEqual(try session.step(), .finished)
    }
    // Saving and restoring queries and replays every action timer on every native display object.
    func testActionTimerFallbacksExistOnAllDisplayClasses() throws {
        let session = try ScriptSession(script: NutScript(Data("""
        foreach (name in ["SQSprite", "SQText", "SQSpriteMask", "SQSpriteRenderTarget"]) {
            local o = ::getroottable()[name]("timers");
            foreach (kind in ["Move", "Scale", "Rotate", "Color", "Shake", "Transition", "Spline", "Bezier"]) {
                local getter = "get" + kind + "Timer", setter = "set" + kind + "Timer";
                if (!(getter in o) || !(setter in o)) throw name + " lacks " + kind + " timer";
            }
            if (o.getMoveTimer() != 0 || o.getShakeTimer() != 0) throw name + " timer default";
        }
        """.utf8)))
        XCTAssertEqual(try session.step(), .finished)
    }
    // The game's load error handler calls print(error); a missing global would hide the real error.
    func testPrintGlobalAcceptsAnyValue() throws {
        let session = try ScriptSession(script: NutScript(Data("""
        print("text"); print(5); print(1.5); print(null); print([1]); print({});
        """.utf8)))
        XCTAssertEqual(try session.step(), .finished)
    }
}
