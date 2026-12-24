import AppKit

let args = CommandLine.arguments
if let index = args.firstIndex(of: "--s0-export") {
    guard index + 2 == args.count else {
        FileHandle.standardError.write(Data("Usage: Mica --s0-export <path>\n".utf8))
        exit(1)
    }
    do {
        try S0AnnotationPreview.exportPNG(to: args[index + 1])
        exit(0)
    } catch {
        FileHandle.standardError.write(Data("Mica: \(error)\n".utf8))
        exit(1)
    }
}

MainActor.assumeIsolated {
    let app = NSApplication.shared
    let delegate = AppDelegate()
    app.setActivationPolicy(.accessory)
    app.delegate = delegate
    withExtendedLifetime(delegate) { app.run() }
}
