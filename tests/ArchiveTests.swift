import XCTest
@testable import Core

// All bytes in these fixtures are created here. No game data is included.
func npkFixture(_ files: [(String, Data)], badHash: Bool = false, compressed: Data? = nil) throws -> Data {
    let key = NPKArchive.profiles[0].1, iv = Data(repeating: 7, count: 16)
    let payloads = try files.map { try aes(compressed ?? $0.1, key: key, iv: iv, encrypt: true) }
    func table(start: Int) -> Data {
        var table = Data(), offset = start
        for (index, file) in files.enumerated() {
            let name = Data(file.0.utf8)
            table.appendLE(UInt8(0)); table.appendLE(UInt16(name.count)); table.append(name)
            table.appendLE(UInt32(file.1.count)); table.append(badHash ? Data(repeating: 0, count: 32) : file.1.sha256)
            table.appendLE(UInt32(1)); table.appendLE(UInt64(offset)); table.appendLE(UInt32(payloads[index].count))
            table.appendLE(UInt32(compressed?.count ?? file.1.count)); table.appendLE(UInt32(file.1.count)); offset += payloads[index].count
        }
        return table
    }
    let indexSize = try aes(table(start: 0), key: key, iv: iv, encrypt: true).count
    var header = Data("NPK3".utf8); header.appendLE(UInt32(1)); header.append(iv)
    header.appendLE(UInt32(files.count)); header.appendLE(UInt32(indexSize))
    header.append(try aes(table(start: 32 + indexSize), key: key, iv: iv, encrypt: true))
    for payload in payloads { header.append(payload) }
    return header
}

final class ArchiveTests: XCTestCase {
    var folder: URL!
    override func setUpWithError() throws {
        folder = FileManager.default.temporaryDirectory.appendingPathComponent(UUID().uuidString)
        try FileManager.default.createDirectory(at: folder, withIntermediateDirectories: true)
    }
    override func tearDownWithError() throws { try FileManager.default.removeItem(at: folder) }
    func archive(_ data: Data) throws -> NPKArchive {
        let url = folder.appendingPathComponent("test.npk"); try data.write(to: url)
        return try NPKArchive(url: url)
    }
    func testReadOnlyUnicodeAndHash() throws {
        let content = Data("synthetic content".utf8)
        let bytes = try npkFixture([("media/画像.txt", content)])
        let a = try archive(bytes)
        try FileManager.default.setAttributes([.posixPermissions: 0o444], ofItemAtPath: a.url.path)
        XCTAssertEqual(try a.read(a.entries[0]), content)
        XCTAssertEqual(try Data(contentsOf: a.url), bytes)
    }
    func testTransformedWebPRequiresOptInAndFullDecode() throws {
        // Generated 2x2 red image, no game content.
        let image = Data(base64Encoded: "UklGRjwAAABXRUJQVlA4IDAAAADQAQCdASoCAAIAAUAmJaACdLoB+AADsAD+8ut//NgVzXPv9//S4P0uD9Lg/9KQAAA=")!
        let url = folder.appendingPathComponent("cg-001.npk")
        try npkFixture([("media/cg/test.png", image)], badHash: true).write(to: url)
        let archive = try NPKArchive(url: url)
        XCTAssertThrowsError(try archive.read(archive.entries[0])) {
            XCTAssertTrue(String(describing: $0).contains("--allow-transformed-webp"), String(describing: $0))
        }
        XCTAssertEqual(try archive.read(archive.entries[0], allowTransformedWebP: true), image)
        let files = try GameFiles(root: folder, allowTransformedWebP: true)
        XCTAssertEqual(try files.read("media/cg/test.png"), image)
        XCTAssertEqual(files.transformedResources, ["media/cg/test.png"])
        var broken = image; broken[4] = 0
        XCTAssertFalse(NPKArchive.isDecodableWebP(broken))
        XCTAssertFalse(NPKArchive.isDecodableWebP(image.prefix(30)))
        try npkFixture([("media/script/test.nut", image)], badHash: true).write(to: url)
        let wrongKind = try NPKArchive(url: url)
        XCTAssertThrowsError(try wrongKind.read(wrongKind.entries[0], allowTransformedWebP: true))
    }
    func testFontMappingsUseVerifiedRelativePaths() throws {
        let url = folder.appendingPathComponent("test.npk")
        for value in ["[Font]\nFace=\"media/font/a.ttf\"\n", "[Font]\nFace=\"../a.ttf\"\n", "[Font]\nFace=\"a.ttf\"\nFace=\"b.ttf\"\n"] {
            try npkFixture([("setting.ini", Data(value.utf8))]).write(to: url)
            let files = try GameFiles(root: folder)
            if value.contains("media/font") { XCTAssertEqual(try files.fontFiles(), ["Face": "media/font/a.ttf"]) }
            else { XCTAssertThrowsError(try files.fontFiles()) }
        }
    }
    func testEmptyFile() throws {
        let a = try archive(npkFixture([("empty.txt", Data())]))
        XCTAssertEqual(try a.read(a.entries[0]), Data())
    }
    func testTruncatedHeadersAndIndex() throws {
        let bytes = try npkFixture([("test.txt", Data([1, 2, 3]))])
        for n in [0, 4, 31, 32, bytes.count - 1] { XCTAssertThrowsError(try archive(bytes.prefix(n))) }
    }
    func testUnknownVersionAndImpossibleIndex() throws {
        var bytes = try npkFixture([("test.txt", Data([1]))]); bytes[4] = 9
        XCTAssertThrowsError(try archive(bytes))
        bytes[4] = 1; bytes.replaceSubrange(28..<32, with: [255, 255, 255, 127])
        XCTAssertThrowsError(try archive(bytes))
    }
    func testWrongKey() throws {
        let a = try archive(npkFixture([("test.txt", Data([1]))]))
        XCTAssertThrowsError(try NPKArchive(url: a.url, customKey: Data(repeating: 0, count: 32)))
    }
    func testTamperedPayloadAndHash() throws {
        let bad = try archive(npkFixture([("test.txt", Data([1, 2, 3]))], badHash: true))
        XCTAssertThrowsError(try bad.read(bad.entries[0]))
        var bytes = try npkFixture([("test.txt", Data([1, 2, 3]))]); bytes[bytes.count - 1] ^= 0xff
        let a = try archive(bytes)
        XCTAssertThrowsError(try a.read(a.entries[0]))
    }
    func testDuplicateAndUnsafeEntryNames() throws {
        for names in [["../x"], ["/x"], ["a", "A"], ["C:\\x"]] {
            XCTAssertThrowsError(try archive(npkFixture(names.map { ($0, Data([1])) })))
        }
    }
    func testPatchPrecedenceAndImport() throws {
        let setting = Data("[Init]\nSCREEN_WIDTH=1024\nSCREEN_HEIGHT=576\n".utf8)
        try npkFixture([("setting.ini", setting), ("media/script/imported.nut", Data("Answer <- 42;\n".utf8))]).write(to: folder.appendingPathComponent("base.npk"))
        let patch = folder.appendingPathComponent("patch"); try FileManager.default.createDirectory(at: patch, withIntermediateDirectories: true)
        try npkFixture([("media/script/imported.nut", Data("Answer <- 43;\n".utf8))]).write(to: patch.appendingPathComponent("_base.npk"))
        let files = try GameFiles(root: folder)
        XCTAssertEqual(files.overrides, 1)
        try NutScript(Data("""
        Import("Media\\\\Script\\\\imported.nut");
        if (Answer != 43) { throw "wrong patch precedence"; }
        Answer = 0;
        IncludeFile("media/script/imported.nut");
        if (Answer != 43) { throw "include failed to execute in root"; }
        Answer = 0;
        Import("imported.nut");
        if (Answer != 43) { throw "relative import did not use script root"; }
        if (GetScreenWidth() != 1024 || GetScreenHeight() != 576) { throw "wrong dimensions"; }
        """.utf8)).probe(execute: true, files: files)
        XCTAssertThrowsError(try files.read("../setting.ini"))
        let session = try ScriptSession(script: NutScript(Data("""
        suspend();
        local child = newthread(function() {
            Import("media/script/imported.nut");
            if (GetScreenWidth() != 1024) throw "child lost native context";
            suspend();
            IncludeFile("media/script/imported.nut");
        });
        child.call();
        suspend();
        child.wakeup();
        if (Answer != 43) throw "resumed import failed";
        """.utf8)), files: files)
        XCTAssertEqual(try session.step(), .suspended)
        XCTAssertEqual(try session.step(), .suspended)
        XCTAssertEqual(try session.step(), .finished)
    }
    func testSCRPConstantsImportOriginalValuesAndRejectMalformedTrailers() throws {
        var data = Data(nutFixture().dropLast(4))
        let start = data.count
        data.appendLE(UInt32(3))
        func name(_ text: String) { data.appendLE(UInt16(text.utf8.count + 1)); data.append(contentsOf: text.utf8); data.append(0) }
        name("FixtureNumber"); data.appendLE(UInt32(0x05000002)); data.appendLE(Int32(-123))
        name("FixtureFloat"); data.appendLE(UInt32(0x05000004)); data.appendLE(Float(1.25).bitPattern)
        name("FixtureText"); data.appendLE(UInt32(0x08000010))
        let text = "á日本\\\"\n"
        data.appendLE(UInt32(text.utf8.count + 1)); data.append(contentsOf: text.utf8); data.append(0)
        XCTAssertEqual(try NutScript(data).constantCount, 3)
        try npkFixture([("constants.nut", data), ("setting.ini", Data("[Init]\nSCREEN_WIDTH=1024\nSCREEN_HEIGHT=576\n".utf8))]).write(to: folder.appendingPathComponent("base.npk"))
        try NutScript(Data("""
        Import("constants.nut");
        if (FixtureNumber != -123 || FixtureFloat != 1.25 || FixtureText != "á日本\\\\\\\"\\n") { throw "incorrect SCRP constants"; }
        Import("constants.nut");
        if (FixtureNumber != -123) { throw "repeat import lost constants"; }
        """.utf8)).probe(execute: true, files: GameFiles(root: folder))
        for end in start + 1..<data.count { XCTAssertThrowsError(try NutScript(data.prefix(end)), "truncated at \(end)") }
        var extra = data; extra.append(0); XCTAssertThrowsError(try NutScript(extra))
        var badType = data
        let typeOffset = start + 4 + 2 + "FixtureNumber".utf8.count + 1
        badType[typeOffset] = 255; XCTAssertThrowsError(try NutScript(badType))
    }
    func testCLIWithoutFilterListsAndVerifiesAllResources() throws {
        let url = folder.appendingPathComponent("base.npk")
        try npkFixture([("a.txt", Data([1])), ("b.txt", Data([2]))], badHash: true).write(to: url)
        // The product sits next to the test bundle, whatever --scratch-path or configuration built it.
        let products = Bundle(for: ArchiveTests.self).bundleURL.deletingLastPathComponent()
        func run(_ command: String) throws -> (Int32, Data) {
            let process = Process(), output = Pipe()
            process.executableURL = products.appendingPathComponent("Totono")
            process.arguments = [command, folder.path]
            process.standardOutput = output; process.standardError = FileHandle.nullDevice
            try process.run(); let data = output.fileHandleForReading.readDataToEndOfFile(); process.waitUntilExit()
            return (process.terminationStatus, data)
        }
        let list = try run("list")
        XCTAssertEqual(list.0, 0); XCTAssertEqual(String(decoding: list.1, as: UTF8.self), "a.txt\nb.txt\n")
        let verify = try run("verify")
        XCTAssertEqual(verify.0, 1)
        let report = try XCTUnwrap(JSONSerialization.jsonObject(with: verify.1) as? [String: Any])
        XCTAssertEqual(report["checked"] as? Int, 2); XCTAssertEqual(report["passed"] as? Int, 0)
    }
    func testZstdFrame() throws {
        // Zstandard frame for 1000 ASCII 'A' characters, produced independently by python-zstandard.
        let compressed = Data.fromHex("28b52ffd60e8024d00001041410100e32b8005")
        let content = Data(repeating: 65, count: 1000)
        let a = try archive(npkFixture([("synthetic.txt", content)], compressed: compressed))
        XCTAssertEqual(try a.read(a.entries[0]), content)
    }
}
