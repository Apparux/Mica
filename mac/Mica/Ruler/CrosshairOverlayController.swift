import AppKit
import ScreenCaptureKit

@MainActor final class CrosshairOverlayController: NSObject {
    private(set) var lines = [RulerPanel]()
    private(set) var hud: RulerPanel?
    private var local: Any?
    private var global: Any?
    private var generation = 0
    private(set) var inspection: Task<Void, Never>?
    private let color: NSColor
    var monitoring: Bool { local != nil || global != nil }

    init(rgb: UInt32) {
        color = NSColor(srgbRed: CGFloat(rgb >> 16) / 255, green: CGFloat(rgb >> 8 & 255) / 255,
                        blue: CGFloat(rgb & 255) / 255, alpha: 1)
        super.init()
        let events: NSEvent.EventTypeMask = [.mouseMoved, .leftMouseDragged, .rightMouseDragged, .otherMouseDragged]
        local = NSEvent.addLocalMonitorForEvents(matching: events) { [weak self] event in
            self?.followPointer()
            return event
        }
        global = NSEvent.addGlobalMonitorForEvents(matching: events) { [weak self] _ in self?.followPointer() }
        NotificationCenter.default.addObserver(self, selector: #selector(followPointer),
                                               name: NSApplication.didChangeScreenParametersNotification, object: nil)
        followPointer()
    }

    private func cancelInspection() {
        generation += 1
        inspection?.cancel()
        inspection = nil
        hud?.orderOut(nil)
        hud?.contentView = nil
        hud = nil
    }

    func close() {
        NotificationCenter.default.removeObserver(self)
        if let local { NSEvent.removeMonitor(local) }
        if let global { NSEvent.removeMonitor(global) }
        local = nil
        global = nil
        cancelInspection()
        for line in lines { line.orderOut(nil) }
        lines.removeAll()
        DrawQueue.sync { DrawQueue.releaseScratch() }
    }

    @objc private func followPointer() {
        follow(NSEvent.mouseLocation)
    }

    func follow(_ point: CGPoint) {
        cancelInspection()
        guard let screen = DisplayGeometry.screenUnderPoint(point, in: NSScreen.screens) else {
            for line in lines { line.orderOut(nil) }
            return
        }
        let frame = screen.frame
        let y = min(max(floor(point.y), frame.minY), frame.maxY - 1)
        let x = min(max(floor(point.x), frame.minX), frame.maxX - 1)
        let horizontal = CGRect(x: frame.minX, y: y, width: frame.width, height: 1)
        let vertical = CGRect(x: x, y: frame.minY, width: 1, height: frame.height)
        if lines.isEmpty { lines = [RulerPanel(horizontal, color: color), RulerPanel(vertical, color: color)] }
        for (panel, rect) in zip(lines, [horizontal, vertical]) {
            panel.setFrame(rect, display: false)
            if !panel.isVisible { panel.orderFrontRegardless() }
        }
        let serial = generation
        inspection = Task { [weak self] in
            try? await Task.sleep(for: .milliseconds(260))
            guard let self, !Task.isCancelled, serial == self.generation else { return }
            await self.inspect(point, on: screen, granted: PermissionState.granted)
            if serial == self.generation { self.inspection = nil }
        }
    }

    func inspect(_ point: CGPoint, on screen: NSScreen, granted: Bool) async {
        let serial = generation
        let frame = screen.frame, scale = screen.backingScaleFactor
        let width = Int(frame.width * scale), height = Int(frame.height * scale)
        let x = min(max(Int((point.x - frame.minX) * scale), 0), width - 1)
        let y = min(max(Int((frame.maxY - point.y) * scale), 0), height - 1)
        let origin = CGPoint(x: min(max(x - 32, 0), width - 64), y: min(max(y - 32, 0), height - 64))
        let sample = granted ? try? await Self.sample(screen.displayID, origin: origin, scale: scale) : nil
        guard serial == generation, !Task.isCancelled else { return }
        let view = CrosshairHUD(x: x, y: y, sample: sample, origin: origin, color: color)
        let size = view.frame.size
        let top = min(frame.maxY - screen.safeAreaInsets.top, screen.visibleFrame.maxY)
        let left = point.x + size.width + 22 <= frame.maxX ? point.x + 18 : point.x - size.width - 18
        let bottom = point.y - size.height - 22 >= frame.minY ? point.y - size.height - 18 : point.y + 18
        let anchor = CGPoint(x: min(max(frame.minX + 4, left), frame.maxX - size.width - 4),
                             y: min(max(frame.minY + 4, bottom), top - size.height - 4))
        let panel = RulerPanel(CGRect(origin: anchor, size: size))
        panel.contentView = view
        hud = panel
        panel.orderFrontRegardless()
    }

    private nonisolated static func sample(_ id: CGDirectDisplayID, origin: CGPoint, scale: CGFloat) async throws -> CGImage? {
        let content = try await SCShareableContent.excludingDesktopWindows(false, onScreenWindowsOnly: false)
        try Task.checkCancellation()
        guard let display = content.displays.first(where: { $0.displayID == id }),
              let app = content.applications.first(where: { $0.processID == getpid() }) else { return nil }
        let filter = SCContentFilter(display: display, excludingApplications: [app], exceptingWindows: [])
        if #available(macOS 14.2, *) { filter.includeMenuBar = true }
        let config = SCStreamConfiguration()
        config.width = 64
        config.height = 64
        config.sourceRect = CGRect(x: origin.x / scale, y: origin.y / scale, width: 64 / scale, height: 64 / scale)
        config.showsCursor = false
        config.colorSpaceName = CGColorSpace.sRGB
        let result = try await SCScreenshotManager.captureImage(contentFilter: filter, configuration: config)
        return result.width == 64 && result.height == 64 ? result : nil
    }
}

final class CrosshairHUD: NSView {
    let readout: String
    private let color: NSColor
    private let source: CGRect
    let sample: CGImage?
    override var isFlipped: Bool { true }

    init(x: Int, y: Int, sample: CGImage?, origin: CGPoint, color: NSColor) {
        self.color = color
        let px = x - Int(origin.x), py = y - Int(origin.y)
        source = CGRect(x: px - 12, y: py - 7, width: 25, height: 15)
        let coordinates = "\(x), \(y)"
        let value = sample.flatMap(MicaSurface.copyToOwnedImg).map { buffer in
            buffer.img.raw.px[py * Int(buffer.img.raw.w) + px] & 0xFFFFFF
        }
        readout = coordinates + (value.map { String(format: "  #%06X", $0) } ?? "")
        self.sample = value == nil ? nil : sample
        super.init(frame: CGRect(x: 0, y: 0, width: 168, height: value == nil ? 30 : 121))
        wantsLayer = true
        layer?.backgroundColor = NSColor(white: 0.07, alpha: 0.96).cgColor
        AccessibilityStyle.applyChromeContrast(to: self, cornerRadius: 9, dark: true)
        let label = NSTextField(labelWithString: readout)
        label.font = .monospacedSystemFont(ofSize: 12, weight: .medium)
        label.textColor = color
        label.alignment = .center
        label.frame = CGRect(x: 4, y: bounds.height - 23, width: bounds.width - 8, height: 17)
        addSubview(label)
    }

    required init?(coder: NSCoder) { fatalError() }

    override func draw(_ dirtyRect: NSRect) {
        guard let sample else { return }
        let part = source.intersection(CGRect(x: 0, y: 0, width: sample.width, height: sample.height))
        let destination = CGRect(x: 9 + (part.minX - source.minX) * 6, y: 7 + (part.minY - source.minY) * 6,
                                 width: part.width * 6, height: part.height * 6)
        let context = NSGraphicsContext.current!.cgContext
        context.saveGState()
        context.interpolationQuality = .none
        context.translateBy(x: destination.minX, y: destination.maxY)
        context.scaleBy(x: 1, y: -1)
        context.draw(sample.cropping(to: part)!, in: CGRect(origin: .zero, size: destination.size))
        context.restoreGState()
        let marker = NSBezierPath(rect: CGRect(x: 80, y: 48, width: 8, height: 8))
        NSColor.black.setStroke()
        marker.lineWidth = 3
        marker.stroke()
        color.setStroke()
        marker.lineWidth = 1.5
        marker.stroke()
    }
}
