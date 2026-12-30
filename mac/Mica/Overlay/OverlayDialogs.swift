import AppKit

@MainActor final class OverlayDialogs: NSObject {
    private let presets = [(1920, 1080), (1600, 900), (1280, 720), (1080, 1080),
                           (1024, 768), (800, 600), (640, 480)]
    private let fields = (0..<4).map { _ in NSTextField() }

    static func confirmExit() -> Bool {
        let defaults = AppConfig.shared.defaults
        let alert = NSAlert()
        alert.messageText = L10n.tr("LEAVE_ASK")
        alert.addButton(withTitle: L10n.tr("LEAVE_YES"))
        alert.addButton(withTitle: L10n.tr("O_CANCEL_BTN")).keyEquivalent = "\u{1b}"
        alert.showsSuppressionButton = true
        let checkbox = alert.suppressionButton!
        checkbox.title = L10n.tr("LEAVE_KEEP")
        checkbox.state = .on
        alert.window.collectionBehavior = [.moveToActiveSpace, .fullScreenAuxiliary]
        NSApp.activate()
        let response = alert.runModal()
        if checkbox.state == .off { defaults.set(false, forKey: "exit_ask") }
        return response == .alertFirstButtonReturn
    }

    func precisionAlert(values: [Int]) -> NSAlert {
        let alert = NSAlert()
        alert.messageText = L10n.tr("SC_SIZE")
        alert.addButton(withTitle: L10n.tr("OK_BTN"))
        alert.addButton(withTitle: L10n.tr("O_CANCEL_BTN")).keyEquivalent = "\u{1b}"
        let form = NSView(frame: CGRect(x: 0, y: 0, width: 272, height: 112))
        for (index, title) in ["X", "Y", "W", "H"].enumerated() {
            let x = CGFloat(index % 2) * 144
            let y = CGFloat(80 - index / 2 * 36)
            let label = NSTextField(labelWithString: title)
            label.frame = CGRect(x: x, y: y + 3, width: 22, height: 20)
            let field = fields[index]
            field.frame = CGRect(x: x + 24, y: y, width: 104, height: 26)
            field.stringValue = String(values[index])
            field.font = .monospacedDigitSystemFont(ofSize: 14, weight: .regular)
            field.setAccessibilityLabel(title)
            field.setAccessibilityTitleUIElement(label)
            form.addSubview(label)
            form.addSubview(field)
        }
        let menu = NSPopUpButton(frame: CGRect(x: -2, y: 3, width: 276, height: 28), pullsDown: false)
        menu.autoenablesItems = false
        menu.addItem(withTitle: L10n.tr("SZ_PRESET"))
        menu.item(at: 0)?.isEnabled = false
        menu.addItems(withTitles: presets.map { "\($0.0) × \($0.1)" })
        menu.target = self
        menu.action = #selector(selectPreset(_:))
        menu.setAccessibilityLabel(L10n.tr("SZ_PRESET"))
        form.addSubview(menu)
        let controls: [NSView] = fields + [menu]
        for (field, next) in zip(fields, controls.dropFirst()) {
            field.nextKeyView = next
        }
        alert.accessoryView = form
        alert.window.initialFirstResponder = fields[0]
        return alert
    }

    func precision(_ rect: CGRect, scale: CGFloat) -> CGRect? {
        let values = [rect.minX, rect.minY, rect.width, rect.height].map { Int(($0 * scale).rounded()) }
        let alert = precisionAlert(values: values)
        let response = withExtendedLifetime(self) { alert.runModal() }
        guard response == .alertFirstButtonReturn else { return nil }
        let result = fields.enumerated().map { index, field in
            CGFloat(Int(field.stringValue.trimmingCharacters(in: .whitespaces)) ?? values[index]) / scale
        }
        return CGRect(x: result[0], y: result[1], width: max(1 / scale, result[2]), height: max(1 / scale, result[3]))
    }

    @objc private func selectPreset(_ sender: NSPopUpButton) {
        let size = presets[sender.indexOfSelectedItem - 1]
        fields[2].stringValue = String(size.0)
        fields[3].stringValue = String(size.1)
    }
}
