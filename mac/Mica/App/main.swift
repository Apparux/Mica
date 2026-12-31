import AppKit

let args = CommandLine.arguments
#if !MICA_SELF_TEST
if args.dropFirst().contains(where: { $0.hasPrefix("--") && $0 != "--defaults-suite" && $0 != "--recheck" }) {
    FileHandle.standardError.write(Data("Unsupported option\n".utf8))
    exit(64)
}
#endif

MainActor.assumeIsolated {
    let app = NSApplication.shared
    app.setActivationPolicy(.accessory)
    #if MICA_SELF_TEST
    runSelfTests(app)
    #endif
    let delegate = AppDelegate()
    app.delegate = delegate
    withExtendedLifetime(delegate) { app.run() }
}
