import AppKit
import Carbon

final class HotkeyRecorderControl: SettingsButton {
    let binding: HotkeyAction
    let warning = NSTextField(labelWithString: "")
    var onRecording: ((Bool) -> Void)?
    private var monitor: Any?

    init(_ binding: HotkeyAction, label: String) {
        self.binding = binding
        super.init(frame: .zero)
        bezelStyle = .rounded
        setAccessibilityLabel(label)
        toolTip = L10n.tr("MAC_HK_HINT")
        target = self
        action = #selector(record)
        widthAnchor.constraint(equalToConstant: 172).isActive = true
        AccessibilityStyle.redrawOnChange(self)
        warning.textColor = .systemRed
        warning.font = .boldSystemFont(ofSize: 16)
        warning.alignment = .center
        warning.widthAnchor.constraint(equalToConstant: 14).isActive = true
        NotificationCenter.default.addObserver(self, selector: #selector(lostFocus),
                                               name: NSWindow.didResignKeyNotification, object: nil)
    }

    required init?(coder: NSCoder) { fatalError() }

    func refresh(conflict: Bool) {
        let value = AppConfig.shared[binding]
        let key = HotkeyBinding(value)?.displayString ?? value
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
        monitor = NSEvent.addLocalMonitorForEvents(matching: [.keyDown, .flagsChanged, .leftMouseDown, .rightMouseDown]) {
            [weak self] event in
            guard let self else { return event }
            if event.type == .leftMouseDown || event.type == .rightMouseDown {
                window?.makeFirstResponder(nil)
                return event
            }
            readKey(event)
            return nil
        }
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
        return super.resignFirstResponder()
    }

    private func readKey(_ event: NSEvent) {
        let modifiers: [(NSEvent.ModifierFlags, Int, String)] = [
            (.control, controlKey, "⌃"), (.option, optionKey, "⌥"), (.shift, shiftKey, "⇧"), (.command, cmdKey, "⌘")
        ]
        let held = modifiers.filter { event.modifierFlags.contains($0.0) }
        if event.type == .flagsChanged {
            title = held.isEmpty ? L10n.tr("HKF_PRESS") : held.map { $0.2 }.joined()
            return
        }
        let config = AppConfig.shared
        switch Int(event.keyCode) {
        case kVK_Escape: break
        case kVK_Delete, kVK_ForwardDelete: config[binding] = "none"
        default:
            let flags = held.reduce(UInt32(0)) { $0 | UInt32($1.1) }
            guard let key = HotkeyBinding(keyCode: UInt32(event.keyCode), carbonModifiers: flags) else {
                NSSound.beep()
                return
            }
            config[binding] = key.iniString
        }
        window?.makeFirstResponder(nil)
    }
}
