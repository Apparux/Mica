import AppKit

final class CaptureSettingsView: SettingsPage {
    var onClearHistory: (() -> Void)?
    final class PathField: NSTextField {
        override var acceptsFirstResponder: Bool { true }
        override var canBecomeKeyView: Bool { !isHiddenOrHasHiddenAncestor }
    }

    let path = PathField()
    private let delays = [1, 2, 3, 5, 10, 15, 30]
    private lazy var alsoSave = option(title("C_ALSO_SAVE"), action: #selector(update))
    private lazy var prefix = option(title("C_APP_NAME"), action: #selector(update))
    private lazy var confirm = option(title("C_EXIT_ASK"), action: #selector(update))
    private lazy var format = popup([], selected: -1, action: #selector(update))
    private lazy var source = popup(["C_APP_PROGRAM", "C_APP_TITLE"].map(L10n.tr), selected: 0, action: #selector(update))
    private lazy var delay = popup(delays.map { L10n.format("C_DELAY_SEC", $0) }, selected: 0, action: #selector(update))
    lazy var detect = popup(["C_DETECT_ELEMENTS", "C_DETECT_WINDOWS"].map(L10n.tr), selected: 0, action: #selector(update))
    private lazy var color = popup(["HEX  #3A4651", "RGB  58, 70, 81"], selected: 0, action: #selector(update))
    private lazy var hdr = option(title("MAC_HDR_OUTPUT"), action: #selector(updateHDR))
    private lazy var history = option(title("C_HISTORY_HEAD"), action: #selector(update))
    private lazy var clearHistory = actionButton(title("C_HISTORY_CLEAR"), action: #selector(clearCaptureHistory))

    override init() {
        super.init()
        let heading = NSTextField(labelWithString: title("C_FILES_GROUP"))
        heading.font = .boldSystemFont(ofSize: 13)
        row(heading)
        let change = actionButton(title("C_CHANGE"), action: #selector(choose))
        let open = actionButton(title("G_OPEN_DIR"), action: #selector(reveal))
        row(NSTextField(labelWithString: title("C_SAVE_DIR")), change, open)
        path.isEditable = false
        path.isSelectable = true
        path.lineBreakMode = .byTruncatingMiddle
        path.usesSingleLineMode = true
        path.setAccessibilityLabel(title("C_SAVE_DIR"))
        path.widthAnchor.constraint(equalToConstant: rowWidth).isActive = true
        setCustomSpacing(6, after: arrangedSubviews.last!)
        addArrangedSubview(path)
        addArrangedSubview(alsoSave)
        if #available(macOS 15, *) { addArrangedSubview(hdr) }
        separator()
        format.widthAnchor.constraint(equalToConstant: 275).isActive = true
        row(NSTextField(labelWithString: title("C_NAME")), format)
        row(prefix, source)
        separator()
        row(NSTextField(labelWithString: title("C_DETECT")), detect)
        addArrangedSubview(confirm)
        row(history, clearHistory)
        row(NSTextField(labelWithString: title("C_DELAY")), delay)
        row(NSTextField(labelWithString: title("P_FORMAT")), color)
        NotificationCenter.default.addObserver(self, selector: #selector(preview),
                                               name: NSPopUpButton.willPopUpNotification, object: format)
        NotificationCenter.default.addObserver(self, selector: #selector(refresh),
                                               name: NSWindow.didBecomeKeyNotification, object: nil)
        refresh()
    }

    required init?(coder: NSCoder) { fatalError() }

    deinit { NotificationCenter.default.removeObserver(self) }

    @objc private func preview() {
        final class Preview: UserDefaults {
            var template = ""
            override func string(forKey key: String) -> String? { key == "file_name" ? template : "" }
        }
        let date = Date()
        let sample = Preview()
        let names = FileNaming.templates.map { template in
            sample.template = template
            return FileNaming(defaults: sample, window: nil, date: date).baseName
        }
        format.removeAllItems()
        format.addItems(withTitles: names)
        format.selectItem(at: FileNaming.templates.firstIndex(of: config.defaults.string(forKey: "file_name")!) ?? 0)
    }

    @objc private func refresh() {
        let defaults = config.defaults
        let dir = defaults.string(forKey: "save_dir")!
        path.stringValue = dir.isEmpty ? URL.downloadsDirectory.appending(path: "Mica/Screenshots").path : dir
        path.toolTip = path.stringValue
        alsoSave.state = defaults.bool(forKey: "also_save") ? .on : .off
        prefix.state = defaults.bool(forKey: "app_name") ? .on : .off
        source.isEnabled = prefix.state == .on
        source.selectItem(at: defaults.integer(forKey: "app_title") == 0 ? 0 : 1)
        detect.selectItem(at: CaptureDetectMode.allCases.firstIndex(of: .current)!)
        confirm.state = defaults.bool(forKey: "exit_ask") ? .on : .off
        delay.selectItem(at: delays.firstIndex(of: defaults.integer(forKey: "capture_delay")) ?? 2)
        color.selectItem(at: defaults.bool(forKey: "color_hex") ? 0 : 1)
        hdr.state = config.hdrOutput ? .on : .off
        history.state = config.captureHistory ? .on : .off
        preview()
    }

    @objc private func choose() {
        let picker = NSOpenPanel()
        picker.canChooseDirectories = true
        picker.canChooseFiles = false
        picker.canCreateDirectories = true
        picker.directoryURL = URL(filePath: path.stringValue)
        picker.beginSheetModal(for: window!) { [weak self] response in
            guard response == .OK, let self, let url = picker.url else { return }
            config.defaults.set(url.path, forKey: "save_dir")
            config.defaults.removeObject(forKey: "last_dir")
            directoryChanged()
        }
    }

    private func directoryChanged() {
        NotificationCenter.default.post(name: .micaConfigDidChange, object: config, userInfo: ["key": "save_dir"])
        refresh()
    }

    @objc private func reveal() {
        do {
            let directory = try FileNaming(defaults: config.defaults, window: nil).directory()
            NSWorkspace.shared.open(directory)
        } catch {
            NSApp.presentError(error)
        }
    }

    @objc private func update() {
        let defaults = config.defaults
        defaults.set(alsoSave.state == .on, forKey: "also_save")
        defaults.set(FileNaming.templates[format.indexOfSelectedItem], forKey: "file_name")
        defaults.set(prefix.state == .on, forKey: "app_name")
        source.isEnabled = prefix.state == .on
        defaults.set(source.indexOfSelectedItem, forKey: "app_title")
        CaptureDetectMode.current = CaptureDetectMode.allCases[detect.indexOfSelectedItem]
        defaults.set(confirm.state == .on, forKey: "exit_ask")
        defaults.set(delays[delay.indexOfSelectedItem], forKey: "capture_delay")
        defaults.set(color.indexOfSelectedItem == 0, forKey: "color_hex")
        config.captureHistory = history.state == .on
    }

    @objc private func updateHDR() { config.hdrOutput = hdr.state == .on }

    @objc private func clearCaptureHistory() {
        onClearHistory?()
    }

    override func resetPage() {
        for key in ["save_dir", "last_dir", "also_save", "file_name", "app_name", "app_title",
                    "exit_ask", "capture_delay", "color_hex", "detect", "capture_history", "hdr_output"] {
            config.defaults.removeObject(forKey: key)
        }
        directoryChanged()
    }
}
