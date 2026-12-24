import ApplicationServices
import Foundation

enum Probe6 {
    static func run(_ options: Options) throws {
        guard AXIsProcessTrusted() else {
            FileHandle.standardError.write(Data("请在系统设置 → 隐私与安全性 → 辅助功能中授权后重试。\n".utf8))
            exit(2)
        }
        guard let windows = CGWindowListCopyWindowInfo([.optionOnScreenOnly, .excludeDesktopElements],
                                                        kCGNullWindowID) as? [[String: Any]]
        else { throw ProbeError("Cannot enumerate windows") }

        let list = options["--list-windows"] != nil
        let target = options["--pid"].flatMap(Int32.init)
        let windowID = options["--window"].flatMap(UInt32.init)
        guard list || (target ?? 0) > 0 else { throw ProbeError("Expected --list-windows or --pid <PID>") }
        guard options["--window"] == nil || windowID != nil else { throw ProbeError("Invalid window ID") }
        for window in windows {
            guard window[kCGWindowLayer as String] as? Int == 0,
                  let id = window[kCGWindowNumber as String] as? UInt32,
                  let pid = window[kCGWindowOwnerPID as String] as? Int32,
                  let bounds = window[kCGWindowBounds as String] as? [String: Any],
                  let rect = CGRect(dictionaryRepresentation: bounds as CFDictionary), !rect.isEmpty else { continue }
            let center = CGPoint(x: rect.midX, y: rect.midY)
            if list {
                let app = window[kCGWindowOwnerName as String] as? String ?? ""
                let title = window[kCGWindowName as String] as? String ?? ""
                print("pid=\(pid) window=\(id) center=\(center) \(app) \(title)")
            } else if pid == target && (windowID == nil || id == windowID) {
                try scroll(options, pid: pid, center: center)
                return
            }
        }
        if !list { throw ProbeError("No matching visible window") }
    }

    private static func scroll(_ options: Options, pid: pid_t, center: CGPoint) throws {
        let mode = options["--mode"] ?? "pid"
        let steps = try options.positive("--steps", default: 10)
        let interval = try options.positive("--interval-ms", default: 50)
        guard mode == "pid" || mode == "hid", let delta = Int32(options["--delta"] ?? "-80"), delta != 0
        else { throw ProbeError("Expected --mode pid|hid and nonzero --delta") }
        for step in 0..<steps {
            guard let event = CGEvent(scrollWheelEvent2Source: nil, units: .pixel, wheelCount: 1,
                                      wheel1: delta, wheel2: 0, wheel3: 0)
            else { throw ProbeError("Cannot create scroll event") }
            event.location = center
            if mode == "pid" { event.postToPid(pid) }
            else { event.post(tap: .cghidEventTap) }
            if step + 1 < steps { Thread.sleep(forTimeInterval: Double(interval) / 1000) }
        }
        print("posted=\(steps) mode=\(mode) pid=\(pid) center=\(center)")
    }
}
