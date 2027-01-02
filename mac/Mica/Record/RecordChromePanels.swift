import AppKit
import MicaCore

class RecordPanel: NSPanel {
    init() {
        super.init(contentRect: .zero, styleMask: [.borderless, .nonactivatingPanel], backing: .buffered, defer: false)
        level = .statusBar
        isFloatingPanel = true
        hidesOnDeactivate = false
        isReleasedWhenClosed = false
        isOpaque = false
        backgroundColor = .clear
        animationBehavior = .none
        collectionBehavior = [.canJoinAllSpaces, .fullScreenAuxiliary, .stationary, .ignoresCycle]
    }

    override var canBecomeKey: Bool { false }
    override func constrainFrameRect(_ frameRect: NSRect, to screen: NSScreen?) -> NSRect { frameRect }

    func install(_ view: NSView, radius: CGFloat = 22) {
        setContentSize(view.frame.size)
        AccessibilityStyle.applyChromeContrast(to: view, cornerRadius: radius)
        if #available(macOS 26.0, *) {
            let glass = NSGlassEffectView(frame: view.bounds)
            glass.cornerRadius = radius
            glass.contentView = view
            contentView = glass
            return
        }
        let effect = NSVisualEffectView(frame: view.bounds)
        effect.material = .hudWindow
        effect.state = .active
        effect.blendingMode = .withinWindow
        effect.wantsLayer = true
        effect.layer?.cornerRadius = radius
        effect.layer?.masksToBounds = true
        effect.addSubview(view)
        contentView = effect
    }

    func button(icon: Int?, key: String, scale: CGFloat, action: Selector, shortcut: String = "") -> NSButton {
        let button = NSButton(title: "", target: self, action: action)
        let name = L10n.tr(key).components(separatedBy: "  ").first!
        button.toolTip = name + shortcut
        button.setAccessibilityLabel(name)
        button.isBordered = false
        button.refusesFirstResponder = true
        if let icon {
            button.image = MicaIcons.template(icon, scale: scale)
            button.imagePosition = .imageOnly
        }
        button.wantsLayer = true
        button.layer?.cornerRadius = 15
        return button
    }

    static func elapsed(_ duration: TimeInterval) -> String {
        String(format: "%02d:%02d", Int(duration) / 60, Int(duration) % 60)
    }

    static func size(_ bytes: Int) -> String { String(format: "%.1f MB", Double(bytes) / 1_000_000) }
}

final class RecordFramePanel: RecordPanel {
    private final class Border: NSView {
        var state = RecordSessionState.ready
        private var panel: RecordFramePanel { window as! RecordFramePanel }
        private var area: CGRect { bounds.insetBy(dx: 7, dy: 7) }
        override func acceptsFirstMouse(for event: NSEvent?) -> Bool { true }
        override func mouseDown(with event: NSEvent) {
            panel.beginDrag(at: NSEvent.mouseLocation, flags: event.modifierFlags)
        }
        override func mouseDragged(with event: NSEvent) { panel.drag(to: NSEvent.mouseLocation) }
        override func mouseUp(with event: NSEvent) {
            panel.anchor = nil
            panel.updateTracking(event.modifierFlags)
        }

        func edges(_ point: CGPoint) -> AnnotationEdges {
            guard bounds.contains(point) else { return [] }
            var sides = AnnotationEdges()
            if abs(point.x - area.minX) <= 7 { sides.insert(.left) }
            if abs(point.x - area.maxX) <= 7 { sides.insert(.right) }
            if abs(point.y - area.maxY) <= 7 { sides.insert(.top) }
            if abs(point.y - area.minY) <= 7 { sides.insert(.bottom) }
            return sides
        }

        override func resetCursorRects() {
            if state.live {
                addCursorRect(bounds, cursor: .openHand)
                return
            }
            guard state == .ready else { return }
            let xs = [bounds.minX, area.minX + 7, area.maxX - 7, bounds.maxX]
            let ys = [bounds.minY, area.minY + 7, area.maxY - 7, bounds.maxY]
            for x in 0..<3 {
                for y in 0..<3 {
                    let rect = CGRect(x: xs[x], y: ys[y], width: xs[x + 1] - xs[x], height: ys[y + 1] - ys[y])
                    addCursorRect(rect, cursor: edges(CGPoint(x: rect.midX, y: rect.midY)).cursor)
                }
            }
        }

        override func draw(_ dirtyRect: NSRect) {
            let color: NSColor = state == .recording ? .systemRed : (state == .paused ? .systemOrange : .systemBlue)
            if state == .ready {
                NSColor.black.withAlphaComponent(0.01).setFill()
                bounds.fill()
            }
            if state.live {
                NSColor.black.withAlphaComponent(0.01).setStroke()
                let hitBand = NSBezierPath(rect: area)
                hitBand.lineWidth = 14
                hitBand.stroke()
                color.setFill()
                let width = min(52, area.width)
                let grip = CGRect(x: area.midX - width / 2, y: area.maxY - 3, width: width, height: 7)
                NSBezierPath(roundedRect: grip, xRadius: 3, yRadius: 3).fill()
            }
            color.setStroke()
            let path = NSBezierPath(rect: area.insetBy(dx: -1, dy: -1))
            path.lineWidth = AccessibilityStyle.selectionBorderWidth(scale: 1)
            if state != .recording { path.setLineDash([6, 4], count: 2, phase: 0) }
            path.stroke()
            guard state == .ready else { return }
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

    private let border = Border()
    private var localMonitor: Any?
    private var globalMonitor: Any?
    private var anchor: (CGPoint, CGRect, AnnotationEdges)?
    private var request: RecordRequest
    var onChange: ((RecordRequest) -> Void)?

    init(_ request: RecordRequest) {
        self.request = request
        super.init()
        hasShadow = false
        AccessibilityStyle.redrawOnChange(border)
        border.setAccessibilityHelp(L10n.tr("MAC_REC_PAN"))
        contentView = border
        setFrame(request.geometry.toAppKit(request.selection).insetBy(dx: -7, dy: -7), display: true)
    }

    func show(_ state: RecordSessionState) {
        stopTracking()
        border.state = state
        border.needsDisplay = true
        invalidateCursorRects(for: border)
        if state == .ready || state.live {
            let events: NSEvent.EventTypeMask = [.flagsChanged, .mouseMoved]
            globalMonitor = NSEvent.addGlobalMonitorForEvents(matching: events) { [weak self] event in
                self?.updateTracking(event.modifierFlags)
            }
            localMonitor = NSEvent.addLocalMonitorForEvents(matching: events) { [weak self] event in
                self?.updateTracking(event.modifierFlags)
                return event
            }
            updateTracking(NSEvent.modifierFlags)
        }
        orderFrontRegardless()
    }

    deinit { MainActor.assumeIsolated { stopTracking() } }

    override func close() {
        stopTracking()
        super.close()
    }

    func stopTracking() {
        if let localMonitor { NSEvent.removeMonitor(localMonitor) }
        if let globalMonitor { NSEvent.removeMonitor(globalMonitor) }
        localMonitor = nil
        globalMonitor = nil
        anchor = nil
        ignoresMouseEvents = true
    }

    private func updateTracking(_ flags: NSEvent.ModifierFlags) {
        guard anchor == nil else { return }
        let option = flags.contains(.option)
        let active = border.state == .ready ? !option : option && !border.edges(mouseLocationOutsideOfEventStream).isEmpty
        if ignoresMouseEvents == active { ignoresMouseEvents = !active }
    }

    func beginDrag(at point: CGPoint, flags: NSEvent.ModifierFlags) {
        let sides = border.edges(convertPoint(fromScreen: point))
        if border.state.live {
            guard flags.contains(.option), !sides.isEmpty else { return }
            anchor = (point, request.pixels, [])
            return
        }
        guard border.state == .ready, !flags.contains(.option) else { return }
        anchor = (point, request.pixels, sides)
    }

    func drag(to delta: CGPoint) {
        guard let (point, rect, sides) = anchor else { return }
        let dx = ((delta.x - point.x) * request.scale / 2).rounded() * 2
        let dy = ((point.y - delta.y) * request.scale / 2).rounded() * 2
        let left = sides.contains(.left) ? max(0, min(rect.minX + dx, rect.maxX - 32)) : rect.minX
        let top = sides.contains(.top) ? max(0, min(rect.minY + dy, rect.maxY - 32)) : rect.minY
        let right = sides.contains(.right) ? min(request.display.width * request.scale, max(rect.maxX + dx, left + 32)) : rect.maxX
        let bottom = sides.contains(.bottom) ? min(request.display.height * request.scale, max(rect.maxY + dy, top + 32)) : rect.maxY
        let resized = CGRect(x: left, y: top, width: right - left, height: bottom - top)
        request.resize(to: sides.isEmpty ? rect.offsetBy(dx: dx, dy: dy) : resized)
        setFrame(request.geometry.toAppKit(request.selection).insetBy(dx: -7, dy: -7), display: true)
        onChange?(request)
    }

    func restore(_ request: RecordRequest) {
        anchor = nil
        self.request = request
        setFrame(request.geometry.toAppKit(request.selection).insetBy(dx: -7, dy: -7), display: true)
    }

    #if MICA_SELF_TEST
    var testRequest: RecordRequest { request }
    func testAlpha(at point: CGPoint) -> CGFloat {
        let size = border.bounds.size
        let image = NSBitmapImageRep(bitmapDataPlanes: nil, pixelsWide: Int(size.width), pixelsHigh: Int(size.height),
                                     bitsPerSample: 8, samplesPerPixel: 4, hasAlpha: true, isPlanar: false,
                                     colorSpaceName: .deviceRGB, bytesPerRow: 0, bitsPerPixel: 0)!
        NSGraphicsContext.saveGraphicsState()
        NSGraphicsContext.current = NSGraphicsContext(bitmapImageRep: image)
        border.draw(border.bounds)
        NSGraphicsContext.restoreGraphicsState()
        return image.colorAt(x: Int(point.x), y: Int(point.y))?.alphaComponent ?? -1
    }
    #endif
}

final class RecordCountdownPanel: RecordPanel {
    var skip: (() -> Void)?
    private let counter = NSButton()

    override init() {
        super.init()
        counter.frame = CGRect(x: 0, y: 0, width: 96, height: 96)
        counter.font = .monospacedDigitSystemFont(ofSize: 48, weight: .semibold)
        counter.isBordered = false
        counter.target = self
        counter.action = #selector(start)
        counter.toolTip = L10n.tr("REC_START").components(separatedBy: "  ").first! + "  ↩"
        counter.setAccessibilityLabel(counter.toolTip)
        install(counter, radius: 48)
    }

    func show(_ seconds: Int, in area: CGRect) {
        counter.title = String(seconds)
        counter.setAccessibilityValue(L10n.format("C_DELAY_SEC", seconds))
        setFrameOrigin(CGPoint(x: area.midX - 48, y: area.midY - 48))
        orderFrontRegardless()
    }

    @objc private func start() { skip?() }
}

enum RecordAction: Int {
    case format, rate, audio, cursor, highlight, countdown, start, cancel, mute, pause, discard, stop, hdr
}

final class RecordBarPanel: RecordPanel {
    var onAction: ((RecordAction, Int) -> Void)?
    private let status = NSTextField(labelWithString: "")
    private let details = NSTextField(labelWithString: "")
    private var state = RecordSessionState.ready
    private var format = RecordFormat.mp4
    private var rate = 0
    private(set) var controls = [RecordAction: NSButton]()

    override init() {
        super.init()
        isMovableByWindowBackground = true
        status.font = .monospacedDigitSystemFont(ofSize: 13, weight: .semibold)
        details.font = .monospacedDigitSystemFont(ofSize: 12, weight: .regular)
        details.textColor = .secondaryLabelColor
    }

    func render(_ state: RecordSessionState, request: RecordRequest, config: RecordConfig, muted: Bool) {
        let origin = frame.origin
        self.state = state
        format = request.format
        rate = format == .mp4 ? config.fps : config.gifFPS
        controls.removeAll()
        let row = NSView()
        row.setAccessibilityElement(true)
        row.setAccessibilityRole(.toolbar)
        row.setAccessibilityLabel(L10n.tr("P_RECORD"))
        status.setAccessibilityLabel(L10n.tr(state == .ready ? "SC_SIZE" : "P_RECORD"))
        details.setAccessibilityLabel(L10n.tr("P_FORMAT"))
        var x: CGFloat = 12
        func append(_ view: NSView, width: CGFloat) {
            view.frame = CGRect(x: x, y: 7, width: width, height: 30)
            row.addSubview(view)
            x += width + 4
        }
        func popup(_ action: RecordAction, _ key: String, _ values: [String], selected: Int) {
            let choice = NSPopUpButton()
            choice.addItems(withTitles: values)
            choice.selectItem(at: selected)
            choice.isBordered = false
            choice.tag = action.rawValue
            choice.target = self
            choice.action = #selector(pressControl)
            choice.toolTip = L10n.tr(key)
            choice.setAccessibilityLabel(choice.toolTip)
            controls[action] = choice
            let longest = values.map { ($0 as NSString).size(withAttributes: [.font: choice.font!]).width }.max()!
            append(choice, width: max(choice.fittingSize.width + 8, ceil(longest) + 24))
        }
        func control(_ action: RecordAction, _ icon: Int?, _ key: String, _ shortcut: String = "",
                     selected: Bool = false, color: NSColor = .systemBlue) {
            let button = button(icon: icon, key: key, scale: request.scale, action: #selector(pressControl), shortcut: shortcut)
            button.tag = action.rawValue
            button.setAccessibilitySelected(action == .pause ? state == .paused : selected && action != .start && action != .stop)
            if selected {
                button.contentTintColor = .white
                button.layer?.backgroundColor = color.cgColor
            }
            if action == .countdown {
                button.title = "\(config.countdown)s"
                button.setAccessibilityValue(L10n.format("C_DELAY_SEC", config.countdown))
            }
            if action == .highlight {
                button.image = NSImage(systemSymbolName: "cursorarrow.click", accessibilityDescription: button.toolTip)
                button.isEnabled = config.cursor
            }
            controls[action] = button
            append(button, width: 32)
        }
        let hdr = config.hdr && request.supportsHDR
        if request.supportsHDR && (state == .ready || state.live) {
            let badge = NSButton(title: hdr ? "HDR" : "SDR", target: self, action: #selector(pressControl))
            badge.bezelStyle = .rounded
            badge.isBordered = state == .ready
            badge.tag = RecordAction.hdr.rawValue
            badge.isEnabled = state == .ready
            badge.toolTip = L10n.tr("MAC_REC_HDR")
            badge.setAccessibilityLabel(badge.toolTip)
            badge.setAccessibilityValue(badge.title)
            controls[.hdr] = badge
            append(badge, width: max(state.live ? 42 : 60, badge.fittingSize.width))
        }
        status.textColor = .labelColor
        if state == .ready {
            dimensions(request)
            append(status, width: max(94, status.fittingSize.width + 4))
            popup(.format, "P_FORMAT", ["MP4", "GIF"], selected: format == .mp4 ? 0 : 1)
            let rates = format == .mp4 ? RecordConfig.videoRates : RecordConfig.gifRates
            popup(.rate, "P_FPS", rates.map { "\($0) fps" }, selected: rates.firstIndex(of: rate)!)
            if format == .mp4 {
                popup(.audio, "P_AUDIO", RecordAudioMode.allCases.map { L10n.tr($0.titleKey) },
                      selected: RecordAudioMode.allCases.firstIndex(of: config.audio)!)
            }
            x += 4
            control(.cursor, IC_CURSOR, "REC_CURSOR", selected: config.cursor)
            control(.highlight, nil, "REC_CLICK_FX", selected: config.cursor && config.clickFX && !hdr)
            if hdr { controls[.highlight]?.isEnabled = false }
            control(.countdown, nil, "REC_COUNTDOWN", selected: config.countdown > 0)
            x += 6
            control(.start, IC_REC, "REC_START", "  ↩", selected: true, color: .systemRed)
            control(.cancel, IC_CLOSE, "REC_CANCEL", "  Esc")
        }
        if state == .countdown || state == .saving {
            status.stringValue = L10n.tr(state == .saving ? "REC_SAVING" : "REC_COUNTDOWN")
            append(status, width: status.fittingSize.width + 8)
            if state == .countdown {
                control(.start, IC_PLAY, "REC_START", "  ↩")
                control(.cancel, IC_CLOSE, "REC_CANCEL", "  Esc")
            }
        }
        if state.live {
            status.stringValue = state == .paused ? L10n.tr("REC_PAUSED") + " 00:00" : "● REC 00:00"
            status.textColor = state == .paused ? .systemOrange : .systemRed
            append(status, width: max(92, status.fittingSize.width + 8))
            append(details, width: 186)
            control(.cursor, IC_CURSOR, "REC_CURSOR", selected: config.cursor)
            if format == .mp4 && config.audio != .off {
                let icon = config.audio == .mic ? (muted ? IC_MIC_OFF : IC_MIC) : (muted ? IC_VOLUME_OFF : IC_VOLUME)
                control(.mute, icon, muted ? "REC_UNMUTE" : "REC_MUTE", selected: muted)
            }
            let paused = state == .paused
            control(.pause, paused ? IC_PLAY : IC_PAUSE, paused ? "REC_RESUME" : "REC_PAUSE", "  ⌃⇧P")
            x += 6
            control(.discard, IC_TRASH, "REC_DISCARD")
            control(.stop, IC_STOP, "REC_STOP", selected: true, color: .systemRed)
        }
        row.frame = CGRect(x: 0, y: 0, width: x + 8, height: 44)
        install(row)
        setFrameOrigin(origin)
    }

    func dimensions(_ request: RecordRequest) {
        status.stringValue = "\(request.width) × \(request.height)"
    }

    func update(duration: TimeInterval, bytes: Int) {
        let dot = AccessibilityStyle.reduceMotion || Int(duration).isMultiple(of: 2) ? "●" : "○"
        let text = state == .paused ? L10n.tr("REC_PAUSED") : dot + " REC"
        status.stringValue = text + " " + Self.elapsed(duration)
        details.stringValue = "\(format.rawValue.uppercased()) · \(rate) fps · \(Self.size(bytes))"
    }

    func place(near area: CGRect, in screen: CGRect) {
        let x = max(screen.minX, min(area.midX - frame.width / 2, screen.maxX - frame.width))
        let below = area.minY - frame.height - 10
        let y = below >= screen.minY ? below : min(area.maxY + 10, screen.maxY - frame.height - 10)
        setFrameOrigin(CGPoint(x: x.rounded(), y: y.rounded()))
    }

    @objc private func pressControl(_ sender: NSButton) {
        onAction?(RecordAction(rawValue: sender.tag)!, (sender as? NSPopUpButton)?.indexOfSelectedItem ?? 0)
    }
}

final class RecordToastPanel: RecordPanel {
    private(set) static var current: RecordToastPanel?
    private let result: RecordResult
    private let board: NSPasteboard
    private var dismissal: Timer?
    private(set) var buttons = [NSButton]()
    var reveal: (URL) -> Void = { NSWorkspace.shared.activateFileViewerSelecting([$0]) }
    var play: (URL) -> Void = { NSWorkspace.shared.open($0) }

    static func show(_ result: RecordResult, on screen: NSScreen, board: NSPasteboard, interrupted: Bool) {
        current?.close()
        let toast = RecordToastPanel(result, scale: screen.backingScaleFactor, board: board, interrupted: interrupted)
        current = toast
        toast.setFrameOrigin(CGPoint(x: screen.visibleFrame.maxX - toast.frame.width - 16, y: screen.visibleFrame.minY + 16))
        toast.orderFrontRegardless()
        toast.scheduleDismissal()
    }

    private init(_ result: RecordResult, scale: CGFloat, board: NSPasteboard, interrupted: Bool) {
        self.result = result
        self.board = board
        super.init()
        let copied = copyFile()
        let title = L10n.tr(copied ? "REC_SAVED_COPIED" : "REC_SAVED")
        let heading = NSTextField(labelWithString: title)
        heading.font = .systemFont(ofSize: 13, weight: .semibold)
        let width = max(330, heading.fittingSize.width + 66)
        let view = NSView(frame: CGRect(x: 0, y: 0, width: width, height: 124))
        heading.frame = CGRect(x: 16, y: 92, width: width - 60, height: 19)
        view.addSubview(heading)
        let file = NSTextField(labelWithString: result.url.lastPathComponent)
        file.lineBreakMode = .byTruncatingMiddle
        file.toolTip = result.url.path
        file.frame = CGRect(x: 16, y: 71, width: width - 60, height: 19)
        view.addSubview(file)
        let prefix = interrupted ? L10n.tr("MAC_REC_INTERRUPTED") + " · " : ""
        let info = NSTextField(labelWithString: prefix + Self.elapsed(result.duration) + " · " + Self.size(result.bytes))
        info.font = .monospacedDigitSystemFont(ofSize: 12, weight: .regular)
        info.textColor = .secondaryLabelColor
        info.frame = CGRect(x: 16, y: 51, width: width - 32, height: 18)
        view.addSubview(info)
        let actions = [(IC_COPY, "REC_COPY_FILE"), (IC_FOLDER, "REC_OPEN_DIR"),
                       (IC_PLAY, "REC_PLAY"), (IC_EXTERNAL, "REC_COPY_PATH")]
        for (i, entry) in actions.enumerated() {
            let button = button(icon: entry.0, key: entry.1, scale: scale, action: #selector(performAction))
            button.tag = i
            button.frame = CGRect(x: 12 + CGFloat(i) * 42, y: 10, width: 34, height: 30)
            buttons.append(button)
            view.addSubview(button)
        }
        let dismiss = button(icon: IC_CLOSE, key: "TR_CLOSE", scale: scale, action: #selector(close))
        dismiss.frame = CGRect(x: width - 38, y: 87, width: 28, height: 28)
        view.addSubview(dismiss)
        view.addTrackingArea(NSTrackingArea(rect: view.bounds, options: [.activeAlways, .mouseEnteredAndExited],
                                             owner: self, userInfo: nil))
        install(view, radius: 18)
    }

    private func copyFile() -> Bool {
        board.clearContents()
        return board.writeObjects([result.url as NSURL])
    }

    @objc private func performAction(_ sender: NSButton) {
        switch sender.tag {
        case 0: _ = copyFile()
        case 1: reveal(result.url)
        case 2: play(result.url)
        default:
            board.clearContents()
            board.setString(result.url.path, forType: .string)
        }
    }

    private func scheduleDismissal() {
        dismissal?.invalidate()
        dismissal = Timer.scheduledTimer(withTimeInterval: 6, repeats: false) { [weak self] _ in
            MainActor.assumeIsolated { self?.close() }
        }
    }

    override func mouseEntered(with event: NSEvent) { dismissal?.invalidate() }
    override func mouseExited(with event: NSEvent) { scheduleDismissal() }

    override func close() {
        dismissal?.invalidate()
        dismissal = nil
        super.close()
        if Self.current === self { Self.current = nil }
    }
}
