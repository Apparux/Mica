import AppKit
import IOSurface
import MicaCore

@MainActor final class AnnotationSession: NSObject, AnnotationSessionControlling {
    let renderer: AnnotationRenderer
    let colorSpace: CGColorSpace
    let isPictureMode: Bool
    let toolbar: AnnotationToolbarView
    let history: AnnotationHistory
    private let config = AnnotationConfig.shared
    private let baseImg: OwnedImg
    private let committedImg: OwnedImg
    private(set) var ioSurface: IOSurface?
    private let full: RECT
    private var layers = [CALayer]()
    private var link: CADisplayLink?
    private var active: OwnedAnno?
    private var samples = [POINT]()
    private var holes = [RECT]()
    private var flags: NSEvent.ModifierFlags = []
    private var pending = false
    private var changed = RECT()
    var onAction: ((AnnotationAction) -> Void)?
    var hasMarks: Bool { history.canUndo }
    var hasTool: Bool { toolbar.tool != T_NONE }
    var isDrawing: Bool { active != nil }

    init?(baseImg: OwnedImg, colorSpace: CGColorSpace, scale: CGFloat, annotations: [OwnedAnno], isPictureMode: Bool) {
        guard let committed = baseImg.copy(),
              let surface = MicaSurface.makeDisplayIOSurface(width: Int(baseImg.raw.w), height: Int(baseImg.raw.h),
                                                             colorSpace: colorSpace) else { return nil }
        self.baseImg = baseImg
        self.colorSpace = colorSpace
        self.isPictureMode = isPictureMode
        full = RECT(left: 0, top: 0, right: baseImg.raw.w, bottom: baseImg.raw.h)
        committedImg = committed
        ioSurface = surface
        renderer = AnnotationRenderer(scale: scale)
        history = AnnotationHistory(annotations)
        toolbar = AnnotationToolbarView(renderer: renderer)
        super.init()
        toolbar.session = self
        if hasMarks { rebuild() }
        toolbar.refreshHistory(history)
        guard refresh(full) else { return nil }
    }

    func mount(layer: CALayer, controlsIn host: NSView?, selection: CGRect, label: CGRect, safeTop: CGFloat) {
        if !layers.contains(layer) { layers.append(layer) }
        layer.contentsScale = renderer.scale
        layer.frame = selection
        layer.contents = ioSurface
        layer.isOpaque = true
        layer.magnificationFilter = .nearest
        guard let host else { return }
        toolbar.frame = host.bounds
        if toolbar.superview !== host { host.addSubview(toolbar) }
        toolbar.position(selection: selection, label: label, safeTop: safeTop)
    }

    private var tool: Int32 {
        toolbar.tool == T_SPOT && config.highlight ? T_HIGHLIGHT : toolbar.tool
    }

    var controlsFrame: CGRect {
        if toolbar.isHidden { return .null }
        return toolbar.subviews.reduce(CGRect.null) { $0.union($1.frame) }
    }

    func sampled(_ rgb: UInt32?) {
        toolbar.isHidden = false
        guard let rgb else { return }
        config[color: tool] = rgb
        toolbar.properties?.refreshColors()
    }

    func handle(_ event: NSEvent, at point: CGPoint) {
        if event.type == .scrollWheel {
            toolbar.properties?.scrollWheel(with: event)
            return
        }
        flags = event.modifierFlags
        let pixel = POINT(x: min(max(0, Int32(floor(point.x * renderer.scale))), full.right - 1),
                          y: min(max(0, Int32(floor(point.y * renderer.scale))), full.bottom - 1))
        if event.type == .leftMouseDown {
            toolbar.showPopup(nil)
            toolbar.properties?.closeColors()
            begin(at: pixel)
            let clock = toolbar.displayLink(target: self, selector: #selector(tick))
            clock.add(to: .main, forMode: .common)
            link = clock
        }
        guard let active else { return }
        let last = samples.last!
        if last.x != pixel.x || last.y != pixel.y {
            if !freehand(active.raw) { samples.removeLast() }
            samples.append(pixel)
        }
        pending = true
        if event.type != .leftMouseUp { return }
        stopClock()
        if paint(active, finish: true) {
            history.add(active)
            toolbar.refreshHistory(history)
        }
        self.active = nil
        samples.removeAll()
        holes.removeAll()
    }

    private func stopClock() {
        link?.invalidate()
        link = nil
    }

    func cancelStroke() {
        stopClock()
        active = nil
        samples.removeAll()
        if !holes.isEmpty { rebuild() }
        holes.removeAll()
        _ = refresh(full)
    }

    private func freehand(_ a: OvAnno) -> Bool {
        a.tool == T_PEN || (a.tool == T_MARKER && a.fill == MARKER_SMART) ||
            (a.tool == T_MOSAIC && a.fill == MOSAIC_BRUSH)
    }

    private func begin(at point: POINT) {
        let item = OwnedAnno()
        item.raw.tool = tool
        item.raw.color = config[color: tool]
        let size = config[size: tool]
        item.raw.size = tool == T_LENS ? Int32(size) : Int32(lroundf(Float(size) * Float(renderer.scale)))
        switch tool {
        case T_RECT, T_ELLIPSE: item.raw.fill = config.fill
        case T_LINE: item.raw.stroke = config.stroke & STROKE_GRADIENT
        case T_ARROW: item.raw.stroke = config.stroke
        case T_MARKER: item.raw.fill = config.marker
        case T_MOSAIC: item.raw.fill = config.mosaic
        case T_SPOT:
            holes = history.annotations.filter { $0.raw.tool == T_SPOT }.map { AnnotationRenderer.box($0.raw) }
            // Lift the single dim layer above all lower annotations for the duration of this drag.
            if !holes.isEmpty { rebuild(includeSpots: false) }
        default: break
        }
        if tool == T_HIGHLIGHT || (tool == T_MARKER && item.raw.fill == MARKER_AREA) {
            item.raw.radius = max(1, Int32(lroundf(4 * Float(renderer.scale))))
        }
        samples = freehand(item.raw) ? [point] : [point, point]
        active = item
        changed = RECT()
    }

    private func constrained(_ end: POINT, for tool: Int32) -> POINT {
        guard flags.contains(.shift) else { return end }
        let start = samples[0]
        let dx = end.x - start.x, dy = end.y - start.y
        let segment = tool == T_LINE || tool == T_ARROW || tool == T_MARKER
        if segment {
            let slope = sqrt(2.0) - 1
            if Double(abs(dx)) < Double(abs(dy)) * slope { return POINT(x: start.x, y: end.y) }
            if Double(abs(dy)) < Double(abs(dx)) * slope { return POINT(x: end.x, y: start.y) }
        }
        guard segment || tool == T_RECT || tool == T_ELLIPSE else { return end }
        let side = min(max(abs(dx), abs(dy)), dx < 0 ? start.x : full.right - 1 - start.x,
                       dy < 0 ? start.y : full.bottom - 1 - start.y)
        return POINT(x: start.x + (dx < 0 ? -side : side), y: start.y + (dy < 0 ? -side : side))
    }

    private func points(for a: OvAnno, finish: Bool) -> [POINT] {
        if !freehand(a) {
            if a.tool == T_MARKER && a.fill == MARKER_AREA { return samples }
            return [samples[0], constrained(samples[1], for: a.tool)]
        }
        guard a.tool == T_MARKER else { return samples }
        if flags.contains(.shift) { return [samples[0], constrained(samples.last!, for: T_MARKER)] }
        let scale = Float(renderer.scale)
        var smoothed = [POINT](repeating: POINT(), count: samples.count)
        let count = ov_marker_smooth_points(samples, Int32(samples.count), scale, &smoothed)
        smoothed.removeLast(smoothed.count - Int(count))
        var start = POINT(), end = POINT()
        if finish && !flags.contains(.option) &&
            ov_marker_try_straighten(smoothed, count, a.size, scale, &start, &end) { return [start, end] }
        return smoothed
    }

    @objc private func tick() {
        if pending, let active { _ = paint(active, finish: false) }
    }

    private func paint(_ item: OwnedAnno, finish: Bool) -> Bool {
        pending = false
        let dirty = DrawQueue.sync {
            let next = points(for: item.raw, finish: finish)
            let oldCount = Int(item.raw.npt)
            var common = 0
            while common < min(oldCount, next.count) {
                let old = item.raw.pt[common]
                if old.x != next[common].x || old.y != next[common].y { break }
                common += 1
            }
            // Repaint the changed tail, including its join to the last unchanged point.
            let start = max(0, common - 1)
            let previous = oldCount > 0 ? AnnotationRenderer.bounds(item.raw, from: start) : RECT()
            item.setPoints(next)
            if item.raw.tool == T_SPOT && oldCount == 0 { return full }
            return rect_isect(rect_union(previous, AnnotationRenderer.bounds(item.raw, from: start)), full)
        }
        changed = rect_union(changed, dirty)
        if !refresh(dirty, commit: finish) {
            if finish {
                active = nil
                rebuild()
                _ = refresh(full)
                NSSound.beep()
            }
            return false
        }
        return true
    }

    private func refresh(_ rect: RECT, commit: Bool = false) -> Bool {
        let updated = DrawQueue.sync {
            committedImg.withSurf { source in
                MicaSurface.withLockedSurf(surface: ioSurface!, clip: rect) { dst in
                    AnnotationRenderer.copy(rect, from: source, to: dst)
                    if let active {
                        if active.raw.tool == T_SPOT {
                            renderer.spot(holes + [AnnotationRenderer.box(active.raw)], on: dst)
                        }
                        if active.raw.tool != T_SPOT { renderer.draw(active.raw, on: dst, source: source) }
                    }
                    if commit { AnnotationRenderer.copy(changed, from: dst, to: source) }
                }
            }
        }
        guard updated else { return false }
        CATransaction.begin()
        CATransaction.setDisableActions(true)
        for annotationLayer in layers {
            annotationLayer.contents = nil
            annotationLayer.contents = ioSurface
        }
        CATransaction.commit()
        return true
    }

    private func rebuild(includeSpots: Bool = true) {
        DrawQueue.sync {
            committedImg.withSurf { dst in
                baseImg.withSurf { AnnotationRenderer.copy(full, from: $0, to: dst) }
                renderer.replay(history.annotations, on: dst, includeSpots: includeSpots)
            }
        }
    }

    func undo() {
        history.undo()
        historyChanged()
    }

    func redo() {
        history.redo()
        historyChanged()
    }

    private func historyChanged() {
        rebuild()
        toolbar.refreshHistory(history)
        _ = refresh(full)
        if !hasTool { onAction?(.toolChanged) }
    }

    func exportImage() -> CGImage? {
        MicaSurface.makeCGImage(from: committedImg, colorSpace: colorSpace)
    }

    func teardown() {
        stopClock()
        active = nil
        toolbar.reloadForRemoval()
        toolbar.removeFromSuperview()
        CATransaction.begin()
        CATransaction.setDisableActions(true)
        for layer in layers {
            layer.contents = nil
            layer.removeFromSuperlayer()
        }
        CATransaction.commit()
        layers.removeAll()
        // WindowServer may still hold the detached surface until its next transaction.
        ioSurface?.setPurgeable(.purgeableVolatile, oldState: nil)
        ioSurface = nil
        DrawQueue.sync { DrawQueue.releaseScratch() }
    }
}
