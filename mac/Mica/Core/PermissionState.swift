import AppKit
import ApplicationServices
import AVFoundation

@MainActor enum PermissionState {
    private static var launched: stat?

    static func recordLaunchIdentity() {
        var file = stat()
        if stat(AppBundle.executableURL.path, &file) == 0 { launched = file }
    }

    #if MICA_SELF_TEST
    static var simulated: (screen: Bool, accessibility: Bool, microphone: AVAuthorizationStatus,
                           temporary: Bool, replaced: Bool)?
    #endif

    static var isAppReplaced: Bool {
        #if MICA_SELF_TEST
        if let simulated { return simulated.replaced }
        #endif
        var file = stat()
        guard let launched, stat(AppBundle.executableURL.path, &file) == 0 else { return true }
        return file.st_dev != launched.st_dev || file.st_ino != launched.st_ino ||
            file.st_mtimespec.tv_sec != launched.st_mtimespec.tv_sec ||
            file.st_mtimespec.tv_nsec != launched.st_mtimespec.tv_nsec
    }

    static var isTemporaryCopy: Bool {
        #if MICA_SELF_TEST
        if let simulated { return simulated.temporary }
        #endif
        let url = AppBundle.bundleURL
        return url.pathComponents.contains("AppTranslocation") ||
            (try? url.resourceValues(forKeys: [.volumeIsReadOnlyKey]).volumeIsReadOnly) == true
    }

    static var accessibilityDisplayName: String {
        if #available(macOS 27.3, *) { return L10n.tr("MAC_AX_PROTECTION") }
        if #available(macOS 27, *) { return L10n.tr("MAC_AX_DEVICE") }
        return L10n.tr("MAC_AX_ACCESS")
    }

    static var granted: Bool {
        #if MICA_SELF_TEST
        if let simulated { return simulated.screen }
        #endif
        return CGPreflightScreenCaptureAccess()
    }

    static var microphoneStatus: AVAuthorizationStatus {
        #if MICA_SELF_TEST
        if let simulated { return simulated.microphone }
        #endif
        return AVCaptureDevice.authorizationStatus(for: .audio)
    }

    static func requestMicrophoneAccess() async -> Bool {
        await AVCaptureDevice.requestAccess(for: .audio)
    }

    static func openMicrophoneSettings() {
        NSWorkspace.shared.open(URL(string: "x-apple.systempreferences:com.apple.preference.security?Privacy_Microphone")!)
    }

    static var accessibilityGranted: Bool {
        #if MICA_SELF_TEST
        if let simulated { return simulated.accessibility }
        #endif
        return AXIsProcessTrusted()
    }

    static func requestAccessibilityPrompt() {
        let key = kAXTrustedCheckOptionPrompt.takeUnretainedValue() as String
        _ = AXIsProcessTrustedWithOptions([key: true] as CFDictionary)
    }

    static func openAccessibilitySettings() {
        NSWorkspace.shared.open(URL(string: "x-apple.systempreferences:com.apple.preference.security?Privacy_Accessibility")!)
    }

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
        _ = try await NSWorkspace.shared.openApplication(at: AppBundle.bundleURL, configuration: configuration)
        NSApp.terminate(nil)
    }
}
