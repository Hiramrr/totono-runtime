// swift-tools-version: 6.0
import PackageDescription
let package = Package(
    name: "Totono",
    platforms: [.macOS("26.0"), .iOS("18.0")],
    products: [
        .executable(name: "Totono", targets: ["Totono"]),
        // The iPad app (ios/) links the engine through this product.
        .library(name: "TotonoCore", targets: ["Core"])
    ],
    targets: [
        .target(name: "Squirrel", path: "third_party/squirrel2", exclude: ["COPYRIGHT", "squirrel/Makefile", "squirrel/squirrel.dsp"], sources: ["squirrel", "sqstdlib"], publicHeadersPath: "include", cxxSettings: [.headerSearchPath("squirrel")]),
        // Zstandard 1.5.7, compiled from source so the same code builds for macOS and iOS without Homebrew.
        .target(name: "Zstd", path: "third_party/zstd", exclude: ["LICENSE"], sources: ["lib"], publicHeadersPath: "include", cSettings: [.define("ZSTD_DISABLE_ASM"), .define("XXH_NAMESPACE", to: "ZSTD_")]),
        .target(name: "Native", dependencies: ["Squirrel", "Zstd"], path: "src/Native", publicHeadersPath: "include", linkerSettings: [.linkedFramework("AVFoundation"), .linkedFramework("CoreMedia"), .linkedFramework("CoreVideo"), .linkedFramework("AppKit", .when(platforms: [.macOS])), .linkedFramework("UIKit", .when(platforms: [.iOS])), .linkedFramework("GameController")]),
        .target(name: "Core", dependencies: ["Native"], path: "src", exclude: ["Native", "Platform"]),
        .executableTarget(name: "Totono", dependencies: ["Core"], path: "src/Platform/macOS"),
        .testTarget(name: "CoreTests", dependencies: ["Core"], path: "tests")
    ],
    swiftLanguageModes: [.v5],
    cxxLanguageStandard: .cxx11
)
