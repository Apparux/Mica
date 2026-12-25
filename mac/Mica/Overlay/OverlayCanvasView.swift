import AppKit

final class OverlayCanvasView: NSView {
    weak var session: OverlaySessionController?
    override var isFlipped: Bool { true }
    override func acceptsFirstMouse(for event: NSEvent?) -> Bool { true }

    private let background = CALayer()
    private let shade = CAShapeLayer()
    private let border = CAShapeLayer()
    private let handles = CAShapeLayer()
    private let label = NSView()
    private let text = NSTextField(labelWithString: "")
    private var labelClickable = false
    private var magnifier: MagnifierView?
    private lazy var capsule = makeCapsule()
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
        text.textColor = .white
        text.alignment = .center
        label.wantsLayer = true
        label.layer?.backgroundColor = NSColor(srgbRed: 0.06, green: 0.09, blue: 0.16, alpha: 0.93).cgColor
        label.layer?.cornerRadius = 6
        label.layer?.masksToBounds = true
        label.addSubview(text)
        label.isHidden = true
        capsule.isHidden = true
        addSubview(label)
        addSubview(capsule)
        addTrackingArea(NSTrackingArea(rect: .zero, options: [.activeAlways, .inVisibleRect, .mouseEnteredAndExited,
                                                               .mouseMoved, .enabledDuringMouseDrag],
                                       owner: self))
        NotificationCenter.default.addObserver(self, selector: #selector(reloadCapsule),
                                               name: .micaLanguageDidChange, object: nil)
    }

    required init?(coder: NSCoder) { fatalError() }

    @objc private func reloadCapsule() {
        let hidden = capsule.isHidden
        let origin = capsule.frame.origin
        capsule.removeFromSuperview()
        capsule = makeCapsule()
        capsule.setFrameOrigin(origin)
        capsule.isHidden = hidden
        if let magnifier {
            addSubview(capsule, positioned: .above, relativeTo: magnifier)
        } else {
            addSubview(capsule)
        }
    }

    var actionTitles: [String] {
        let row: NSView?
        if #available(macOS 26.0, *), let glass = capsule as? NSGlassEffectView {
            row = glass.contentView
        } else {
            row = capsule.subviews.first
        }
        return row?.subviews.compactMap { ($0 as? NSButton)?.title } ?? []
    }

    var capsuleState: (isHidden: Bool, origin: CGPoint, isAboveMagnifier: Bool) {
        let above: Bool
        if let magnifier, let mIndex = subviews.firstIndex(of: magnifier),
           let cIndex = subviews.firstIndex(of: capsule) {
            above = cIndex > mIndex
        } else {
            above = subviews.contains(capsule)
        }
        return (capsule.isHidden, capsule.frame.origin, above)
    }

    private func makeCapsule() -> NSView {
        let actions = [("SC_SAVE", "square.and.arrow.down", "⌘S", #selector(saveImage)),
                       ("SC_CANCEL", "xmark", "Esc", #selector(leave)),
                       ("SC_COPY", "doc.on.doc", "↩", #selector(copyImage))]
        let row = NSView()
        var x: CGFloat = 5
        for (key, symbol, shortcut, action) in actions {
            let title = L10n.tr(key)
            let button = NSButton(title: title, target: self, action: action)
            button.image = NSImage(systemSymbolName: symbol, accessibilityDescription: nil)
            button.imagePosition = .imageLeading
            button.imageHugsTitle = true
            button.font = .systemFont(ofSize: 13, weight: .medium)
            button.isBordered = false
            button.bezelStyle = .inline
            button.toolTip = "\(title)  \(shortcut)"
            button.setAccessibilityLabel(title)
            button.sizeToFit()
            let width = max(72, ceil(button.frame.width) + 22)
            button.frame = CGRect(x: x, y: 5, width: width, height: 32)
            button.wantsLayer = true
            button.layer?.cornerRadius = 16
            if key == "SC_COPY" {
                button.contentTintColor = .white
                button.layer?.backgroundColor = blue.cgColor
            }
            row.addSubview(button)
            x += width + 2
        }
        let frame = CGRect(x: 0, y: 0, width: x + 3, height: 42)
        row.frame = frame
        if #available(macOS 26.0, *) {
            let glass = NSGlassEffectView(frame: frame)
            glass.cornerRadius = 21
            glass.contentView = row
            return glass
        }
        let effect = NSVisualEffectView(frame: frame)
        effect.material = .hudWindow
        effect.state = .active
        effect.blendingMode = .withinWindow
        effect.wantsLayer = true
        effect.layer?.cornerRadius = 21
        effect.layer?.masksToBounds = true
        effect.addSubview(row)
        return effect
    }

    func show(_ snapshot: DisplaySnapshot) {
        let lens = MagnifierView(snapshot)
        addSubview(lens, positioned: .below, relativeTo: capsule)
        magnifier = lens
        layer?.contentsScale = snapshot.scale
        CATransaction.begin()
        CATransaction.setDisableActions(true)
        background.frame = bounds
        background.contents = snapshot.cgImage
        for shape in [shade, border, handles] {
            shape.frame = bounds
            shape.contentsScale = snapshot.scale
        }
        border.lineWidth = 2 / snapshot.scale
        CATransaction.commit()
    }

    func clear() {
        magnifier?.removeFromSuperview()
        magnifier = nil
        session = nil
        background.contents = nil
        layer?.contents = nil
        for shape in [shade, border, handles] { shape.path = nil }
        label.isHidden = true
        capsule.isHidden = true
    }

    func updateMagnifier(at point: CGPoint?) {
        guard let point, capsule.isHidden || !capsule.frame.contains(point) else {
            magnifier?.isHidden = true
            return
        }
        magnifier?.follow(point, in: bounds, avoiding: capsule.isHidden ? .null : capsule.frame)
    }

    var sampledColor: String? {
        guard let magnifier, !magnifier.isHidden else { return nil }
        return magnifier.color
    }

    func render(rect: CGRect, editing: Bool, dimensions: String?, showActions: Bool, safeTop: CGFloat) {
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
            text.stringValue = dimensions
            let width = ceil(text.intrinsicContentSize.width) + 16
            let height: CGFloat = 24
            let outside = part.minY - height - 6
            let x = min(max(6, part.minX + (outside < top ? 8 : 0)), bounds.width - width - 6)
            let y = outside >= top ? outside : min(max(top, part.minY + 8), bounds.height - height - 6)
            label.frame = CGRect(x: x, y: y, width: width, height: height)
            let textHeight = ceil(text.intrinsicContentSize.height)
            text.frame = CGRect(x: 0, y: (height - textHeight) / 2, width: width, height: textHeight)
            labelClickable = outside >= top
        }
        capsule.isHidden = !showActions
        if showActions {
            let size = capsule.frame.size
            let x = min(max(8, part.maxX - size.width), bounds.width - size.width - 8)
            let below = part.maxY + 8
            let above = part.minY - size.height - 8
            let inside = max(top, part.maxY - size.height - 8)
            let y = below + size.height <= bounds.height - 6 ? below : (above >= top ? above : inside)
            capsule.setFrameOrigin(CGPoint(x: x, y: y))
            if !label.isHidden && label.frame.intersects(capsule.frame) {
                label.setFrameOrigin(CGPoint(x: label.frame.minX, y: max(top, y - label.frame.height - 6)))
            }
        }
    }

    override func hitTest(_ point: NSPoint) -> NSView? {
        let hit = super.hitTest(point)
        if hit == label || hit == text { return self }
        return hit
    }

    private func onLabel(_ event: NSEvent) -> Bool {
        !label.isHidden && labelClickable && label.frame.contains(convert(event.locationInWindow, from: nil))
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
        if !capsule.isHidden && capsule.frame.contains(convert(event.locationInWindow, from: nil)) {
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

    @objc private func saveImage() { session?.save() }
    @objc private func leave() { session?.escape() }
    @objc private func copyImage() { session?.copyImage() }
}
