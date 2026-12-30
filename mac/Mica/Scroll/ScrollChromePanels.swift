import AppKit
import MicaCore

class ScrollPanel: NSPanel {
    init() {
        super.init(contentRect: .zero, styleMask: [.borderless, .nonactivatingPanel], backing: .buffered, defer: false)
        isFloatingPanel = true
        hidesOnDeactivate = false
        level = .statusBar
        backgroundColor = .clear
        isOpaque = false
        isReleasedWhenClosed = false
        animationBehavior = .none
        collectionBehavior = [.canJoinAllSpaces, .fullScreenAuxiliary, .stationary, .ignoresCycle]
    }

    override var canBecomeKey: Bool { false }
    override func constrainFrameRect(_ frameRect: NSRect, to screen: NSScreen?) -> NSRect { frameRect }
}

final class ScrollFramePanel: ScrollPanel {
    private final class Border: NSView {
        override func acceptsFirstMouse(for event: NSEvent?) -> Bool { true }
        override func mouseDown(with event: NSEvent) { (window as? ScrollFramePanel)?.beginDrag() }
        override func mouseDragged(with event: NSEvent) { (window as? ScrollFramePanel)?.drag(finish: false) }
        override func mouseUp(with event: NSEvent) { (window as? ScrollFramePanel)?.drag(finish: true) }
        override func draw(_ dirtyRect: NSRect) {
            let area = bounds.insetBy(dx: 7, dy: 7)
            let blue = NSColor.systemBlue
            blue.setStroke()
            let path = NSBezierPath(rect: area.insetBy(dx: -1, dy: -1))
            path.lineWidth = AccessibilityStyle.selectionBorderWidth(scale: 1)
            path.stroke()
            guard let panel = window as? ScrollFramePanel, !panel.locked else { return }
            NSColor.white.setFill()
            for x in [area.minX, area.midX, area.maxX] {
                for y in [area.minY, area.midY, area.maxY] where x != area.midX || y != area.midY {
                    let dot = NSBezierPath(ovalIn: CGRect(x: x - 4, y: y - 4, width: 8, height: 8))
                    dot.lineWidth = 1.5
                    dot.fill()
                    dot.stroke()
                }
            }
        }
    }

    private var request: ScrollCaptureRequest
    private var anchor: (point: CGPoint, sides: AnnotationEdges)?
    private var monitors = [Any]()
    private(set) var locked = false
    var onBegin: (() -> Bool)?
    var onChange: ((CGRect, Bool) -> Void)?

    init(_ request: ScrollCaptureRequest) {
        self.request = request
        super.init()
        hasShadow = false
        let border = Border()
        AccessibilityStyle.redrawOnChange(border)
        contentView = border
        acceptsMouseMovedEvents = true
        setFrame(request.geometry.toAppKit(request.selection).insetBy(dx: -7, dy: -7), display: true)
        if let global = NSEvent.addGlobalMonitorForEvents(matching: .mouseMoved, handler: { [weak self] _ in
            self?.follow()
        }) { monitors.append(global) }
        if let local = NSEvent.addLocalMonitorForEvents(matching: .mouseMoved, handler: { [weak self] event in
            self?.follow()
            return event
        }) { monitors.append(local) }
        follow()
    }

    func lock() {
        locked = true
        ignoresMouseEvents = true
        for monitor in monitors { NSEvent.removeMonitor(monitor) }
        monitors.removeAll()
        contentView?.needsDisplay = true
    }

    private var pointer: CGPoint { request.geometry.toQuartz(AppKitPt(point: NSEvent.mouseLocation)).point }

    private func edges(at point: CGPoint) -> AnnotationEdges {
        let region = request.selection
        guard region.insetBy(dx: -7, dy: -7).contains(point) else { return [] }
        var edges = AnnotationEdges()
        if abs(region.minX - point.x) <= 7 { edges.insert(.left) }
        if abs(region.maxX - point.x) <= 7 { edges.insert(.right) }
        if abs(region.minY - point.y) <= 7 { edges.insert(.top) }
        if abs(region.maxY - point.y) <= 7 { edges.insert(.bottom) }
        return edges
    }

    private func follow() {
        guard !locked, anchor == nil else { return }
        let sides = edges(at: pointer)
        if ignoresMouseEvents != sides.isEmpty { ignoresMouseEvents = sides.isEmpty }
        if !sides.isEmpty { sides.cursor.set() }
    }

    private func beginDrag() {
        let sides = edges(at: pointer)
        guard !sides.isEmpty, onBegin?() == true else { return }
        anchor = (pointer, sides)
    }

    private func drag(finish: Bool) {
        guard let anchor else { return }
        let scale = request.scale
        let dx = ((pointer.x - anchor.point.x) * scale).rounded() / scale
        let dy = ((pointer.y - anchor.point.y) * scale).rounded() / scale
        let region = request.selection, display = request.display
        let minimum = 32 / scale
        let left = anchor.sides.contains(.left) ? max(display.minX, min(region.minX + dx, region.maxX - minimum)) : region.minX
        let top = anchor.sides.contains(.top) ? max(display.minY, min(region.minY + dy, region.maxY - minimum)) : region.minY
        let right = anchor.sides.contains(.right) ? min(display.maxX, max(region.maxX + dx, left + minimum)) : region.maxX
        let bottom = anchor.sides.contains(.bottom) ? min(display.maxY, max(region.maxY + dy, top + minimum)) : region.maxY
        let rect = CGRect(x: left, y: top, width: right - left, height: bottom - top)
        setFrame(request.geometry.toAppKit(rect).insetBy(dx: -7, dy: -7), display: true)
        if finish {
            self.anchor = nil
            request.selection = rect
            follow()
        }
        onChange?(rect, finish)
    }
}

enum ScrollAction: Int, CaseIterable {
    case auto, ocr, ocrCopy, edit, pin, save, close, copy
}

final class ScrollBarPanel: ScrollPanel {
    let message = NSButton()
    var requestAccess = PermissionState.requestAccessibilityPrompt
    var openSettings = PermissionState.openAccessibilitySettings
    private let dimensions = NSTextField(labelWithString: "")
    private let scale: CGFloat
    private(set) var buttons = [NSButton]()
    private var autoIcon = IC_SCROLL_DOWN
    var onAction: ((ScrollAction, Bool) -> Void)?

    init(scale: CGFloat, canEdit: Bool) {
        self.scale = scale
        super.init()
        let row = NSView()
        row.setAccessibilityElement(true)
        row.setAccessibilityRole(.toolbar)
        row.setAccessibilityLabel(L10n.tr("SC_LONG"))
        AccessibilityStyle.applyChromeContrast(to: row, cornerRadius: 20)
        let icons = [IC_SCROLL_DOWN, IC_OCR, IC_OCRCOPY, IC_PEN, IC_PIN, IC_SAVE, IC_CLOSE, IC_OK]
        let tips = ["LONG_AUTO_TIP", "TIP_OCR", "TIP_OCRCOPY", "LONG_TIP_EDIT", "TIP_PIN", "TIP_SAVE", "TIP_QUIT", "TIP_COPY"]
        var x: CGFloat = 10
        for item in ScrollAction.allCases {
            if item == .edit && !canEdit { continue }
            let index = item.rawValue
            let title = item == .copy ? L10n.tr("S_FINISH") : ""
            let button = NSButton(title: title, target: self, action: #selector(click))
            button.image = MicaIcons.template(icons[index], scale: scale)
            button.imagePosition = item == .copy ? .imageLeading : .imageOnly
            button.isBordered = false
            button.tag = index
            button.isEnabled = item == .close
            let tip = L10n.tr(tips[index]).components(separatedBy: "  ").first!
            let shortcut = item == .copy ? "  ↩" : item == .close ? "  Esc" : ""
            button.toolTip = tip + shortcut
            button.setAccessibilityLabel(tip)
            let width = item == .copy ? max(74, button.fittingSize.width + 14) : 32
            button.frame = CGRect(x: x, y: 7, width: width, height: 30)
            button.wantsLayer = true
            button.layer?.cornerRadius = 15
            if item == .copy {
                button.contentTintColor = .white
                button.layer?.backgroundColor = NSColor(srgbRed: 0.08, green: 0.53, blue: 0.31, alpha: 1).cgColor
            }
            buttons.append(button)
            row.addSubview(button)
            x += width + (item == .auto || item == .edit ? 10 : 4)
        }
        let font = NSFont.systemFont(ofSize: 12, weight: .medium)
        let longest = ["LONG_HINT", "MAC_LONG_AX", "MAC_LONG_TARGET", "LONG_LOST_ACROSS"].map {
            ceil((L10n.tr($0) as NSString).size(withAttributes: [.font: font]).width)
        }.max()!
        let width = max(x + 6, longest + 138)
        let shift = floor((width - x - 6) / 2)
        for button in buttons { button.frame.origin.x += shift }
        row.frame = CGRect(x: 0, y: 0, width: width, height: 68)
        dimensions.font = .monospacedDigitSystemFont(ofSize: 11, weight: .medium)
        dimensions.textColor = .secondaryLabelColor
        dimensions.frame = CGRect(x: 14, y: 44, width: 98, height: 16)
        message.frame = CGRect(x: 112, y: 41, width: width - 122, height: 22)
        message.title = L10n.tr("LONG_HINT")
        message.setAccessibilityLabel(message.title)
        dimensions.setAccessibilityLabel(L10n.tr("SC_SIZE"))
        message.font = font
        message.isBordered = false
        message.wantsLayer = true
        message.layer?.cornerRadius = 10
        message.target = self
        message.action = #selector(settings)
        row.addSubview(dimensions)
        row.addSubview(message)
        setContentSize(row.frame.size)
        if #available(macOS 26.0, *) {
            let glass = NSGlassEffectView(frame: row.bounds)
            glass.cornerRadius = 20
            glass.contentView = row
            contentView = glass
            return
        }
        let effect = NSVisualEffectView(frame: row.bounds)
        effect.material = .hudWindow
        effect.state = .active
        effect.wantsLayer = true
        effect.layer?.cornerRadius = 20
        effect.layer?.masksToBounds = true
        effect.addSubview(row)
        contentView = effect
    }

    @objc private func click(_ sender: NSButton) {
        onAction?(ScrollAction(rawValue: sender.tag)!, NSEvent.modifierFlags.contains(.shift))
    }

    @objc private func settings() {
        guard message.title == L10n.tr("MAC_LONG_AX") else { return }
        requestAccess()
        openSettings()
    }

    func place(near region: CGRect, in visible: CGRect) {
        let x = min(max(visible.minX, region.midX - frame.width / 2), visible.maxX - frame.width)
        let below = region.minY - 12 - frame.height
        let above = region.maxY + 12
        let y = below >= visible.minY ? below : above + frame.height <= visible.maxY ? above : region.minY + 12
        setFrameOrigin(CGPoint(x: x.rounded(), y: min(max(visible.minY, y), visible.maxY - frame.height).rounded()))
    }

    func update(_ state: ScrollUpdate) {
        dimensions.stringValue = "\(state.width) × \(state.height)"
        message.title = L10n.tr(state.message)
        message.setAccessibilityLabel(message.title)
        buttons[0].setAccessibilitySelected(state.automatic)
        buttons[0].setAccessibilityLabel(L10n.tr(state.automatic ? "MAC_AUTO_PAUSE" : "LONG_AUTO_TIP"))
        message.contentTintColor = state.lost ? .white : state.message == "MAC_LONG_AX" ? .linkColor : .labelColor
        message.layer?.backgroundColor = state.lost ? NSColor.systemRed.cgColor : nil
        message.toolTip = state.message == "MAC_LONG_AX" ? L10n.tr("MAC_PERM_OPEN_SETTINGS") : nil
        let icon = state.automatic ? IC_PAUSE : state.across ? IC_SCROLL_RIGHT : IC_SCROLL_DOWN
        if autoIcon != icon {
            autoIcon = icon
            buttons[0].image = MicaIcons.template(icon, scale: scale)
        }
        buttons[0].contentTintColor = state.automatic ? .controlAccentColor : .labelColor
        for button in buttons { button.isEnabled = state.ready || button.tag == ScrollAction.close.rawValue }
    }
}

final class ScrollPreviewPanel: ScrollPanel {
    private final class Card: NSView {
        override var isFlipped: Bool { true }
        var preview: ScrollPreview?
        var across = false
        var lost = false

        override func draw(_ dirtyRect: NSRect) {
            guard let preview else { return }
            let path = NSBezierPath(roundedRect: bounds.insetBy(dx: 1, dy: 1), xRadius: 10, yRadius: 10)
            let color = NSColor.windowBackgroundColor
            color.setFill()
            path.fill()
            let edge = AccessibilityStyle.increaseContrast ? NSColor.labelColor : .separatorColor
            (lost ? NSColor.systemRed : edge).setStroke()
            path.lineWidth = lost || AccessibilityStyle.increaseContrast ? 2 : 1
            path.stroke()
            let target = bounds.insetBy(dx: 6, dy: 6)
            let context = NSGraphicsContext.current!.cgContext
            context.saveGState()
            NSBezierPath(roundedRect: target, xRadius: 4, yRadius: 4).addClip()
            context.translateBy(x: target.minX, y: target.maxY)
            context.scaleBy(x: 1, y: -1)
            context.draw(preview.image, in: CGRect(origin: .zero, size: target.size))
            context.restoreGState()
            if preview.faded {
                context.saveGState()
                context.clip(to: target)
                let size = min(28, across ? target.width : target.height)
                let start = target.origin
                let end = CGPoint(x: start.x + (across ? size : 0), y: start.y + (across ? 0 : size))
                NSGradient(starting: color, ending: color.withAlphaComponent(0))?.draw(from: start, to: end, options: [])
                context.restoreGState()
            }
            (lost ? NSColor.systemRed : NSColor.systemBlue).setFill()
            NSBezierPath(roundedRect: preview.mark, xRadius: 1, yRadius: 1).fill()
        }
    }

    private let card = Card()

    override init() {
        super.init()
        ignoresMouseEvents = true
        card.setAccessibilityElement(true)
        card.setAccessibilityRole(.image)
        card.setAccessibilityLabel(L10n.tr("P_TOOL_PREVIEW"))
        AccessibilityStyle.redrawOnChange(card)
        contentView = card
    }

    func update(_ state: ScrollUpdate, geometry: DisplayGeometry) {
        card.preview = state.preview
        guard let preview = state.preview else {
            orderOut(nil)
            return
        }
        card.across = state.across
        card.lost = state.lost
        setFrame(geometry.toAppKit(preview.card), display: true)
        card.needsDisplay = true
        orderFrontRegardless()
    }
}
