import AppKit

final class HotkeysSettingsView: SettingsPage {
    var onRecording: ((Bool) -> Void)?
    var conflict: ((HotkeyAction) -> Bool)?
    private var fields = [HotkeyRecorderControl]()
    private lazy var fullscreen = NSButton(checkboxWithTitle: title("H_FULLSCREEN"), target: self, action: #selector(toggle))
    private let hint = NSTextField(labelWithString: "")

    override init() {
        super.init()
        let heading = NSTextField(labelWithString: title("P_GLOBAL"))
        heading.font = .boldSystemFont(ofSize: 13)
        row(heading, NSButton(title: title("P_BUILTIN"), target: self, action: #selector(showBuiltIn)))
        let names = ["H_CAPTURE", "H_COPY", "H_QUICK", "H_DELAY", "H_PICK"]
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
            config[action] = action == .capture ? "Ctrl+Alt+A" : "none"
        }
        config.blockFullscreen = false
        config.hotkeysWarned = ""
        onRecording?(false)
        refresh()
    }

    @objc private func showBuiltIn() {
        window?.makeFirstResponder(nil)
        let commands = [
            ("Enter / ⌘C", title("SC_COPY")), ("⌘S", title("SC_SAVE")), ("⌘A", title("MAC_SELECT_DISPLAY")),
            ("⌘R", title("SC_SIZE")), ("C", title("SC_COLOR")), ("Shift", "HEX ↔ RGB"),
            ("← ↑ ↓ → / WASD", title("SC_NUDGE")), ("Esc", title("SC_CANCEL"))
        ]
        let grid = NSGridView(views: commands.map { keys, description in
            [NSTextField(labelWithString: description), NSTextField(labelWithString: keys)]
        })
        grid.column(at: 1).xPlacement = .trailing
        grid.columnSpacing = 30
        grid.rowSpacing = 10
        grid.setFrameSize(grid.fittingSize)
        let alert = NSAlert()
        alert.messageText = title("P_BUILTIN")
        alert.accessoryView = grid
        alert.addButton(withTitle: L10n.tr("OK_BTN"))
        alert.runModal()
    }
}
