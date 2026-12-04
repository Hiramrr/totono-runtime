import XCTest
import CoreGraphics
import ImageIO
import AVFoundation
@testable import Core

final class VisualTests: XCTestCase {
    private func bytes(_ image: CGImage) throws -> [UInt8] {
        var rgba = [UInt8](repeating: 0, count: image.width * image.height * 4)
        let context = try XCTUnwrap(CGContext(data: &rgba, width: image.width, height: image.height, bitsPerComponent: 8, bytesPerRow: image.width * 4, space: CGColorSpace(name: CGColorSpace.sRGB)!, bitmapInfo: CGImageAlphaInfo.premultipliedLast.rawValue))
        context.draw(image, in: CGRect(x: 0, y: 0, width: image.width, height: image.height))
        return rgba
    }
    private func fixture() throws -> URL {
        let root = FileManager.default.temporaryDirectory.appendingPathComponent(UUID().uuidString)
        try FileManager.default.createDirectory(at: root, withIntermediateDirectories: true)
        var rgba = [UInt8](repeating: 255, count: 32 * 32 * 4)
        for y in 0..<32 { for x in 0..<32 {
            let i = (y * 32 + x) * 4
            rgba[i] = UInt8(x * 8); rgba[i + 1] = UInt8(y * 8); rgba[i + 2] = x < 16 ? 0 : 255
        } }
        let context = try XCTUnwrap(CGContext(data: &rgba, width: 32, height: 32, bitsPerComponent: 8, bytesPerRow: 128, space: CGColorSpace(name: CGColorSpace.sRGB)!, bitmapInfo: CGImageAlphaInfo.premultipliedLast.rawValue))
        let png = NSMutableData()
        let destination = try XCTUnwrap(CGImageDestinationCreateWithData(png, "public.png" as CFString, 1, nil))
        CGImageDestinationAddImage(destination, try XCTUnwrap(context.makeImage()), nil)
        XCTAssertTrue(CGImageDestinationFinalize(destination))
        try npkFixture([("setting.ini", Data("[Init]\nSCREEN_WIDTH=128\nSCREEN_HEIGHT=128\n".utf8)), ("media/gradient.png", png as Data)]).write(to: root.appendingPathComponent("test.npk"))
        return root
    }
    private func session(_ source: String, files: GameFiles? = nil, save: URL? = nil) throws -> ScriptSession {
        try ScriptSession(script: NutScript(Data(source.utf8)), files: files, saveRoot: save)
    }
    private var font: String {
        "local app=SQApp(\"App\"); app.loadSystemFont(\"body\", \"ＭＳ Ｐゴシック\", 24, 400, 10, 0, 0);"
    }
    func testPixelEffectsChangePixelsAndTimersResume() throws {
        let root = try fixture(); defer { try? FileManager.default.removeItem(at: root) }
        let files = try GameFiles(root: root)
        for call in ["setColorBalance(0.2,0,0,0,0)", "setColorHue(0.25,0,0)", "setColorSaturation(-1,0,0)", "setColorBrightness(0.2,0,0)", "setColorGlow(0.5,0,0)", "setColorLevel(0.2,0.8,1,0,0)", "setRipple(16,16,8,4,0,0,0)", "setRaster(0,8,4,0,0,0)", "setLens(16,16,2,16,0,0)", "setRadialBlur(16,16,0,3,0,0)", "setDirectionalBlur(1,0,0,8,0,0)", "setDither(1,0,0,\"null\")", "setDisplacementMap(\"media/gradient.png\")"] {
            let s = try session("local s=SQSprite(\"s\");s.create(\"media/gradient.png\",0,0,-1,-1);suspend();s.\(call);suspend();", files: files)
            XCTAssertEqual(try s.step(elapsed: 0), .suspended)
            let before = try bytes(s.render(width: 32, height: 32))
            XCTAssertEqual(try s.step(elapsed: 0), .suspended)
            XCTAssertNotEqual(try bytes(s.render(width: 32, height: 32)), before, call)
        }
        let s = try session("""
        local s=SQSprite("s");
        s.createColor(8,8,0,0,0);
        s.setColorBrightness(1,1000,0);
        suspend();
        
        if(s.getColorBrightnessTimer()!=500 || s.getColorBrightness()!=0.5)throw "effect timer";
        
        s.setColorBrightnessTimer(1000);
        if(s.getColorBrightness()!=1)throw "seek";
        
        suspend();
        
        """)
        XCTAssertEqual(try s.step(elapsed: 0), .suspended)
        XCTAssertEqual(try s.step(elapsed: 0.5), .suspended)
        XCTAssertEqual(Array(try bytes(s.render(width: 8, height: 8)).prefix(4)), [255,255,255,255])
    }
    func testTextureScrollWrapsAndVertexMovesWarpTheTexture() throws {
        let root = try fixture(); defer { try? FileManager.default.removeItem(at: root) }
        let s = try session("""
        local s=SQSprite("s");
        s.create("media/gradient.png",0,0,-1,-1);
        s.setTextureFiltering(0);
        suspend();
        
        s.scroll(16,0,0,0);
        suspend();
        s.scroll(0,0,0,0);
        s.moveVertex(1,-16,8,0,0);
        suspend();
        
        """, files: GameFiles(root: root))
        XCTAssertEqual(try s.step(elapsed: 0), .suspended)
        let original = try bytes(s.render(width: 32, height: 32))
        XCTAssertEqual(try s.step(elapsed: 0), .suspended)
        let scroll = try bytes(s.render(width: 32, height: 32))
        for x in [2,8,18,24] {
            let a = (16 * 32 + x) * 4, b = (16 * 32 + (x + 16) % 32) * 4
            XCTAssertEqual(Array(scroll[a..<a+4]), Array(original[b..<b+4]))
        }
        XCTAssertEqual(try s.step(elapsed: 0), .suspended)
        let warp = try bytes(s.render(width: 32, height: 32))
        XCTAssertNotEqual(warp, original)
        XCTAssertLessThan(warp.filter { $0 != 0 }.count, original.filter { $0 != 0 }.count)
    }
    func testSplitActionsSeparateFacesDeterministically() throws {
        let source = """
        local s=SQSprite("s");
        s.createColor(32,32,1,0,0);
        s.move(40,40,0,0);
        s.splitFace(2,2,0,13,1);
        
        s.pushSplitAction({time=1000,vel={center={x=16,y=16,z=0},dist_min=20,dist_max=20},ang_vel={dir={x=0,y=0,z=1},dist_min=45,dist_max=45}});
        
        s.beginSplitAction(0,1,1000,0,0);
        suspend();
        suspend();
        
        """
        let a = try session(source), b = try session(source)
        XCTAssertEqual(try a.step(elapsed: 0), .suspended); XCTAssertEqual(try b.step(elapsed: 0), .suspended)
        let before = try bytes(a.render(width: 128, height: 128))
        XCTAssertEqual(try a.step(elapsed: 0.5), .suspended); XCTAssertEqual(try b.step(elapsed: 0.5), .suspended)
        let after = try bytes(a.render(width: 128, height: 128))
        XCTAssertNotEqual(before, after)
        XCTAssertEqual(after, try bytes(b.render(width: 128, height: 128)))
    }
    func testPerspectiveCameraMovementRotationAndClipping() throws {
        let root = try fixture(); defer { try? FileManager.default.removeItem(at: root) }
        let s = try session("""
        local c=SQCamera("c");
        c.create(60,1,1,2000);
        c.move3D(0,0,-100);
        
        local s=SQSprite("s");
        s.createColor(32,32,1,1,1);
        s.move(48,48,0,0);
        s.setCamera("c",0,60);
        suspend();
        
        c.move3D(0,0,-200,1000,0);
        suspend();
        suspend();
        
        c.setMoveTimer(1000);
        s.rotate(0,60,0,0,0);
        suspend();
        
        s.move3D(48,48,-300,0,0);
        suspend();
        
        """, files: GameFiles(root: root))
        XCTAssertEqual(try s.step(elapsed: 0), .suspended)
        let first = try bytes(s.render(width: 128, height: 128)).filter { $0 > 0 }.count
        XCTAssertEqual(try s.step(elapsed: 0), .suspended)
        XCTAssertEqual(try s.step(elapsed: 0.5), .suspended)
        let farther = try bytes(s.render(width: 128, height: 128)).filter { $0 > 0 }.count
        XCTAssertGreaterThan(first, farther); XCTAssertGreaterThan(farther, 0)
        XCTAssertEqual(try s.step(elapsed: 0), .suspended)
        let rotated = try bytes(s.render(width: 128, height: 128)).filter { $0 > 0 }.count
        XCTAssertLessThan(rotated, farther)
        XCTAssertEqual(try s.step(elapsed: 0), .suspended)
        XCTAssertTrue(try bytes(s.render(width: 128, height: 128)).allSatisfy { $0 == 0 })
    }
    func testRubyCharacterColoursAndTextEffectsRender() throws {
        let s = try session(font + """
        local t=SQText("t");
        t.setFont("body");
        t.setField(128,80,0);
        t.create("漢字AB");
        suspend();
        
        t.create("#漢字{かんじ}#AB");
        t.setCharacterColor(2,-1,1,0,0,0,0);
        t.setRubyColor(0,-1,0,0,1,0,0);
        suspend();
        
        t.setColorBrightness(0.2,0,0);
        t.rotate(0,0,15,0,0);
        t.transition(1,0,0,"null",1000,0);
        suspend();
        suspend();
        
        """)
        XCTAssertEqual(try s.step(elapsed: 0), .suspended)
        let plain = try bytes(s.render(width: 128, height: 96))
        XCTAssertEqual(try s.step(elapsed: 0), .suspended)
        let ruby = try bytes(s.render(width: 128, height: 96))
        XCTAssertNotEqual(ruby, plain)
        // Explicit types keep the type checker fast on slower CI machines.
        func channel(_ i: Int) -> Int { Int(ruby[i]) }
        let pixels: StrideTo<Int> = stride(from: 0, to: ruby.count, by: 4)
        XCTAssertTrue(pixels.contains { (i: Int) -> Bool in
            let r: Int = channel(i), g: Int = channel(i + 1), b: Int = channel(i + 2)
            return r > g + 20 && r > b + 20
        })
        XCTAssertTrue(pixels.contains { (i: Int) -> Bool in channel(i + 2) > channel(i) + 20 })
        XCTAssertEqual(try s.step(elapsed: 0), .suspended)
        XCTAssertEqual(try s.step(elapsed: 1), .suspended)
        XCTAssertTrue(try bytes(s.render(width: 128, height: 96)).allSatisfy { $0 == 0 })
    }
    func testCustomShaderNamedCopyAndTextSurface() throws {
        let root = try fixture(); defer { try? FileManager.default.removeItem(at: root) }
        let s = try session(font + """
        local s=SQSprite("source");
        s.create("media/gradient.png",0,0,-1,-1);
        
        local target=SQSpriteRenderTarget("copy");
        target.create(32,32,0);
        target.setCopyTarget("source");
        target.move(32,0,0,0);
        target.createCustomEffect("shader/posteffect/psnegaposi.cso",0);
        target.setCustomEffectParameter([1]);
        
        local text=SQText("t");
        text.setFont("body");
        text.create("A");
        text.setField(32,32,0);
        text.setSurface("copy");
        suspend();
        
        """, files: GameFiles(root: root))
        XCTAssertEqual(try s.step(elapsed: 0), .suspended)
        let rgba = try bytes(s.render(width: 64, height: 64))
        let a = (27 * 64 + 24) * 4, b = (27 * 64 + 56) * 4
        XCTAssertEqual(Int(rgba[a]) + Int(rgba[b]), 255, accuracy: 2)
        let unknown = try session("local t=SQSpriteRenderTarget(\"t\");t.createCustomEffect(\"arbitrary.cso\",0);")
        XCTAssertThrowsError(try unknown.step())
    }
    func testVisualStateRoundtripPreservesNativeActions() throws {
        let root = try fixture(); defer { try? FileManager.default.removeItem(at: root) }
        let files = try GameFiles(root: root), save = root.appendingPathComponent("save")
        try FileManager.default.createDirectory(at: save, withIntermediateDirectories: true)
        let writer = try session(font + """
        ::s <- SQSprite("s");
        s.create("media/gradient.png",0,0,-1,-1);
        s.setColorHue(0.25,1000,0);
        s.setColorHueTimer(500);
        s.scroll(8,0,0,0);
        s.moveVertex(1,-4,4,0,0);
        s.splitFace(2,2,0,7,1);
        s.beginSplitAction(0,1,1000,0,0);
        s.setSplitActionTimer(250);
        
        ::c <- SQCamera("c");
        c.create(60,1,1,2000);
        c.move3D(0,0,-100);
        c.move3D(0,0,-200,1000,0);
        c.setMoveTimer(500);
        
        ::t <- SQText("t");
        t.setFont("body");
        t.setField(100,64,0);
        t.create("#漢字{かんじ}#A");
        t.setCharacterColor(2,-1,1,0,0,1000,0);
        t.setColorBrightness(0.2,1000,0);
        t.setColorBrightnessTimer(500);
        
        local f=SQFile("frames"),path=GetSavePathRoot()+"/frames.npf";
        if(f.open(path,1,1)!=0)throw "open";
        SerializeRootTable("frames",function(o){},function(o){});
        f.close();
        suspend();
        
        """, files: files, save: save)
        XCTAssertEqual(try writer.step(elapsed: 0), .suspended)
        let image = try bytes(writer.render(width: 128, height: 128))
        let reader = try session(font + """
        local f=SQFile("frames"),path=GetSavePathRoot()+"/frames.npf";
        if(f.open(path,0,1)!=0)throw "open";
        DeserializeRootTable("frames",function(){throw "unexpected callback";
        },function(o){},function(o){});
        f.close();
        
        if(s.getColorHueTimer()!=500 || s.getColorHue()!=0.125 || s.getSplitActionTimer()!=250 || c.getMoveTimer()!=500 || t.getColorBrightnessTimer()!=500)throw "native state";
        
        suspend();
        
        """, files: files, save: save)
        XCTAssertEqual(try reader.step(elapsed: 0), .suspended)
        XCTAssertTrue(try bytes(reader.render(width: 128, height: 128)) == image, "restored rendering differs")
    }
    func testMotionTrailsDrawOldPositionsForSpritesAndText() throws {
        for setup in ["local s=SQSprite(\"s\");s.createColor(12,12,1,0,0);", font + "local s=SQText(\"t\");s.setFont(\"body\");s.setField(40,40,0);s.create(\"A\");"] {
            let s = try session(setup + "s.setBlur(1,3,0.5,1,1);suspend();s.move(48,0,0,0);suspend();s.setBlur(0,0,0,0,0);suspend();")
            XCTAssertEqual(try s.step(elapsed: 0), .suspended)
            let before = try bytes(s.render(width: 96, height: 48))
            XCTAssertTrue(before.contains { $0 > 0 })
            XCTAssertEqual(try s.step(elapsed: 0.02), .suspended)
            let trail = try bytes(s.render(width: 96, height: 48))
            XCTAssertTrue((0..<48).contains { y in (0..<32).contains { x in trail[(y*96+x)*4+3] > 0 } })
            XCTAssertEqual(try s.step(elapsed: 0), .suspended)
            let clear = try bytes(s.render(width: 96, height: 48))
            XCTAssertFalse((0..<48).contains { y in (0..<32).contains { x in clear[(y*96+x)*4+3] > 0 } })
        }
    }
    func testTransparentLayersLeaveTheFrameAloneAndFadeBackIn() throws {
        let background = "local b=SQSprite(\"b\");b.createColor(64,48,0.25,0.5,0.75);"
        let layers = [
            "local s=SQSprite(\"s\");s.createColor(24,16,1,0,0);s.move(8,8,0,0);",
            font + "local s=SQText(\"s\");s.setFont(\"body\");s.setField(64,48,0);s.create(\"AB\");",
            // Additive blending would still lighten the frame if a zero-alpha layer were drawn wrongly.
            "local s=SQSprite(\"s\");s.createColor(24,16,1,1,1);s.setBlendMode(2);",
        ]
        for layer in layers {
            let plain = try session(background + "suspend();")
            XCTAssertEqual(try plain.step(elapsed: 0), .suspended)
            let expected = try bytes(plain.render(width: 64, height: 48))
            let s = try session(background + layer + "s.fade(0,0,0);suspend();s.fade(1,1000,0);suspend();suspend();")
            XCTAssertEqual(try s.step(elapsed: 0), .suspended)
            XCTAssertEqual(try bytes(s.render(width: 64, height: 48)), expected, layer)
            XCTAssertEqual(try s.step(elapsed: 0), .suspended)
            XCTAssertEqual(try bytes(s.render(width: 64, height: 48)), expected, "a fade that has not started yet stays invisible")
            XCTAssertEqual(try s.step(elapsed: 1), .suspended)
            XCTAssertNotEqual(try bytes(s.render(width: 64, height: 48)), expected, "faded back in: \(layer)")
        }
    }
    /// A short solid-colour H.264 clip, the shape of a movie converted on a Mac and copied to an iPad.
    private func writeMovie(to url: URL, width: Int = 32, height: Int = 16, frames: Int = 6) throws {
        let writer = try AVAssetWriter(outputURL: url, fileType: .mp4)
        let input = AVAssetWriterInput(mediaType: .video, outputSettings: [AVVideoCodecKey: AVVideoCodecType.h264, AVVideoWidthKey: width, AVVideoHeightKey: height])
        let adaptor = AVAssetWriterInputPixelBufferAdaptor(assetWriterInput: input, sourcePixelBufferAttributes: [kCVPixelBufferPixelFormatTypeKey as String: kCVPixelFormatType_32BGRA, kCVPixelBufferWidthKey as String: width, kCVPixelBufferHeightKey as String: height])
        writer.add(input)
        XCTAssertTrue(writer.startWriting()); writer.startSession(atSourceTime: .zero)
        for frame in 0..<frames {
            while !input.isReadyForMoreMediaData { Thread.sleep(forTimeInterval: 0.01) }
            var buffer: CVPixelBuffer?
            XCTAssertEqual(CVPixelBufferPoolCreatePixelBuffer(nil, try XCTUnwrap(adaptor.pixelBufferPool), &buffer), kCVReturnSuccess)
            let pixels = try XCTUnwrap(buffer)
            CVPixelBufferLockBaseAddress(pixels, [])
            memset(CVPixelBufferGetBaseAddress(pixels), 200, CVPixelBufferGetBytesPerRow(pixels) * height)
            CVPixelBufferUnlockBaseAddress(pixels, [])
            XCTAssertTrue(adaptor.append(pixels, withPresentationTime: CMTime(value: CMTimeValue(frame), timescale: 30)))
        }
        input.markAsFinished()
        let done = expectation(description: "movie written")
        writer.finishWriting { done.fulfill() }
        wait(for: [done], timeout: 10)
        XCTAssertEqual(writer.status, .completed, String(describing: writer.error))
    }
    func testConvertedMovieOpensWithoutTheOriginalArchive() throws {
        // Only setting.ini: the archive that held the WMV is absent, as on an iPad given just the Movies folder.
        let root = try fixture(), movies = root.appendingPathComponent("Movies"); defer { try? FileManager.default.removeItem(at: root) }
        try FileManager.default.createDirectory(at: movies, withIntermediateDirectories: true)
        try writeMovie(to: movies.appendingPathComponent("opening.mp4"))
        let files = try GameFiles(root: root)
        let s = try ScriptSession(script: NutScript(Data("""
        local m = SQSprite("movie");
        m.createMovie("Media\\\\DX\\\\Opening.WMV", 0);
        m.getSize();
        if (SQMATH_RET_1 != 32 || SQMATH_RET_2 != 16) throw "movie size " + SQMATH_RET_1 + "x" + SQMATH_RET_2;
        if (m.getDurationTime() <= 0) throw "movie duration";
        local missing = false;
        try { m.createMovie("media/dx/absent.wmv", 0); } catch (e) { missing = true; }
        if (!missing) throw "a movie with neither a converted copy nor an original was accepted";
        local unsafe = false;
        try { SQSprite("x").createMovie("media/../opening.wmv", 0); } catch (e) { unsafe = true; }
        if (!unsafe) throw "unsafe movie path accepted";
        """.utf8)), files: files, movieRoot: movies)
        XCTAssertEqual(try s.step(elapsed: 0), .finished)
    }
    func testBlendModesUseTheSourceAndDestinationColours() throws {
        for pair in [(3,64), (8,255), (10,64), (14,191), (15,191), (16,255)] {
            let s = try session("local b=SQSprite(\"b\");b.createColor(4,4,0.75,0.75,0.75);local s=SQSprite(\"s\");s.createColor(4,4,0.5,0.5,0.5);s.setBlendMode(\(pair.0));suspend();")
            XCTAssertEqual(try s.step(elapsed: 0), .suspended)
            let colour = try bytes(s.render(width: 4, height: 4))
            let expected = pair.1
            XCTAssertEqual(Double(colour[0]), Double(expected), accuracy: 2, "blend \(pair.0)")
            XCTAssertEqual(colour[3], 255)
        }
    }
    func testSceneEffectAndCameraTimelineUseTheirTimers() throws {
        let root = try fixture(); defer { try? FileManager.default.removeItem(at: root) }
        let s = try session("""
        local scene=SQScene("Scene"),s=SQSprite("s"),c=SQCamera("c");
        s.create("media/gradient.png",0,0,-1,-1);
        scene.setRadialBlur(16,16,3,1000,0);
        c.create(60,1,1,2000);
        c.setTimeline({x=0,y=0,z=-100},{x=0,y=0,z=0},60,0,0);
        c.setTimeline({x=20,y=10,z=-200},{x=0,y=30,z=0},45,1000,0);
        c.beginTimeline(1000,0);
        suspend();
        if(scene.getRadialBlurPowerTimer()!=500)throw "scene timer";
        c.getMove();
        if(SQMATH_RET_1!=10 || SQMATH_RET_3!= -150 || c.getFov()!=52.5)throw "timeline";
        c.move3D(30,0,-100,1000,0);
        if(!c.isMoving())throw "camera motion flag";
        suspend();
        scene.setEnable(0);
        suspend();
        """, files: GameFiles(root: root))
        XCTAssertEqual(try s.step(elapsed: 0), .suspended)
        let before = try bytes(s.render(width: 32, height: 32))
        XCTAssertEqual(try s.step(elapsed: 0.5), .suspended)
        XCTAssertTrue(before != (try bytes(s.render(width: 32, height: 32))))
        XCTAssertEqual(try s.step(elapsed: 0), .suspended)
        XCTAssertTrue(before == (try bytes(s.render(width: 32, height: 32))))
    }
    func testLegacyTNF2SnapshotsStillLoad() throws {
        let root = FileManager.default.temporaryDirectory.appendingPathComponent(UUID().uuidString)
        try FileManager.default.createDirectory(at: root, withIntermediateDirectories: true)
        defer { try? FileManager.default.removeItem(at: root) }
        let writer = try session("""
        ::note <- 42;
        local f=SQFile("frames");
        if(f.open(GetSavePathRoot()+"/old.npf",1,1)!=0)throw "open";
        SerializeRootTable("frames",function(o){},function(o){});
        f.close();
        """, save: root)
        XCTAssertEqual(try writer.step(), .finished)
        let path = root.appendingPathComponent("old.npf")
        var raw = try mwcfDecode(Data(contentsOf: path))
        func word(_ at: Int) -> Int { (0..<4).reduce(0) { $0 | Int(raw[at+$1]) << ($1*8) } }
        let end = 16 + word(8)*4 + word(12) + word(4)
        raw = Data(raw.prefix(end));raw[3] = UInt8(ascii: "2")
        try raw.write(to: path)
        let reader = try session("""
        local f=SQFile("frames");
        if(f.open(GetSavePathRoot()+"/old.npf",0,1)!=0)throw "open";
        DeserializeRootTable("frames",function(){throw "callback";},function(o){},function(o){});
        if(note!=42)throw "old state";
        f.close();
        """, save: root)
        XCTAssertEqual(try reader.step(), .finished)
    }
    func testNativeVisualSerializationRejectsTruncation() throws {
        let s = try session("""
        local s=SQSprite("s");
        s.createColor(8,8,1,0,0);
        s.setColorBrightness(1,1000,0);
        s.setColorBrightnessTimer(500);
        local saved=s.serialize();
        local caught=false;
        try {s.deserialize({visual=saved.visual.slice(0,-1)});}catch(e){caught=true;}
        if(!caught)throw "truncated state accepted";
        s.deserialize(saved);
        if(s.getColorBrightnessTimer()!=500)throw "native timer lost";
        suspend();
        """)
        XCTAssertEqual(try s.step(elapsed: 0), .suspended)
    }
    func testVisualGallery() throws {
        let root = try fixture(); defer { try? FileManager.default.removeItem(at: root) }
        let files = try GameFiles(root: root)
        let canvas = try XCTUnwrap(CGContext(data: nil, width: 512, height: 384, bitsPerComponent: 8, bytesPerRow: 0, space: CGColorSpace(name: CGColorSpace.sRGB)!, bitmapInfo: CGImageAlphaInfo.premultipliedLast.rawValue))
        let panels = [("Original", ""), ("Tono", "s.setColorHue(0.25,0,0);"), ("Ondas", "s.setRipple(16,16,6,4,0,0,0);"), ("Lente", "s.setLens(16,16,2,20,0,0);"), ("Textura", "s.scroll(12,8,0,0);"), ("Vertices", "s.moveVertex(1,-12,8,0,0);"), ("Division", "s.splitFace(3,3,0,7,1);s.beginSplitAction(0.5,0.5,0,0,0);"), ("Blur", "s.setRadialBlur(16,16,0,4,0,0);"), ("Dither", "s.setDither(1,0,0,\"null\");"), ("Camara", "local c=SQCamera(\"c\");c.create(60,1,1,1000);c.move3D(0,0,-100);s.setCamera(\"c\",0,60);s.move(48,48,0,0);s.rotate(0,45,15,0,0);"), ("Ruby", "s.setErase(1);local t=SQText(\"t\");t.setFont(\"body\");t.setField(120,64,0);t.create(\"#漢字{かんじ}#\");"), ("Caracter", "s.setErase(1);local t=SQText(\"t\");t.setFont(\"body\");t.setField(120,64,0);t.create(\"ABCD\");t.setCharacterColor(1,-1,1,0,0,0,0);")]
        for (i,panel) in panels.enumerated() {
            let source = font + "local bg=SQSprite(\"bg\");bg.createColor(128,128,0.13,0.13,0.13);bg.setPriority(-1);local s=SQSprite(\"s\");s.create(\"media/gradient.png\",0,0,-1,-1);s.scale(2.5,2.5,0,0);s.move(48,40,0,0);" + panel.1 + "local label=SQText(\"label\");label.setFont(\"body\");label.setField(128,32,0);label.move(0,94,0,0);label.create(\"\(panel.0)\");suspend();"
            let s = try session(source, files: files)
            XCTAssertEqual(try s.step(elapsed: 0), .suspended)
            let image = try s.render(width: 128, height: 128)
            canvas.draw(image, in: CGRect(x: (i%4)*128, y: 256-(i/4)*128, width: 128, height: 128))
        }
        let result = try XCTUnwrap(canvas.makeImage())
        XCTAssertTrue(try bytes(result).contains { $0 > 0 })
        if let path = ProcessInfo.processInfo.environment["TOTONO_VISUAL_PREVIEW"] {
            let destination = try XCTUnwrap(CGImageDestinationCreateWithURL(URL(fileURLWithPath: path) as CFURL, "public.png" as CFString, 1, nil))
            CGImageDestinationAddImage(destination, result, nil);XCTAssertTrue(CGImageDestinationFinalize(destination))
        }
    }

    func testSceneCameraProjectsThreeDimensionalPathsAndOrthoClips() throws {
        let root=try fixture();defer {try? FileManager.default.removeItem(at:root)}
        let s=try session("""
        local c=SQCamera("c"),s=SQSprite("s");
        c.createOrtho(128,128,1,200);
        c.move3D(0,0,-100);
        c.setSceneCamera();
        s.createColor(32,32,1,1,1);
        s.setBezier(48,48,0);
        s.setBezier(48,48,150);
        s.beginBezier(1000,0);
        suspend();
        s.setBezierTimer(1000);
        s.getMove();
        if(SQMATH_RET_3!=150)throw "path depth";
        suspend();
        """,files:GameFiles(root:root))
        XCTAssertEqual(try s.step(elapsed:0),.suspended)
        XCTAssertTrue(try bytes(s.render(width:128,height:128)).contains {$0>0})
        XCTAssertEqual(try s.step(elapsed:0),.suspended)
        XCTAssertTrue(try bytes(s.render(width:128,height:128)).allSatisfy {$0==0})
    }

}
