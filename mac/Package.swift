// swift-tools-version: 6.0
import PackageDescription

let package = Package(
    name: "MicaMac",
    platforms: [.macOS(.v14)],
    dependencies: [.package(path: "..")],
    targets: [
        .target(name: "MicaOCRProtocol", path: "OCRProtocol"),
        .executableTarget(
            name: "MicaOCRService",
            dependencies: ["MicaOCRProtocol"],
            path: "OCRService",
            exclude: ["Resources"],
            linkerSettings: [
                .linkedFramework("Foundation"), .linkedFramework("IOSurface"),
                .linkedFramework("CoreVideo"), .linkedFramework("Vision")
            ]
        ),
        .executableTarget(
            name: "Mica",
            dependencies: [.product(name: "MicaCore", package: "Mica"), "MicaOCRProtocol"],
            path: "Mica",
            exclude: ["Resources"],
            linkerSettings: [
                .linkedFramework("AppKit"), .linkedFramework("QuartzCore"),
                .linkedFramework("CoreVideo"), .linkedFramework("CoreGraphics"),
                .linkedFramework("ImageIO"), .linkedFramework("UniformTypeIdentifiers"),
                .linkedFramework("ScreenCaptureKit"), .linkedFramework("Carbon"),
                .linkedFramework("ServiceManagement"), .linkedFramework("IOSurface"),
                .linkedFramework("CoreText"), .linkedFramework("ApplicationServices"),
                .linkedFramework("AVFoundation"), .linkedFramework("CoreMedia"),
                .linkedFramework("AudioToolbox"), .linkedFramework("Security"),
                .linkedFramework("CryptoKit")
            ]
        ),
        .executableTarget(
            name: "MicaProbes",
            dependencies: [.product(name: "MicaCore", package: "Mica")],
            path: "Probes",
            linkerSettings: [
                .linkedFramework("AppKit"), .linkedFramework("QuartzCore"),
                .linkedFramework("ScreenCaptureKit"), .linkedFramework("Vision"),
                .linkedFramework("Carbon"), .linkedFramework("ApplicationServices"),
                .linkedFramework("CoreText"), .linkedFramework("ImageIO"),
                .linkedFramework("UniformTypeIdentifiers")
            ]
        ),
    ],
    swiftLanguageModes: [.v5]
)
