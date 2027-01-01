import AppKit
import Carbon

final class HotkeyRecorderControl: SettingsPage.ActionButton {
    let onCommit: (HotkeyBinding?) -> Bool
    let warning = NSTextField(labelWithString: "")
    var onRecording: ((Bool) -> Void)?
    private var monitor: Any?
    private var tap: CFMachPort?
    private var tapSource: CFRunLoopSource?

    init(label: String, onCommit: @escaping (HotkeyBinding?) -> Bool) {
        self.onCommit = onCommit
        super.init(frame: .zero)
        isBordered = false
        focusRingType = .exterior
        setAccessibilityLabel(label)
        toolTip = L10n.tr("MAC_HK_HINT")
        target = self
        action = #selector(record)
        widthAnchor.constraint(equalToConstant: 172).isActive = true
        warning.textColor = .systemRed
        warning.font = .boldSystemFont(ofSize: 16)
        warning.alignment = .center
        warning.widthAnchor.constraint(equalToConstant: 14).isActive = true
        NotificationCenter.default.addObserver(self, selector: #selector(lostFocus),
                                               name: NSWindow.didResignKeyNotification, object: nil)
    }

    required init?(coder: NSCoder) { fatalError() }

    deinit {
        NotificationCenter.default.removeObserver(self)
        if let monitor { NSEvent.removeMonitor(monitor) }
        stopTopRowTap()
    }

    func refresh(_ key: String, conflict: Bool = false) {
        title = key.isEmpty ? L10n.tr("SC_UNSET") : key
        warning.stringValue = conflict ? "!" : ""
        warning.toolTip = conflict ? L10n.tr("ST_HK_FAILED") : nil
        warning.setAccessibilityLabel(warning.toolTip)
        toolTip = L10n.tr(conflict ? "ST_HK_FAILED" : "MAC_HK_HINT")
        contentTintColor = conflict ? .systemRed : nil
    }

    @objc private func record() {
        guard monitor == nil, window!.makeFirstResponder(self) else { return }
        onRecording?(true)
        title = L10n.tr("HKF_PRESS")
        contentTintColor = .controlAccentColor
        needsDisplay = true
        monitor = NSEvent.addLocalMonitorForEvents(matching: [.keyDown, .systemDefined, .flagsChanged, .leftMouseDown, .rightMouseDown]) {
            [weak self] event in
            guard let self else { return event }
            if event.type == .leftMouseDown || event.type == .rightMouseDown {
                window?.makeFirstResponder(nil)
                return event
            }
            if event.type == .systemDefined || event.type == .keyDown {
                if let key = HotkeyBinding.topRow(event), PermissionState.accessibilityGranted {
                    guard key.down, !key.repeated else { return nil }
                    if let binding = HotkeyBinding(event: event, topRowCode: key.code), onCommit(binding) {
                        window?.makeFirstResponder(nil)
                    }
                    return nil
                }
                if event.type == .systemDefined { return event }
            }
            readKey(event)
            return nil
        }
        if PermissionState.accessibilityGranted { installTopRowTap() }
    }

    override func draw(_ dirtyRect: NSRect) {
        super.draw(dirtyRect)
        if monitor != nil {
            AccessibilityStyle.focusRingColor.setStroke()
            let border = NSBezierPath(roundedRect: bounds.insetBy(dx: 2, dy: 2), xRadius: 9, yRadius: 9)
            border.lineWidth = 2
            border.stroke()
        }
    }

    override var acceptsFirstResponder: Bool { true }

    @objc private func lostFocus(_ note: Notification) {
        if monitor != nil && note.object as? NSWindow == window { window?.makeFirstResponder(nil) }
    }

    override func resignFirstResponder() -> Bool {
        if let monitor {
            NSEvent.removeMonitor(monitor)
            self.monitor = nil
            onRecording?(false)
            needsDisplay = true
        }
        stopTopRowTap()
        return super.resignFirstResponder()
    }

    private func installTopRowTap() {
        guard tap == nil, PermissionState.accessibilityGranted else { return }
        let mask = (1 << CGEventType.keyDown.rawValue) | (1 << CGEventType.keyUp.rawValue) |
            (1 << NSEvent.EventType.systemDefined.rawValue)
        guard let port = CGEvent.tapCreate(tap: .cgSessionEventTap, place: .headInsertEventTap,
            options: .defaultTap, eventsOfInterest: CGEventMask(mask), callback: { _, type, event, context in
                let owner = Unmanaged<HotkeyRecorderControl>.fromOpaque(context!).takeUnretainedValue()
                return MainActor.assumeIsolated { owner.consumeTopRow(type, event) }
            }, userInfo: Unmanaged.passUnretained(self).toOpaque()) else { return }
        let source = CFMachPortCreateRunLoopSource(nil, port, 0)!
        CFRunLoopAddSource(CFRunLoopGetMain(), source, .commonModes)
        tap = port
        tapSource = source
    }

    private func stopTopRowTap() {
        if let tapSource { CFRunLoopSourceInvalidate(tapSource) }
        if let tap { CFMachPortInvalidate(tap) }
        tapSource = nil
        tap = nil
    }

    private func consumeTopRow(_ type: CGEventType, _ event: CGEvent) -> Unmanaged<CGEvent>? {
        if type == .tapDisabledByTimeout || type == .tapDisabledByUserInput {
            if PermissionState.accessibilityGranted, let tap { CGEvent.tapEnable(tap: tap, enable: true) }
            if !PermissionState.accessibilityGranted { stopTopRowTap() }
            return Unmanaged.passUnretained(event)
        }
        guard let keyEvent = NSEvent(cgEvent: event),
              let key = HotkeyBinding.topRow(keyEvent),
              event.flags.intersection([.maskCommand, .maskControl, .maskAlternate, .maskShift]).isEmpty else {
            return Unmanaged.passUnretained(event)
        }
        guard key.down, !key.repeated,
              let binding = HotkeyBinding(event: keyEvent, topRowCode: key.code) else { return nil }
        if onCommit(binding) { window?.makeFirstResponder(nil) }
        return nil
    }

    #if MICA_SELF_TEST
    var hasTopRowTap: Bool { tap != nil && tapSource != nil }
    func testBeginRecording() { record() }
    func testEndRecording() { _ = resignFirstResponder() }
    #endif

    private func readKey(_ event: NSEvent) {
        if event.type == .flagsChanged {
            let modifiers: [(NSEvent.ModifierFlags, String)] = [
                (.control, "⌃"), (.option, "⌥"), (.shift, "⇧"), (.command, "⌘")
            ]
            let held = modifiers.filter { event.modifierFlags.contains($0.0) }
            title = held.isEmpty ? L10n.tr("HKF_PRESS") : held.map { $0.1 }.joined()
            return
        }
        switch Int(event.keyCode) {
        case kVK_Escape: break
        case kVK_Delete: _ = onCommit(HotkeyBinding("none"))
        case kVK_ForwardDelete: _ = onCommit(nil)
        default:
            guard let key = HotkeyBinding(event: event), onCommit(key) else {
                NSSound.beep()
                return
            }
        }
        window?.makeFirstResponder(nil)
    }
}
