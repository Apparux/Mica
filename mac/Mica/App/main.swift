import AppKit

let args = CommandLine.arguments

MainActor.assumeIsolated {
    if let input = CliEntry.arguments(args) {
        if let first = input.first, first.hasPrefix("--"), !["--help", "--version"].contains(first) {
            FileHandle.standardError.write(Data("Unsupported option\n".utf8))
            exit(64)
        }
        CliApplication.run(input)
    }
    let app = NSApplication.shared
    app.setActivationPolicy(.accessory)
    #if MICA_SELF_TEST
    runSelfTests(app)
    #endif
    let delegate = AppDelegate()
    app.delegate = delegate
    withExtendedLifetime(delegate) { app.run() }
}
