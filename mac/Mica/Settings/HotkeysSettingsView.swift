import AppKit

final class HotkeysSettingsView: SettingsPage {
    var onRecording: ((Bool) -> Void)?
    var conflict: ((HotkeyAction) -> Bool)?
    private var fields = [HotkeyRecorderControl]()
    private lazy var fullscreen = SettingsButton(checkboxWithTitle: title("H_FULLSCREEN"), target: self, action: #selector(toggle))
    private let hint = NSTextField(labelWithString: "")

    override init() {
        super.init()
        let heading = NSTextField(labelWithString: title("P_GLOBAL"))
        heading.font = .boldSystemFont(ofSize: 13)
        row(heading, SettingsButton(title: title("P_BUILTIN"), target: self, action: #selector(showBuiltIn)))
        let names = ["H_CAPTURE", "H_COPY", "H_QUICK", "H_DELAY", "H_PICK", "H_OCR", "H_OCRCOPY",
                     "H_PIN", "H_TOGGLE", "H_PIN_THROUGH", "H_RECORD"]
        for (action, key) in zip(HotkeyAction.allCases, names) {
            let field = HotkeyRecorderControl(action, label: title(key))
            field.onRecording = { [weak self] active in
                self?.onRecording?(active)
                if !active { self?.refresh() }
            }
            fields.append(field)
            row(NSTextField(labelWithString: title(key)), field, field.warning)
        }
        hint.font = .systemFont(ofSize: 12)
        addArrangedSubview(hint)
        separator()
        addArrangedSubview(fullscreen)
    }

    required init?(coder: NSCoder) { fatalError() }

    func refresh() {
        fullscreen.state = config.blockFullscreen ? .on : .off
        let bindings = fields.map { HotkeyBinding(config[$0.binding]) }
        var failed = false
        for (field, binding) in zip(fields, bindings) {
            let duplicate = binding?.isUnset == false && bindings.filter { $0 == binding }.count > 1
            let issue = duplicate || conflict?(field.binding) == true
            field.refresh(conflict: issue)
            if issue { failed = true }
        }
        hint.textColor = failed ? .systemRed : .secondaryLabelColor
        hint.stringValue = title(failed ? "ST_HK_FAILED" : "MAC_HK_HINT")
    }

    @objc private func toggle() {
        config.blockFullscreen = fullscreen.state == .on
        window?.makeFirstResponder(nil)
    }

    override func resetPage() {
        window?.makeFirstResponder(nil)
        onRecording?(true)
        for action in HotkeyAction.allCases {
            switch action {
            case .capture: config[action] = "Ctrl+Alt+A"
            case .pin: config[action] = "Ctrl+Alt+P"
            default: config[action] = "none"
            }
        }
        config.blockFullscreen = false
        config.hotkeysWarned = ""
        onRecording?(false)
        refresh()
    }

    static func builtInShortcuts() -> [(keys: String, description: String)] {
        func clean(_ key: String) -> String {
            L10n.tr(key).trimmingCharacters(in: CharacterSet(charactersIn: " :："))
        }
        let redo = L10n.tr("TIP_REDO").components(separatedBy: "  ").first!
        return [
            ("", clean("SC_G_CAPTURE")),
            ("Enter / ⌘C", clean("SC_COPY")),
            ("⌘S", clean("SC_SAVE")),
            ("⌘T", clean("SC_PIN")),
            ("⌘O", clean("SC_OCR")),
            ("⌘L", clean("SC_LONG")),
            ("⇧⌘C", clean("H_OCRCOPY")),
            ("⇧⌘O", clean("PRIVACY_CAPTURE")),
            ("⌘A", clean("MAC_SC_SELECT_TEXT")),
            ("⌘R", clean("SC_SIZE")),
            ("⇧⌘R", clean("SC_REC")),
            ("⇧⌘G", clean("SC_GIF")),
            ("⌃⇧P", ["REC_PAUSE", "REC_RESUME"].map { clean($0).components(separatedBy: "  ").first! }.joined(separator: " / ")),
            ("⌘1–⌘9", clean("MAC_SC_TOOLS")),
            ("⌘Z / ⇧⌘Z", "\(clean("SC_UNDO")) / \(redo)"),
            ("⌘E", clean("P_ANNO_REEDIT")),
            ("⇧⌘B", clean("SC_BEAUTIFY")),
            ("⌘B / ⌘I / ⌘U", clean("MAC_SC_TEXT_STYLE")),
            ("+ / -", clean("MAC_SC_NUM_STEP")),
            ("⌫", clean("MAC_SC_DELETE")),
            ("C", clean("SC_COLOR")),
            ("Shift", "HEX ↔ RGB"),
            ("← ↑ ↓ → / WASD", clean("SC_NUDGE")),
            ("Esc", clean("SC_CANCEL")),
            ("", clean("SC_G_PIN")),
            ("Space", clean("PIN_EDIT_TITLE")),
            (clean("MAC_K_WHEEL_PINCH"), clean("SC_ZOOM")),
            (clean("MAC_K_CMD_WHEEL"), clean("SC_OPACITY")),
            ("⌘0", clean("PM_RESET").components(separatedBy: "\t").first!),
            ("⌘R / ⇧⌘R", clean("SC_PIN_ROTATE")),
            ("⇧⌘H / ⇧⌘V", clean("SC_PIN_FLIP")),
            ("⌘T", clean("SC_PIN_THROUGH")),
            (clean("K_DBL_ESC"), clean("MAC_SC_PIN_CLOSE"))
        ]
    }

    static func shortcutsAlert() -> NSAlert {
        let commands = Self.builtInShortcuts()
        let grid = NSGridView(views: commands.map { keys, description in
            let label = NSTextField(labelWithString: description)
            if keys.isEmpty { label.font = .boldSystemFont(ofSize: 13) }
            return [label, NSTextField(labelWithString: keys)]
        })
        grid.column(at: 1).xPlacement = .trailing
        grid.columnSpacing = 30
        grid.rowSpacing = 6
        grid.setFrameSize(grid.fittingSize)
        let alert = NSAlert()
        alert.messageText = L10n.tr("P_BUILTIN")
        let scroll = NSScrollView(frame: CGRect(x: 0, y: 0, width: grid.frame.width + 20, height: min(460, grid.frame.height)))
        scroll.drawsBackground = false
        scroll.hasVerticalScroller = true
        scroll.documentView = grid
        grid.scrollToVisible(grid.row(at: 0).cell(at: 0).contentView!.frame)
        alert.accessoryView = scroll
        alert.addButton(withTitle: L10n.tr("OK_BTN"))
        return alert
    }

    @objc private func showBuiltIn() {
        window?.makeFirstResponder(nil)
        Self.shortcutsAlert().runModal()
    }
}
