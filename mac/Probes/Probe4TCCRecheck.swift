import AppKit
import ScreenCaptureKit

enum Probe4 {
    static func run(_ options: Options) async throws {
        let log = try options.output("--log", default: "p4.json")
        let bundle = Bundle.main
        var report: [String: Any] = [
            "os": ProcessInfo.processInfo.operatingSystemVersionString,
            "bundle_id": bundle.bundleIdentifier ?? "",
            "version": bundle.object(forInfoDictionaryKey: "CFBundleVersion") as? String ?? "",
            "preflight": CGPreflightScreenCaptureAccess()
        ]
        print(report)
        try saveJSON(report, to: log)
        for index in 1...2 {
            var result: [String: Any] = ["preflight": CGPreflightScreenCaptureAccess()]
            let start = mach_continuous_time()
            do {
                let content = try await SCShareableContent.excludingDesktopWindows(false, onScreenWindowsOnly: true)
                result["elapsed_ms"] = milliseconds(start)
                result["success"] = true
                result["screens"] = content.displays.count
            } catch {
                result["elapsed_ms"] = milliseconds(start)
                result["success"] = false
                result["domain"] = (error as NSError).domain
                result["code"] = (error as NSError).code
                result["error"] = error.localizedDescription
            }
            result["preflight_after"] = CGPreflightScreenCaptureAccess()
            print("request \(index)", result)
            report["request_\(index)"] = result
            try saveJSON(report, to: log)
        }
    }
}
