import AppKit
import Carbon

@MainActor final class DelayCountdownController: NSObject {
    private var panel: NSPanel?
    private var tip: NSPanel?
    private var link: CADisplayLink?
    private var timer: Timer?
    var hasDisplayLink: Bool { link != nil }
    var hasSecondTimer: Bool { timer != nil }
    private var escape: EventHotKeyRef?
    private var handler: EventHandlerRef?
    private var deadline: CFTimeInterval = 0
    private var duration: CFTimeInterval = 0
    private(set) var secondsRemaining = 0
    var hasActiveEscapeHotKey: Bool { escape != nil }
    var onChange: (() -> Void)?
    var onCapture: (() -> Void)?

    override init() {
        super.init()
        AccessibilityStyle.observe(self, #selector(refreshMotion))
    }

    func start(seconds: Int, on screen: NSScreen) -> NSPanel {
        if panel != nil || tip != nil || link != nil || escape != nil || handler != nil {
            cancel()
        }
        let frame = CGRect(x: screen.frame.midX - 36, y: screen.frame.maxY - screen.safeAreaInsets.top - 88,
                           width: 72, height: 72)
        let window = Self.makePanel(frame)
        let badge = Badge(frame: CGRect(origin: .zero, size: frame.size))
        badge.countdown = self
        window.contentView = badge
        panel = window
        let label = NSTextField(labelWithString: L10n.tr("DELAY_TIP"))
        label.font = .systemFont(ofSize: 12, weight: .medium)
        label.textColor = .white
        label.sizeToFit()
        let size = CGSize(width: ceil(label.frame.width) + 24, height: 28)
        let hint = Self.makePanel(CGRect(x: frame.midX - size.width / 2, y: frame.minY - size.height - 8,
                                         width: size.width, height: size.height))
        hint.ignoresMouseEvents = true
        hint.contentView?.wantsLayer = true
        hint.contentView?.layer?.backgroundColor = Badge.base.cgColor
        AccessibilityStyle.applyChromeContrast(to: hint.contentView!, cornerRadius: 14, dark: true)
        label.setFrameOrigin(CGPoint(x: 12, y: (size.height - label.frame.height) / 2))
        hint.contentView?.addSubview(label)
        tip = hint

        var type = EventTypeSpec(eventClass: OSType(kEventClassKeyboard), eventKind: UInt32(kEventHotKeyPressed))
        let status = InstallEventHandler(GetApplicationEventTarget(), { _, event, context in
            var key = EventHotKeyID()
            let result = GetEventParameter(event, EventParamName(kEventParamDirectObject),
                                           EventParamType(typeEventHotKeyID), nil,
                                           MemoryLayout<EventHotKeyID>.size, nil, &key)
            guard result == noErr, key.signature == 0x4D444C59 else { return OSStatus(eventNotHandledErr) }
            let controller = Unmanaged<DelayCountdownController>.fromOpaque(context!).takeUnretainedValue()
            MainActor.assumeIsolated { controller.cancel() }
            return noErr
        }, 1, &type, Unmanaged.passUnretained(self).toOpaque(), &handler)
        let id = EventHotKeyID(signature: 0x4D444C59, id: 1)
        if status != noErr || RegisterEventHotKey(UInt32(kVK_Escape), 0, id, GetApplicationEventTarget(),
                                                    OptionBits(kEventHotKeyExclusive), &escape) != noErr {
            NSLog("Countdown Escape registration failed")
        }
        duration = Double(seconds)
        deadline = CACurrentMediaTime() + duration
        secondsRemaining = seconds
        refreshMotion()
        onChange?()
        return window
    }

    @objc private func refreshMotion() {
        guard let badge = panel?.contentView else { return }
        link?.invalidate()
        link = nil
        timer?.invalidate()
        timer = nil
        badge.needsDisplay = true
        if AccessibilityStyle.reduceMotion {
            tick()
            return
        }
        let displayLink = badge.displayLink(target: self, selector: #selector(tick))
        displayLink.add(to: .main, forMode: .common)
        link = displayLink
    }

    private static func makePanel(_ frame: CGRect) -> NSPanel {
        let window = NSPanel(contentRect: frame, styleMask: [.borderless, .nonactivatingPanel],
                             backing: .buffered, defer: false)
        window.level = NSWindow.Level(rawValue: NSWindow.Level.statusBar.rawValue + 1)
        window.collectionBehavior = [.canJoinAllSpaces, .fullScreenAuxiliary]
        window.hidesOnDeactivate = false
        window.isMovable = false
        window.animationBehavior = .none
        window.isOpaque = false
        window.backgroundColor = .clear
        window.hasShadow = true
        return window
    }

    @objc private func tick() {
        let remaining = deadline - CACurrentMediaTime()
        if remaining <= 0 {
            captureNow()
            return
        }
        let seconds = Int(ceil(remaining))
        if seconds != secondsRemaining {
            secondsRemaining = seconds
            onChange?()
        }
        panel?.contentView?.needsDisplay = true
        if AccessibilityStyle.reduceMotion {
            let interval = remaining - Double(seconds - 1)
            let next = Timer(timeInterval: interval, target: self, selector: #selector(tick), userInfo: nil, repeats: false)
            RunLoop.main.add(next, forMode: .common)
            timer = next
        }
    }

    func captureNow() {
        guard panel != nil else { return }
        cancel()
        onCapture?()
    }

    func cancel() {
        if let escape { UnregisterEventHotKey(escape) }
        escape = nil
        if let handler { RemoveEventHandler(handler) }
        handler = nil
        link?.invalidate()
        link = nil
        timer?.invalidate()
        timer = nil
        tip?.close()
        tip = nil
        panel?.close()
        panel = nil
        CATransaction.flush()
        secondsRemaining = 0
        onChange?()
    }

    private final class Badge: NSView {
        static let base = NSColor(srgbRed: 15/255, green: 23/255, blue: 42/255, alpha: 1)
        weak var countdown: DelayCountdownController?
        private var hovered = false

        override init(frame: CGRect) {
            super.init(frame: frame)
            setAccessibilityElement(true)
            setAccessibilityRole(.button)
            setAccessibilityLabel(L10n.tr("DELAY_TIP"))
            AccessibilityStyle.applyChromeContrast(to: self, cornerRadius: 36, dark: true)
            addTrackingArea(NSTrackingArea(rect: .zero, options: [.activeAlways, .inVisibleRect, .mouseEnteredAndExited],
                                           owner: self))
        }

        required init?(coder: NSCoder) { fatalError() }
        override func accessibilityValue() -> Any? {
            L10n.format("C_DELAY_SEC", countdown?.secondsRemaining ?? 0)
        }
        override func accessibilityPerformPress() -> Bool {
            countdown?.captureNow()
            return true
        }
        override func acceptsFirstMouse(for event: NSEvent?) -> Bool { true }
        override func mouseDown(with event: NSEvent) { countdown?.captureNow() }
        override func rightMouseDown(with event: NSEvent) { countdown?.cancel() }
        override func mouseEntered(with event: NSEvent) {
            hovered = true
            countdown?.tip?.orderFrontRegardless()
        }
        override func mouseExited(with event: NSEvent) {
            hovered = false
            countdown?.tip?.orderOut(nil)
        }

        override func draw(_ dirtyRect: NSRect) {
            guard let countdown else { return }
            Self.base.setFill()
            NSBezierPath(ovalIn: bounds).fill()
            let track = NSBezierPath(ovalIn: bounds.insetBy(dx: 4, dy: 4))
            track.lineWidth = 3
            NSColor(srgbRed: 30/255, green: 41/255, blue: 59/255, alpha: 1).setStroke()
            track.stroke()
            let fraction = AccessibilityStyle.reduceMotion ? 1 : max(0, countdown.deadline - CACurrentMediaTime()) / countdown.duration
            let arc = NSBezierPath()
            arc.appendArc(withCenter: CGPoint(x: 36, y: 36), radius: 32, startAngle: 90, endAngle: 90 + fraction * 360)
            arc.lineWidth = 3
            arc.lineCapStyle = .round
            let color = hovered ? NSColor(srgbRed: 59/255, green: 130/255, blue: 246/255, alpha: 1)
                                : NSColor(srgbRed: 37/255, green: 99/255, blue: 235/255, alpha: 1)
            (AccessibilityStyle.increaseContrast ? NSColor.white : color).setStroke()
            arc.stroke()
            let seconds = countdown.secondsRemaining
            let text = NSAttributedString(string: String(seconds), attributes: [
                .font: NSFont.monospacedDigitSystemFont(ofSize: seconds < 10 ? 34 : 27, weight: .bold),
                .foregroundColor: NSColor.white
            ])
            let size = text.size()
            text.draw(at: CGPoint(x: 36 - size.width / 2, y: 36 - size.height / 2))
        }
    }
}
