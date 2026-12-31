import AppKit
import Carbon
import IOSurface
import MicaCore

@MainActor final class RulerOverlaySession: RulerSessionControlling {
    private(set) var views = [CGDirectDisplayID: RulerReadoutView]()
    private(set) var line: RulerGeom?
    private var dragStart: RulerGeom?
    private var activeEnd: Int32 = 2
    private var scale: CGFloat = 1

    func mount(_ snapshot: DisplaySnapshot, in canvas: NSView) {
        views.removeValue(forKey: snapshot.displayID)?.removeFromSuperview()
        let view = RulerReadoutView(snapshot)
        views[snapshot.displayID] = view
        canvas.addSubview(view)
        NSCursor.crosshair.set()
        if let line { display(line) }
    }

    func teardown() {
        for view in views.values { view.removeFromSuperview() }
        views.removeAll()
        dragStart = nil
        line = nil
        DrawQueue.sync { DrawQueue.releaseScratch() }
    }

    private func nearest(_ point: CGPoint) -> RulerReadoutView? {
        views.values.min {
            DisplayGeometry.distanceSquared(point, $0.snapshot.quartzFrame) <
            DisplayGeometry.distanceSquared(point, $1.snapshot.quartzFrame)
        }
    }

    private func hit(_ point: CGPoint) -> Int32? {
        guard let line else { return nil }
        let x = point.x * scale, y = point.y * scale
        let a = hypot(x - CGFloat(line.ax), y - CGFloat(line.ay))
        let b = hypot(x - CGFloat(line.bx), y - CGFloat(line.by))
        guard min(a, b) <= 9 * scale else { return nil }
        return a < b ? 1 : 2
    }

    func handle(_ event: NSEvent, at point: CGPoint) {
        switch event.type {
        case .leftMouseDown:
            if let end = hit(point), var line {
                activeEnd = end
                line.cx = (line.ax + line.bx) / 2
                line.cy = (line.ay + line.by) / 2
                dragStart = line
                NSCursor.closedHand.set()
                return
            }
            guard let view = nearest(point) else { return }
            // Keep one pixel grid for the entire drag, including mixed-scale displays.
            scale = view.snapshot.scale
            let x = Int32((point.x * scale).rounded()), y = Int32((point.y * scale).rounded())
            activeEnd = 2
            dragStart = RulerGeom(ax: x, ay: y, bx: x, by: y, cx: x, cy: y, px: x, py: y)
        case .leftMouseDragged, .leftMouseUp, .flagsChanged:
            break
        case .keyDown:
            guard var current = line else { return }
            let delta: (Int32, Int32)
            switch Int(event.keyCode) {
            case kVK_LeftArrow: delta = (-1, 0)
            case kVK_RightArrow: delta = (1, 0)
            case kVK_UpArrow: delta = (0, -1)
            case kVK_DownArrow: delta = (0, 1)
            default: return
            }
            current.px = (activeEnd == 1 ? current.ax : current.bx) + delta.0
            current.py = (activeEnd == 1 ? current.ay : current.by) + delta.1
            ruler_move(&current, activeEnd, 0, 0)
            display(current)
            return
        default:
            (hit(point) == nil ? NSCursor.crosshair : NSCursor.openHand).set()
            return
        }
        guard var current = dragStart else { return }
        current.px = Int32((point.x * scale).rounded())
        current.py = Int32((point.y * scale).rounded())
        let shift: Int32 = event.modifierFlags.contains(.shift) ? 1 : 0
        if event.modifierFlags.contains(.option) {
            // ruler_move measures symmetrically from the centre when moving B.
            current.ax = current.cx
            current.ay = current.cy
            ruler_move(&current, 2, shift, 1)
            if activeEnd == 1 {
                (current.ax, current.bx) = (current.bx, current.ax)
                (current.ay, current.by) = (current.by, current.ay)
            }
        }
        if !event.modifierFlags.contains(.option) { ruler_move(&current, activeEnd, shift, 0) }
        display(current)
        if event.type == .leftMouseUp {
            dragStart = nil
            NSCursor.openHand.set()
        }
    }

    private func display(_ measurement: RulerGeom) {
        line = measurement
        var geometry = measurement
        var buffer = [UInt16](repeating: 0, count: 96)
        let length = ruler_label(&buffer, Int32(buffer.count), &geometry)
        let text = String(decoding: buffer.prefix(Int(length)), as: UTF16.self)
        let end = CGPoint(x: CGFloat(activeEnd == 1 ? geometry.ax : geometry.bx) / scale,
                          y: CGFloat(activeEnd == 1 ? geometry.ay : geometry.by) / scale)
        let target = nearest(end)
        for view in views.values {
            view.render(measurement, scale: scale, text: text, end: view === target ? end : nil)
        }
    }
}

final class RulerReadoutView: NSView {
    let snapshot: DisplaySnapshot
    private let stroke = CALayer()
    let label = NSTextField(labelWithString: "")
    private lazy var frozen = MicaSurface.copyToOwnedImg(snapshot.cgImage)
    private(set) lazy var surface = frozen.flatMap {
        MicaSurface.makeDisplayIOSurface(width: snapshot.cgImage.width, height: snapshot.cgImage.height,
                                         colorSpace: $0.colorSpace)
    }
    override var isFlipped: Bool { true }
    override func hitTest(_ point: NSPoint) -> NSView? { nil }

    init(_ snapshot: DisplaySnapshot) {
        self.snapshot = snapshot
        super.init(frame: CGRect(origin: .zero, size: snapshot.appKitFrame.size))
        wantsLayer = true
        stroke.contentsScale = snapshot.scale
        layer?.addSublayer(stroke)
        label.font = .monospacedDigitSystemFont(ofSize: 13, weight: .medium)
        label.alignment = .center
        label.textColor = .white
        label.wantsLayer = true
        label.layer?.backgroundColor = NSColor(white: 0.08, alpha: 0.94).cgColor
        AccessibilityStyle.applyChromeContrast(to: label, cornerRadius: 7, dark: true)
        label.setAccessibilityLabel(L10n.tr("SC_RULER"))
        label.isHidden = true
        addSubview(label)
    }

    required init?(coder: NSCoder) { fatalError() }

    func render(_ measurement: RulerGeom, scale: CGFloat, text: String, end: CGPoint?) {
        let frame = snapshot.quartzFrame
        let pixels = snapshot.scale
        func project(_ coordinate: Int32, _ origin: CGFloat) -> Int32 {
            Int32(((CGFloat(coordinate) / scale - origin) * pixels).rounded())
        }
        var g = measurement
        g.ax = project(g.ax, frame.minX)
        g.ay = project(g.ay, frame.minY)
        g.bx = project(g.bx, frame.minX)
        g.by = project(g.by, frame.minY)
        let box = rect_corners(POINT(x: g.ax, y: g.ay), POINT(x: g.bx, y: g.by))
        let width = snapshot.cgImage.width, height = snapshot.cgImage.height
        var clip = rect_isect(rect_inflate(box, Int32(6 * pixels)),
                              RECT(left: 0, top: 0, right: Int32(width), bottom: Int32(height)))
        CATransaction.begin()
        CATransaction.setDisableActions(true)
        defer { CATransaction.commit() }
        label.isHidden = end == nil
        if let end {
            label.stringValue = text
            label.sizeToFit()
            let w = ceil(label.frame.width) + 20
            let x = end.x - frame.minX, y = end.y - frame.minY
            let left = x + w + 18 <= bounds.width ? x + 14 : x - w - 14
            let top = y + 46 <= bounds.height ? y + 14 : y - 42
            label.frame = CGRect(x: min(max(4, left), bounds.width - w - 4),
                                 y: min(max(snapshot.safeTopInset + 4, top), bounds.height - 32),
                                 width: w, height: 28)
        }
        stroke.contents = nil
        guard !rect_empty(&clip), let frozen, let surface else { return }
        let drawn = DrawQueue.sync {
            frozen.img.withSurf { source in
                MicaSurface.withLockedSurf(surface: surface, clip: clip) { destination in
                    MicaSurface.copy(clip, from: source, to: destination)
                    ruler_draw(&destination, &g, Float(pixels))
                }
            }
        }
        guard drawn else { return }
        let area = DisplayPx(clip: clip).rect
        stroke.frame = area.applying(CGAffineTransform(scaleX: 1 / pixels, y: 1 / pixels))
        stroke.contentsRect = area.applying(CGAffineTransform(scaleX: 1 / CGFloat(width), y: 1 / CGFloat(height)))
        stroke.contents = surface
    }
}
