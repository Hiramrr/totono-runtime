// swift-tools-version: 6.0
import PackageDescription
let package = Package(
    name: "Totono",
    platforms: [.macOS("26.0")],
    products: [.executable(name: "Totono", targets: ["Totono"])],
    targets: [
        .target(name: "Squirrel", path: "third_party/squirrel2", exclude: ["COPYRIGHT", "squirrel/Makefile", "squirrel/squirrel.dsp"], sources: ["squirrel", "sqstdlib"], publicHeadersPath: "include", cxxSettings: [.headerSearchPath("squirrel")]),
        .target(name: "Native", dependencies: ["Squirrel"], path: "src/Native", publicHeadersPath: "include", cxxSettings: [.unsafeFlags(["-I/opt/homebrew/opt/zstd/include"])], linkerSettings: [.linkedFramework("AVFoundation"), .linkedFramework("AppKit"), .linkedFramework("GameController"), .unsafeFlags(["/opt/homebrew/opt/zstd/lib/libzstd.a"])]),
        .target(name: "Core", dependencies: ["Native"], path: "src", exclude: ["Native", "Platform"]),
        .executableTarget(name: "Totono", dependencies: ["Core"], path: "src/Platform/macOS"),
        .testTarget(name: "CoreTests", dependencies: ["Core"], path: "tests")
    ],
    swiftLanguageModes: [.v5],
    cxxLanguageStandard: .cxx11
)
