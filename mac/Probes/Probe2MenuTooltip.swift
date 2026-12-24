import AppKit
import Carbon
import ScreenCaptureKit

@MainActor enum Probe2 {
    static func start(_ options: Options) throws {
        let mode = options["--mode"] ?? "capture-first"
        guard mode == "capture-first" || mode == "panel-first" else { throw ProbeError("Invalid P2 mode") }
        let out = try options.output("--out", default: "")
        let runs = try options.positive("--runs", default: 3)
        var sequence = 0
        var busy = false
        try ProbeMain.register(kVK_ANSI_2) {
            guard !busy else { return }
            busy = true
            Task {
                defer { busy = false }
                do {
                    let screen = try NSScreen.underCursor()
                    let panel = Freeze.panel(on: screen)
                    defer { panel.orderOut(nil) }
                    if mode == "panel-first" {
                        panel.backgroundColor = NSColor.black.withAlphaComponent(0.08)
                        panel.orderFrontRegardless()
                        CATransaction.flush()
                    }
                    let content = try await SCShareableContent.excludingDesktopWindows(false, onScreenWindowsOnly: true)
                    guard let display = content.displays.first(where: { $0.displayID == screen.displayID })
                    else { throw ProbeError("Cursor display missing from capture") }
                    let pid = NSRunningApplication.current.processIdentifier
                    let frame = try await Freeze.capture(display, excluding: content.applications.filter { $0.processID == pid })
                    sequence += 1
                    let name = mode.replacingOccurrences(of: "-", with: "_")
                    try savePNG(frame.image, to: out.appendingPathComponent("p2_\(name)_\(sequence).png"))
                    panel.contentView?.layer?.contents = frame.image
                    if mode == "capture-first" { panel.orderFrontRegardless() }
                    CATransaction.flush()
                    try await Task.sleep(for: .milliseconds(800))
                    if sequence == runs { NSApp.terminate(nil) }
                } catch { ProbeMain.fail(error) }
            }
        }
    }
}
