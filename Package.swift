// swift-tools-version: 5.9
// The code Windows and macOS share, for the Mac app. Windows builds with build.bat.
import PackageDescription

let package = Package(
    name: "Mica",
    platforms: [.macOS(.v14)],
    products: [
        .library(name: "MicaCore", targets: ["MicaCore"])
    ],
    targets: [
        .target(
            name: "MicaCore",
            path: "src/shared",
            publicHeadersPath: ".",
            linkerSettings: [.linkedLibrary("iconv"), .linkedLibrary("compression")]
        ),
        // swift run -c release check_shared | diff - tools/checks/shared/shared_golden.txt
        .executableTarget(
            name: "check_shared",
            dependencies: ["MicaCore"],
            path: "tools/checks/shared",
            exclude: ["check_shared.ps1", "portable_img.c", "shared_golden.txt"],
            cSettings: [.headerSearchPath("../../../src")]
        ),
    ],
    cLanguageStandard: .c11
)
