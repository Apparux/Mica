import AppKit
import Carbon
import os
import ScreenCaptureKit

extension NSScreen {
    var displayID: CGDirectDisplayID {
        (deviceDescription[NSDeviceDescriptionKey("NSScreenNumber")] as! NSNumber).uint32Value
    }

    static func underCursor() throws -> NSScreen {
        let point = NSEvent.mouseLocation
        guard let screen = screens.first(where: { $0.frame.contains(point) })
        else { throw ProbeError("No screen at cursor") }
        return screen
    }
}

struct Freeze {
    let id: CGDirectDisplayID
    let image: CGImage
    let completed: UInt64

    static func capture(_ display: SCDisplay, excluding apps: [SCRunningApplication]) async throws -> Freeze {
        let filter = SCContentFilter(display: display, excludingApplications: apps, exceptingWindows: [])
        if #available(macOS 14.2, *) { filter.includeMenuBar = true }
        let config = SCStreamConfiguration()
        config.width = Int(Float(display.width) * filter.pointPixelScale)
        config.height = Int(Float(display.height) * filter.pointPixelScale)
        config.showsCursor = false
        let image = try await SCScreenshotManager.captureImage(contentFilter: filter, configuration: config)
        return Freeze(id: display.displayID, image: image, completed: mach_continuous_time())
    }

    @MainActor static func panel(on screen: NSScreen) -> OverlayProbePanel {
        let panel = OverlayProbePanel(on: screen)
        panel.ignoresMouseEvents = true
        panel.contentView?.wantsLayer = true
        panel.contentView?.layer?.contentsScale = screen.backingScaleFactor
        return panel
    }
}

@MainActor enum Probe1 {
    private static let signposter = OSSignposter(subsystem: "io.github.dark-hxx.Mica.probes", category: "P1")

    private static func save(_ samples: [[String: Double]], frames: [Freeze], to log: URL) throws {
        let displays = frames.map { ["id": Int($0.id), "width": $0.image.width, "height": $0.image.height] }
        var stats = [String: [String: Double]]()
        for key in samples[0].keys {
            let values = samples.compactMap { $0[key] }.sorted()
            let count = values.count
            stats[key] = ["p50": values[(count - 1) / 2],
                          "p95": values[Int(ceil(Double(count) * 0.95)) - 1],
                          "max": values[count - 1]]
        }
        try saveJSON(["screen_count": frames.count, "displays": displays,
                      "samples": samples, "stats": stats], to: log)
    }

    static func start(_ options: Options) throws {
        let runs = try options.positive("--runs", default: 10)
        let log = try options.output("--log", default: "p1.json")
        var samples = [[String: Double]]()
        var busy = false
        let poster = signposter
        try ProbeMain.register(kVK_ANSI_1) {
            guard !busy else { return }
            let interval = poster.beginInterval("HotkeyToFreeze")
            let start = mach_continuous_time()
            busy = true
            Task {
                var presented = false
                do {
                    var panels = [NSPanel]()
                    defer {
                        for panel in panels { panel.orderOut(nil) }
                        busy = false
                    }
                    let cursorID = try NSScreen.underCursor().displayID
                    let pid = NSRunningApplication.current.processIdentifier
                    let content = try await SCShareableContent.excludingDesktopWindows(false, onScreenWindowsOnly: true)
                    let enumerated = mach_continuous_time()
                    let excluded = content.applications.filter { $0.processID == pid }
                    let frames = try await withThrowingTaskGroup(of: Freeze.self) { group in
                        for display in content.displays {
                            group.addTask { try await Freeze.capture(display, excluding: excluded) }
                        }
                        var frames = [Freeze]()
                        for try await frame in group { frames.append(frame) }
                        return frames
                    }
                    let captured = mach_continuous_time()
                    guard let cursor = frames.first(where: { $0.id == cursorID })
                    else { throw ProbeError("Cursor display missing from capture") }
                    for frame in frames {
                        guard let screen = NSScreen.screens.first(where: { $0.displayID == frame.id })
                        else { throw ProbeError("Display changed during capture") }
                        let panel = Freeze.panel(on: screen)
                        panel.contentView?.layer?.contents = frame.image
                        panel.orderFrontRegardless()
                        panels.append(panel)
                    }
                    CATransaction.flush()
                    let frozen = mach_continuous_time()
                    poster.endInterval("HotkeyToFreeze", interval)
                    presented = true
                    samples.append([
                        "enumerate_ms": milliseconds(start, enumerated),
                        "capture_ms": milliseconds(enumerated, captured),
                        "cursor_from_hotkey_ms": milliseconds(start, cursor.completed),
                        "present_ms": milliseconds(captured, frozen),
                        "total_ms": milliseconds(start, frozen)
                    ])
                    if samples.count == runs { try save(samples, frames: frames, to: log) }
                    try await Task.sleep(for: .milliseconds(800))
                    if samples.count == runs { NSApp.terminate(nil) }
                } catch {
                    if !presented { poster.endInterval("HotkeyToFreeze", interval) }
                    ProbeMain.fail(error)
                }
            }
        }
    }
}
