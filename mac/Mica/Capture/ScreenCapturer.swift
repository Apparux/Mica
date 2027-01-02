import AppKit
import ScreenCaptureKit
import os

@MainActor final class ScreenCapturer {
    static let poster = OSSignposter(subsystem: "io.github.dark-hxx.Mica", category: "Capture")

    private struct Topology {
        let displays: [CGDirectDisplayID: SCDisplay]
        let excluded: [SCRunningApplication]

        func matches(_ screens: [NSScreen]) -> Bool {
            screens.allSatisfy { screen in
                guard let display = displays[screen.displayID] else { return false }
                let mode = CGDisplayCopyDisplayMode(display.displayID)
                return display.frame == CGDisplayBounds(display.displayID) &&
                    mode?.pixelWidth == Int(screen.frame.width * screen.backingScaleFactor) &&
                    mode?.pixelHeight == Int(screen.frame.height * screen.backingScaleFactor)
            }
        }
    }

    private var topology: Topology?
    private var warmup: Task<Void, Never>?
    private var excludedApps = [SCRunningApplication]()
    var hasExcludedSelf: Bool { !excludedApps.isEmpty }

    func warmUpTopologyIfPermitted() {
        warmup?.cancel()
        topology = nil
        guard PermissionState.granted else { return }
        let fallback = excludedApps
        warmup = Task {
            guard let result = try? await Self.enumerate(fallbackExcluded: fallback) else { return }
            if !result.excluded.isEmpty { excludedApps = result.excluded }
            if !Task.isCancelled { topology = result }
        }
    }

    private nonisolated static func enumerate(fallbackExcluded: [SCRunningApplication]) async throws -> Topology {
        let content = try await SCShareableContent.excludingDesktopWindows(false, onScreenWindowsOnly: false)
        return autoreleasepool {
            let current = content.applications.filter { $0.processID == getpid() }
            return Topology(displays: Dictionary(uniqueKeysWithValues: content.displays.map { ($0.displayID, $0) }),
                            excluded: current.isEmpty ? fallbackExcluded : current)
        }
    }

    private nonisolated static func enumerateWithWindows(fallbackExcluded: [SCRunningApplication],
                                                         exceptingWindowIDs: Set<CGWindowID>) async throws
        -> (Topology, [SCWindow]) {
        let content = try await SCShareableContent.excludingDesktopWindows(false, onScreenWindowsOnly: false)
        return autoreleasepool {
            let current = content.applications.filter { $0.processID == getpid() }
            let topo = Topology(displays: Dictionary(uniqueKeysWithValues: content.displays.map { ($0.displayID, $0) }),
                                excluded: current.isEmpty ? fallbackExcluded : current)
            let excepted = content.windows.filter { exceptingWindowIDs.contains($0.windowID) }
            return (topo, excepted)
        }
    }

    nonisolated static func windowCandidates(includingSelfWindowIDs: Set<CGWindowID> = []) -> [WindowCandidate] {
        windows(includingSelfWindowIDs: includingSelfWindowIDs)
    }

    nonisolated static func isDockSurface(owner: String, layer: Int, rect: CGRect) -> Bool {
        guard owner == "Dock", layer == CGWindowLevelForKey(.dockWindow) else { return false }
        var count: UInt32 = 0
        CGGetDisplaysWithRect(rect, 0, nil, &count)
        var ids = [CGDirectDisplayID](repeating: 0, count: Int(count))
        guard CGGetDisplaysWithRect(rect, count, &ids, &count) == .success else { return false }
        return ids.prefix(Int(count)).contains { rect.contains(CGDisplayBounds($0)) }
    }

    private nonisolated static func windows(includingSelfWindowIDs: Set<CGWindowID> = []) -> [WindowCandidate] {
        let selfPID = getpid()
        let options: CGWindowListOption = [.optionOnScreenOnly, .excludeDesktopElements]
        let list = CGWindowListCopyWindowInfo(options, kCGNullWindowID) as? [NSDictionary] ?? []
        return list.compactMap { info in
            guard let id = info[kCGWindowNumber] as? CGWindowID,
                  let pid = info[kCGWindowOwnerPID] as? pid_t,
                  pid != selfPID || includingSelfWindowIDs.contains(id),
                  let layer = info[kCGWindowLayer] as? Int, layer >= 0, layer < CGWindowLevelForKey(.screenSaverWindow),
                  let alpha = info[kCGWindowAlpha] as? Double, alpha > 0.01,
                  info[kCGWindowIsOnscreen] as? Bool == true,
                  let bounds = info[kCGWindowBounds] as? NSDictionary,
                  let rect = CGRect(dictionaryRepresentation: bounds), rect.width >= 2, rect.height >= 2
            else { return nil }
            let owner = info[kCGWindowOwnerName] as? String ?? ""
            if owner == "Dock" && layer == 0 { return nil }
            if isDockSurface(owner: owner, layer: layer, rect: rect) { return nil }
            return WindowCandidate(windowID: id, ownerPID: pid, ownerName: owner,
                                   title: info[kCGWindowName] as? String ?? "", quartzBounds: rect)
        }
    }

    private nonisolated static func freeze(_ display: SCDisplay, excluding apps: [SCRunningApplication],
                                           excepting windows: [SCWindow], hdr: Bool) async throws -> CGImage {
        let filter = SCContentFilter(display: display, excludingApplications: apps, exceptingWindows: windows)
        if #available(macOS 14.2, *) { filter.includeMenuBar = true }
        let width = Int(Float(display.width) * filter.pointPixelScale)
        let height = Int(Float(display.height) * filter.pointPixelScale)
        if #available(macOS 26.0, *) {
            let config = SCScreenshotConfiguration()
            config.width = width
            config.height = height
            config.showsCursor = false
            config.displayIntent = hdr ? .canonical : .local
            config.dynamicRange = hdr ? .hdr : .sdr
            let output = try await SCScreenshotManager.captureScreenshot(contentFilter: filter, configuration: config)
            guard let image = output.hdrImage ?? output.sdrImage else { throw CocoaError(.fileReadUnknown) }
            return image
        }
        let config: SCStreamConfiguration
        if #available(macOS 15, *), hdr {
            config = SCStreamConfiguration(preset: .captureHDRScreenshotCanonicalDisplay)
        } else {
            config = SCStreamConfiguration()
        }
        config.width = width
        config.height = height
        config.showsCursor = false
        return try await SCScreenshotManager.captureImage(contentFilter: filter, configuration: config)
    }

    func capture(interval: OSSignpostIntervalState, geometry: DisplayGeometry, screens: [NSScreen],
                 cursor: NSScreen, visiblePinWindowIDs: Set<CGWindowID> = [],
                 hdrOutput: Bool? = nil,
                 present: (DisplaySnapshot) -> Void,
                 candidates: ([WindowCandidate]) -> Void) async throws {
        let poster = Self.poster
        var presented = false
        defer {
            if !presented { poster.endInterval("HotkeyToFreeze", interval, "cancelled") }
        }
        var exceptedWindows = [SCWindow]()
        let enumeration = poster.beginInterval("Enumerate")
        do {
            defer { poster.endInterval("Enumerate", enumeration) }
            if visiblePinWindowIDs.isEmpty {
                if topology?.matches(screens) != true {
                    warmup?.cancel()
                    let fresh = try await Self.enumerate(fallbackExcluded: excludedApps)
                    if !fresh.excluded.isEmpty { excludedApps = fresh.excluded }
                    try Task.checkCancellation()
                    topology = fresh
                }
            } else {
                warmup?.cancel()
                let (fresh, excepted) = try await Self.enumerateWithWindows(fallbackExcluded: excludedApps,
                                                                            exceptingWindowIDs: visiblePinWindowIDs)
                if !fresh.excluded.isEmpty { excludedApps = fresh.excluded }
                try Task.checkCancellation()
                topology = fresh
                exceptedWindows = excepted
            }
        }
        guard let topology, screens.allSatisfy({ topology.displays[$0.displayID] != nil })
        else { throw CocoaError(.fileReadUnknown) }

        enum Result {
            case image(CGDirectDisplayID, CGImage)
            case windows([WindowCandidate])
        }

        let wantsHDR = hdrOutput ?? AppConfig.shared.hdrOutput
        let cursorHDR = cursor.shouldCaptureHDR(preference: wantsHDR)
        let primary = topology.displays[cursor.displayID]!
        let excepted = exceptedWindows
        // Keep click-through pins in the frozen image, but snap to the window underneath.
        let pinWindowIDs = visiblePinWindowIDs.filter {
            NSApp.window(withWindowNumber: Int($0))?.ignoresMouseEvents == false
        }
        try await withThrowingTaskGroup(of: Result.self) { group in
            group.addTask(priority: .high) {
                let timing = poster.beginInterval("CursorCapture")
                defer { poster.endInterval("CursorCapture", timing) }
                return .image(primary.displayID, try await Self.freeze(primary, excluding: topology.excluded,
                                                                       excepting: excepted, hdr: cursorHDR))
            }
            group.addTask { .windows(Self.windows(includingSelfWindowIDs: pinWindowIDs)) }
            for try await result in group {
                try Task.checkCancellation()
                switch result {
                case .windows(let list):
                    candidates(list)
                case .image(let id, let image):
                    let screen = screens.first { $0.displayID == id }!
                    let snapshot = DisplaySnapshot(displayID: id, appKitFrame: screen.frame,
                                                   quartzFrame: geometry.toQuartz(screen.frame),
                                                   safeTopInset: screen.safeAreaInsets.top,
                                                   scale: screen.backingScaleFactor, colorSpace: screen.colorSpace,
                                                   cgImage: image, isHDR: MicaSurface.hasHighlights(image))
                    if presented {
                        present(snapshot)
                        continue
                    }
                    let timing = poster.beginInterval("Present")
                    present(snapshot)
                    CATransaction.flush()
                    poster.endInterval("Present", timing)
                    poster.endInterval("HotkeyToFreeze", interval)
                    presented = true
                    // Keep secondary capture requests out of the cursor display's WindowServer transaction.
                    for other in screens where other != cursor {
                        let display = topology.displays[other.displayID]!
                        let hdr = other.shouldCaptureHDR(preference: wantsHDR)
                        group.addTask {
                            .image(display.displayID, try await Self.freeze(display, excluding: topology.excluded,
                                                                            excepting: excepted, hdr: hdr))
                        }
                    }
                }
            }
        }
    }
}
