import AppKit

private final class SettingsWindow: NSWindow {
    override func performKeyEquivalent(with event: NSEvent) -> Bool {
        if event.modifierFlags.intersection(.deviceIndependentFlagsMask) == .command,
           event.charactersIgnoringModifiers == "w" {
            performClose(nil)
            return true
        }
        return super.performKeyEquivalent(with: event)
    }

    override func cancelOperation(_ sender: Any?) { performClose(sender) }
}

final class SettingsWindowController: NSWindowController, NSToolbarDelegate, NSWindowDelegate {
    enum Tab: String, CaseIterable {
        case general = "TAB_GENERAL", capture = "TAB_CAPTURE", hotkeys = "TAB_HOTKEYS"

        @MainActor var label: String {
            let text = L10n.tr(rawValue)
            // The shared Chinese tab also includes controls outside the Mac shortcuts page.
            return text == "控制" ? L10n.tr("SHORTCUTS_TITLE").replacingOccurrences(of: "Mica ", with: "") : text
        }
    }

    private let bar = NSToolbar(identifier: "MicaSettings")
    private var tab = Tab.general
    var onClose: (() -> Void)?
    var onRecording: ((Bool) -> Void)?
    var conflict: ((HotkeyAction) -> Bool)?

    init() {
        let panel = SettingsWindow(contentRect: .zero, styleMask: [.titled, .closable], backing: .buffered, defer: true)
        super.init(window: panel)
        panel.isReleasedWhenClosed = false
        panel.isRestorable = false
        panel.tabbingMode = .disallowed
        panel.animationBehavior = .none
        panel.delegate = self
        panel.toolbarStyle = .unifiedCompact
        panel.titlebarAppearsTransparent = true
        panel.titleVisibility = .hidden
        bar.displayMode = .iconOnly
        bar.delegate = self
        panel.toolbar = bar
        NotificationCenter.default.addObserver(self, selector: #selector(localize),
                                               name: .micaLanguageDidChange, object: nil)
    }

    required init?(coder: NSCoder) { fatalError() }

    func present(_ destination: Tab? = nil) {
        let first = !window!.isVisible
        if let destination { tab = destination }
        if first || destination != nil { reload() }
        if first { window!.center() }
        NSApp.activate()
        showWindow(nil)
    }

    func windowWillClose(_ notification: Notification) {
        window?.makeFirstResponder(nil)
        window?.contentView = nil
        onClose?()
    }

    private let pages = NSToolbarItem.Identifier("pages")
    private lazy var tabs = Tab.allCases.map { page in
        let button = NSButton(title: page.label, target: self, action: #selector(selectTab))
        button.isBordered = false
        button.font = .systemFont(ofSize: 13, weight: .medium)
        button.widthAnchor.constraint(greaterThanOrEqualToConstant: 88).isActive = true
        button.heightAnchor.constraint(equalToConstant: 28).isActive = true
        button.wantsLayer = true
        button.layer?.cornerRadius = 14
        return button
    }

    func toolbarAllowedItemIdentifiers(_ toolbar: NSToolbar) -> [NSToolbarItem.Identifier] {
        [.flexibleSpace, pages]
    }

    func toolbarDefaultItemIdentifiers(_ toolbar: NSToolbar) -> [NSToolbarItem.Identifier] {
        [.flexibleSpace, pages, .flexibleSpace]
    }

    func toolbar(_ toolbar: NSToolbar, itemForItemIdentifier id: NSToolbarItem.Identifier,
                 willBeInsertedIntoToolbar flag: Bool) -> NSToolbarItem? {
        let item = NSToolbarItem(itemIdentifier: id)
        item.view = NSStackView(views: tabs)
        return item
    }

    @objc private func selectTab(_ button: NSButton) {
        tab = Tab.allCases[tabs.firstIndex(of: button)!]
        reload()
    }

    @objc private func localize() {
        for (page, button) in zip(Tab.allCases, tabs) { button.title = page.label }
        reload()
    }

    private func reload() {
        let panel = window!
        panel.makeFirstResponder(nil)
        let page: SettingsPage
        switch tab {
        case .general: page = GeneralSettingsView()
        case .capture: page = CaptureSettingsView()
        case .hotkeys:
            let keys = HotkeysSettingsView()
            keys.onRecording = onRecording
            keys.conflict = conflict
            keys.refresh()
            page = keys
        }
        page.finish()
        for (page, button) in zip(Tab.allCases, tabs) {
            button.layer?.backgroundColor = page == tab ? NSColor.controlAccentColor.cgColor : nil
            button.contentTintColor = page == tab ? .white : .labelColor
        }
        panel.title = tab.label
        panel.contentView = page
        panel.setContentSize(page.fittingSize)
    }
}

class SettingsPage: NSStackView {
    let config = AppConfig.shared
    private let rowWidth: CGFloat = 520

    init() {
        super.init(frame: .zero)
        orientation = .vertical
        alignment = .leading
        spacing = 14
        edgeInsets = NSEdgeInsets(top: 22, left: 24, bottom: 20, right: 24)
    }

    required init?(coder: NSCoder) { fatalError() }

    func title(_ key: String) -> String {
        L10n.tr(key).trimmingCharacters(in: CharacterSet(charactersIn: " :："))
    }

    func row(_ leading: NSView, _ trailing: NSView...) {
        let line = NSStackView(views: [leading, NSView()] + trailing)
        line.alignment = .centerY
        line.widthAnchor.constraint(equalToConstant: rowWidth).isActive = true
        addArrangedSubview(line)
    }

    func separator() {
        let line = NSBox()
        line.boxType = .separator
        line.widthAnchor.constraint(equalToConstant: rowWidth).isActive = true
        addArrangedSubview(line)
    }

    func popup(_ items: [String], selected: Int, action: Selector) -> NSPopUpButton {
        let button = NSPopUpButton()
        button.isBordered = false
        button.alignment = .right
        button.addItems(withTitles: items)
        button.selectItem(at: selected)
        button.target = self
        button.action = action
        return button
    }

    func finish() {
        separator()
        let reset = NSButton(title: L10n.tr("DEFAULTS"), target: self, action: #selector(resetPage))
        reset.isBordered = false
        reset.contentTintColor = .linkColor
        addArrangedSubview(reset)
    }

    @objc func resetPage() { fatalError() }
}
