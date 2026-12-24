import AppKit

@MainActor enum PermissionState {
    static var granted: Bool { CGPreflightScreenCaptureAccess() }

    static func request() -> Bool {
        CGRequestScreenCaptureAccess()
    }

    static func openSettings() {
        NSWorkspace.shared.open(URL(string: "x-apple.systempreferences:com.apple.preference.security?Privacy_ScreenCapture")!)
    }

    static func restart() async throws {
        let configuration = NSWorkspace.OpenConfiguration()
        configuration.createsNewApplicationInstance = true
        configuration.arguments = ["--recheck"] + (AppConfig.defaultsSuite.map { ["--defaults-suite", $0] } ?? [])
        _ = try await NSWorkspace.shared.openApplication(at: Bundle.main.bundleURL, configuration: configuration)
        NSApp.terminate(nil)
    }
}
