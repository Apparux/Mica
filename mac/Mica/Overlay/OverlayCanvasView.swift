import AppKit

final class OverlayCanvasView: NSView {
    weak var session: OverlaySessionController?
    override var isFlipped: Bool { true }
    override func acceptsFirstMouse(for event: NSEvent?) -> Bool { true }

    let background = CALayer()
    private let shade = CAShapeLayer()
    private let border = CAShapeLayer()
    private let handles = CAShapeLayer()
    private let label: NSView = {
        if #available(macOS 26.0, *) {
            let glass = NSGlassEffectView()
            glass.cornerRadius = 12
            return glass
        }
        let label = NSView()
        label.wantsLayer = true
        label.layer?.backgroundColor = NSColor(srgbRed: 0.06, green: 0.09, blue: 0.16, alpha: 0.93).cgColor
        label.layer?.cornerRadius = 6
        label.layer?.masksToBounds = true
        return label
    }()
    private let text = NSTextField(labelWithString: "")
    var labelFrame: CGRect { label.isHidden ? .null : label.frame }
    private var labelClickable = false
    private var backgroundEDR = false
    private var magnifier: MagnifierView?
    private weak var capsule: NSView?
    private var qrSelection = CGRect.zero
    private var qrSafeTop: CGFloat = 0
    private(set) var textHighlight: CAShapeLayer?
    private(set) var annotationLayer: CALayer?
    private(set) var translationLayer: CALayer?
    private weak var editor: AnnotationSessionControlling?
    private var showsControls = false
    private var controlsFrame: CGRect { showsControls ? editor?.controlsFrame ?? .null : .null }
    private let blue = NSColor(srgbRed: 37/255, green: 99/255, blue: 235/255, alpha: 1)

    override init(frame: CGRect) {
        super.init(frame: frame)
        wantsLayer = true
        layer?.masksToBounds = true
        layer?.addSublayer(background)
        shade.fillRule = .evenOdd
        shade.fillColor = NSColor(srgbRed: 5/255, green: 8/255, blue: 15/255, alpha: 0.36).cgColor
        border.fillColor = nil
        border.strokeColor = blue.cgColor
        handles.fillColor = NSColor.white.cgColor
        handles.strokeColor = blue.cgColor
        handles.lineWidth = 1.5
        for shape in [shade, border, handles] { layer?.addSublayer(shape) }
        text.font = .monospacedDigitSystemFont(ofSize: 12, weight: .medium)
        text.alignment = .center
        if #available(macOS 26.0, *), let glass = label as? NSGlassEffectView {
            glass.contentView = text
            AccessibilityStyle.applyChromeContrast(to: glass, cornerRadius: 12)
        }
        if #unavailable(macOS 26.0) {
            text.textColor = .white
            label.addSubview(text)
            AccessibilityStyle.applyChromeContrast(to: label, cornerRadius: 6, dark: true)
        }
        label.isHidden = true
        text.setAccessibilityLabel(L10n.tr("SC_SIZE"))
        addSubview(label)
        AccessibilityStyle.observe(self, #selector(refreshContrast))
        addTrackingArea(NSTrackingArea(rect: .zero, options: [.activeAlways, .inVisibleRect, .mouseEnteredAndExited,
                                                               .mouseMoved, .enabledDuringMouseDrag],
                                       owner: self))
    }

    required init?(coder: NSCoder) { fatalError() }

    deinit { NSWorkspace.shared.notificationCenter.removeObserver(self) }

    func prepareDimensions(_ screen: NSScreen) {
        let pixels = screen.frame.size.applying(CGAffineTransform(scaleX: screen.backingScaleFactor,
                                                                  y: screen.backingScaleFactor))
        setDimensions("\(Int(pixels.width)) × \(Int(pixels.height))")
        label.layoutSubtreeIfNeeded()
    }

    private func setDimensions(_ dimensions: String) {
        guard text.stringValue != dimensions else { return }
        text.stringValue = dimensions
        text.sizeToFit()
        let width = ceil(text.frame.width) + 16
        let height = ceil(text.frame.height)
        label.setFrameSize(CGSize(width: width, height: 24))
        text.frame = CGRect(x: 0, y: (24 - height) / 2, width: width, height: height)
    }

    func mount(_ editor: AnnotationSessionControlling, rect: CGRect, controls: Bool, safeTop: CGFloat) {
        self.editor = editor
        showsControls = controls
        if controls {
            qrSelection = rect
            qrSafeTop = safeTop
            editor.onControlsLayout = { [weak self] frame in self?.placeCapsule(avoiding: frame) }
        }
        let preview = annotationLayer ?? CALayer()
        CATransaction.begin()
        CATransaction.setDisableActions(true)
        if annotationLayer == nil {
            layer?.insertSublayer(preview, above: background)
            annotationLayer = preview
        }
        editor.mount(layer: preview, controlsIn: controls ? self : nil, selection: rect,
                     label: labelFrame, safeTop: safeTop)
        CATransaction.commit()
    }

    func showCapsule(_ view: NSView) {
        if view.superview !== self {
            view.removeFromSuperview()
            addSubview(view)
            capsule = view
        }
        placeCapsule(avoiding: controlsFrame)
    }

    private func placeCapsule(avoiding controls: CGRect) {
        guard let capsule, capsule.superview === self else { return }
        let safe = CGRect(x: 6, y: qrSafeTop + 6, width: bounds.width - 12, height: bounds.height - qrSafeTop - 12)
        let area = qrSelection.intersection(bounds)
        let size = capsule.frame.size
        let x = min(max(safe.minX, area.maxX - size.width), safe.maxX - size.width)
        let y = min(max(safe.minY, area.minY), safe.maxY - size.height)
        let above = area.minY - size.height - 6
        let below = area.maxY + 6
        let candidates = [
            CGPoint(x: x, y: above), CGPoint(x: x, y: below),
            CGPoint(x: area.minX, y: above), CGPoint(x: area.minX, y: below),
            CGPoint(x: area.maxX + 6, y: y), CGPoint(x: area.minX - size.width - 6, y: y),
            CGPoint(x: x, y: controls.maxY + 6), CGPoint(x: x, y: controls.minY - size.height - 6),
            CGPoint(x: x, y: above - 30)
        ]
        for origin in candidates {
            let frame = CGRect(origin: origin, size: size)
            if !safe.contains(frame) || area.intersects(frame) || controls.intersects(frame) || labelFrame.intersects(frame) {
                continue
            }
            capsule.frame = frame
            capsule.isHidden = false
            return
        }
        capsule.isHidden = true
    }

    private var overCapsule: CGRect {
        guard let capsule, capsule.superview === self, !capsule.isHidden else { return .null }
        return capsule.frame
    }

    func showText(_ session: LiveTextControlling?, in rect: CGRect) {
        guard let session, session.hasSelection, rect.intersects(bounds) else {
            textHighlight?.removeFromSuperlayer()
            textHighlight = nil
            return
        }
        let highlight = session.highlight(textHighlight, frame: rect, scale: shade.contentsScale)
        if textHighlight == nil { layer?.insertSublayer(highlight, below: shade) }
        textHighlight = highlight
    }

    func showTranslation(_ image: CGImage?, in rect: CGRect) {
        guard let image, rect.intersects(bounds) else {
            translationLayer?.contents = nil
            translationLayer?.removeFromSuperlayer()
            translationLayer = nil
            return
        }
        CATransaction.begin()
        CATransaction.setDisableActions(true)
        let preview = translationLayer ?? CALayer()
        if translationLayer == nil {
            layer?.insertSublayer(preview, below: shade)
            translationLayer = preview
        }
        preview.frame = rect
        preview.contents = image
        CATransaction.commit()
    }

    func unmount() {
        showTranslation(nil, in: .zero)
        capsule?.removeFromSuperview()
        capsule = nil
        showText(nil, in: .zero)
        editor = nil
        annotationLayer?.contents = nil
        annotationLayer?.removeFromSuperlayer()
        annotationLayer = nil
        showsControls = false
    }

    func show(_ snapshot: DisplaySnapshot) {
        magnifier?.removeFromSuperview()
        let lens = MagnifierView(snapshot)
        addSubview(lens)
        magnifier = lens
        layer?.contentsScale = snapshot.scale
        CATransaction.begin()
        CATransaction.setDisableActions(true)
        background.frame = bounds
        if backgroundEDR != snapshot.isHDR {
            background.setEDR(snapshot.isHDR)
            backgroundEDR = snapshot.isHDR
        }
        background.contents = snapshot.cgImage
        for shape in [shade, border, handles] {
            shape.frame = bounds
            shape.contentsScale = snapshot.scale
        }
        refreshContrast()
        CATransaction.commit()
    }

    @objc private func refreshContrast() {
        border.lineWidth = AccessibilityStyle.selectionBorderWidth(scale: border.contentsScale)
        handles.lineWidth = AccessibilityStyle.increaseContrast ? 2.5 : 1.5
    }

    func clear() {
        editor?.teardown()
        unmount()
        DrawQueue.sync { DrawQueue.releaseScratch() }
        magnifier?.removeFromSuperview()
        magnifier = nil
        session = nil
        if backgroundEDR {
            background.setEDR(false)
            backgroundEDR = false
        }
        background.contents = nil
        layer?.contents = nil
        for shape in [shade, border, handles] { shape.path = nil }
        label.isHidden = true
    }

    func updateMagnifier(at point: CGPoint?) {
        guard let point, !controlsFrame.contains(point), !overCapsule.contains(point) else {
            magnifier?.isHidden = true
            return
        }
        magnifier?.follow(point, in: bounds, avoiding: controlsFrame)
    }

    var sampledColor: String? {
        guard let magnifier, !magnifier.isHidden else { return nil }
        return magnifier.color
    }

    func render(rect: CGRect, editing: Bool, dimensions: String?, safeTop: CGFloat) {
        let mask = CGMutablePath()
        mask.addRect(bounds)
        let part = rect.intersection(bounds)
        if !part.isEmpty { mask.addRect(part) }
        let dots = CGMutablePath()
        if editing && !part.isEmpty {
            for x in [rect.minX, rect.midX, rect.maxX] {
                for y in [rect.minY, rect.midY, rect.maxY] where x != rect.midX || y != rect.midY {
                    dots.addEllipse(in: CGRect(x: x - 4, y: y - 4, width: 8, height: 8))
                }
            }
        }
        CATransaction.begin()
        CATransaction.setDisableActions(true)
        shade.path = mask
        border.path = part.isEmpty ? nil : CGPath(rect: rect, transform: nil)
        handles.path = dots
        CATransaction.commit()

        label.isHidden = dimensions == nil
        let top = safeTop + 6
        if let dimensions {
            setDimensions(dimensions)
            let width = label.frame.width
            let height: CGFloat = 24
            let outside = part.minY - height - 6
            let x = min(max(6, part.minX + (outside < top ? 8 : 0)), bounds.width - width - 6)
            let y = outside >= top ? outside : min(max(top, part.minY + 8), bounds.height - height - 6)
            label.setFrameOrigin(CGPoint(x: x, y: y))
            labelClickable = outside >= top
        }
    }

    override func hitTest(_ point: NSPoint) -> NSView? {
        let hit = super.hitTest(point)
        if hit?.isDescendant(of: label) == true { return self }
        return hit
    }

    private func onLabel(_ event: NSEvent) -> Bool {
        session?.isSampling != true && editor?.hasTool != true && editor?.hasMarks != true &&
            labelClickable && labelFrame.contains(convert(event.locationInWindow, from: nil))
    }

    override func mouseEntered(with event: NSEvent) {
        session?.focus()
        mouseMoved(with: event)
    }

    override func mouseMoved(with event: NSEvent) {
        session?.move(event)
        if onLabel(event) {
            NSCursor.pointingHand.set()
            return
        }
        let point = convert(event.locationInWindow, from: nil)
        if controlsFrame.contains(point) || overCapsule.contains(point) {
            NSCursor.arrow.set()
        }
    }

    override func mouseDown(with event: NSEvent) {
        if onLabel(event) {
            session?.preciseSize()
            return
        }
        session?.down(event)
    }

    override func mouseDragged(with event: NSEvent) { session?.move(event) }
    override func mouseUp(with event: NSEvent) { session?.up(event) }
    override func rightMouseDown(with event: NSEvent) { session?.rightClick() }
    override func scrollWheel(with event: NSEvent) { session?.scroll(event) }
}
