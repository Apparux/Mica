import AppKit
import AVFoundation

@MainActor enum GuidePermission: Int, CaseIterable {
    case screen, accessibility, microphone

    var title: String {
        switch self {
        case .screen: return L10n.tr("MAC_PERM_TITLE")
        case .accessibility: return PermissionState.accessibilityDisplayName
        case .microphone: return L10n.tr("REC_AUD_MIC")
        }
    }

    var allowed: Bool {
        switch self {
        case .screen: return PermissionState.granted
        case .accessibility: return PermissionState.accessibilityGranted
        case .microphone: return PermissionState.microphoneStatus == .authorized
        }
    }
}

@MainActor final class PermissionGuideWindowController: NSWindowController, NSWindowDelegate {
    final class Row: NSStackView {
        let heading = NSTextField(wrappingLabelWithString: "")
        let detail = NSTextField(wrappingLabelWithString: "")
        let status = NSTextField(labelWithString: "")
        let action = SettingsButton(title: "", target: nil, action: nil)

        init(_ kind: GuidePermission) {
            super.init(frame: .zero)
            let symbol = ["rectangle.dashed", "accessibility", "mic.fill"][kind.rawValue]
            let icon = NSImageView(image: NSImage(systemSymbolName: symbol, accessibilityDescription: nil)!)
            icon.symbolConfiguration = .init(pointSize: 22, weight: .medium)
            icon.contentTintColor = [NSColor.systemBlue, .systemIndigo, .systemOrange][kind.rawValue]
            icon.widthAnchor.constraint(equalToConstant: 30).isActive = true
            heading.font = .boldSystemFont(ofSize: 13)
            detail.font = .systemFont(ofSize: 12)
            detail.textColor = .secondaryLabelColor
            let labels = NSStackView(views: [heading, detail])
            labels.orientation = .vertical
            labels.alignment = .leading
            labels.spacing = 4
            for field in [heading, detail] { field.widthAnchor.constraint(equalToConstant: 264).isActive = true }
            status.font = .systemFont(ofSize: 12, weight: .medium)
            status.setAccessibilityTitleUIElement(heading)
            let badge = NSStackView(views: [status])
            badge.edgeInsets = NSEdgeInsets(top: 4, left: 8, bottom: 4, right: 8)
            badge.wantsLayer = true
            badge.layer?.backgroundColor = NSColor.systemGray.withAlphaComponent(0.13).cgColor
            AccessibilityStyle.applyChromeContrast(to: badge, cornerRadius: 10)
            action.tag = kind.rawValue
            spacing = 12
            for view in [icon, labels, NSView(), badge, action] { addArrangedSubview(view) }
        }

        required init?(coder: NSCoder) { fatalError() }
    }

    let rows = GuidePermission.allCases.map(Row.init)
    let warning = NSTextField(wrappingLabelWithString: "")
    private let heading = NSTextField(labelWithString: "")
    private lazy var reveal = SettingsButton(title: "", target: self, action: #selector(showInFinder))
    private lazy var restart = SettingsButton(title: "", target: self, action: #selector(checkAgain))
    private lazy var done = SettingsButton(title: "", target: self, action: #selector(close))
    private var dock: PermissionDockPanel?
    private let onRestart: () -> Void

    init(onRestart: @escaping () -> Void) {
        self.onRestart = onRestart
        let panel = NSWindow(contentRect: .zero, styleMask: [.titled, .closable, .fullSizeContentView],
                             backing: .buffered, defer: true)
        super.init(window: panel)
        panel.title = "Mica"
        panel.delegate = self
        panel.autorecalculatesKeyViewLoop = true
        panel.titlebarAppearsTransparent = true
        panel.titleVisibility = .hidden
        panel.isReleasedWhenClosed = false
        heading.font = .systemFont(ofSize: 20, weight: .semibold)
        let content = NSStackView(views: [heading])
        content.orientation = .vertical
        content.alignment = .leading
        content.spacing = 18
        for row in rows {
            row.action.target = self
            row.action.action = #selector(authorize(_:))
            content.addArrangedSubview(row)
        }
        let icon = NSImageView(image: NSApp.applicationIconImage)
        icon.imageScaling = .scaleProportionallyUpOrDown
        icon.widthAnchor.constraint(equalToConstant: 40).isActive = true
        icon.heightAnchor.constraint(equalToConstant: 40).isActive = true
        let url = AppBundle.bundleURL
        let path = NSTextField(labelWithString: (url.path as NSString).abbreviatingWithTildeInPath)
        path.lineBreakMode = .byTruncatingMiddle
        path.setContentCompressionResistancePriority(.defaultLow, for: .horizontal)
        path.textColor = .secondaryLabelColor
        path.toolTip = url.path
        path.setAccessibilityLabel(url.path)
        let info = NSStackView(views: [NSTextField(labelWithString: url.lastPathComponent), path])
        info.orientation = .vertical
        info.alignment = .leading
        info.spacing = 2
        let footer = NSStackView(views: [icon, info, NSView(), reveal])
        warning.textColor = .systemOrange
        warning.preferredMaxLayoutWidth = 610
        let actions = NSStackView(views: [NSView(), restart, done])
        done.keyEquivalent = "\u{1b}"
        for view in [footer, warning, actions] { content.addArrangedSubview(view) }
        for view in (rows as [NSStackView]) + [footer, actions] {
            view.widthAnchor.constraint(equalTo: content.widthAnchor).isActive = true
        }
        let container = panel.contentView!
        content.translatesAutoresizingMaskIntoConstraints = false
        container.addSubview(content)
        NSLayoutConstraint.activate([
            content.topAnchor.constraint(equalTo: container.topAnchor, constant: 34),
            content.leadingAnchor.constraint(equalTo: container.leadingAnchor, constant: 26),
            container.trailingAnchor.constraint(equalTo: content.trailingAnchor, constant: 26),
            container.bottomAnchor.constraint(equalTo: content.bottomAnchor, constant: 22)
        ])
        NotificationCenter.default.addObserver(self, selector: #selector(refresh), name: .micaLanguageDidChange, object: nil)
        NotificationCenter.default.addObserver(self, selector: #selector(refresh), name: NSApplication.didBecomeActiveNotification, object: nil)
        refresh()
        panel.center()
    }

    @available(*, unavailable)
    required init?(coder: NSCoder) { fatalError() }

    deinit {
        NotificationCenter.default.removeObserver(self)
        MainActor.assumeIsolated { dock?.close() }
    }

    func present() {
        NSApp.activate()
        refresh()
        showWindow(nil)
    }

    func windowWillClose(_ notification: Notification) {
        dock?.close()
        dock = nil
    }

    private func showDock(_ kind: GuidePermission) {
        let panel = PermissionDockPanel(kind) { [weak self] in self?.refresh() }
        panel.onClose = { [weak self] in self?.dock = nil }
        dock = panel
        panel.start()
    }

    #if MICA_SELF_TEST
    var testDockIsNil: Bool { dock == nil }
    var testDock: PermissionDockPanel? { dock }
    func testShowDock(_ kind: GuidePermission) { showDock(kind) }
    #endif

    @objc func refresh() {
        let replaced = PermissionState.isAppReplaced
        let temporary = PermissionState.isTemporaryCopy
        let blocked = replaced || temporary
        heading.stringValue = L10n.tr("MAC_PERMISSIONS")
        warning.stringValue = L10n.tr(replaced ? "MAC_PERM_CHANGED" : "MAC_PERM_TEMP")
        warning.isHidden = !blocked
        let microphone = PermissionState.microphoneStatus
        for (kind, row) in zip(GuidePermission.allCases, rows) {
            let allowed = kind.allowed
            let status: String
            switch kind {
            case _ where replaced: status = "MAC_PERM_RESTART"
            case _ where temporary: status = "MAC_PERM_INSTALL"
            case _ where allowed: status = "MAC_PERM_STATUS_OK"
            case .microphone where microphone != .notDetermined: status = "MAC_PERM_REFUSED"
            default: status = "MAC_PERM_OFF"
            }
            row.heading.stringValue = kind.title
            row.detail.stringValue = L10n.tr(["MAC_PERM_SCREEN", "MAC_PERM_AX", "MAC_PERM_MIC"][kind.rawValue])
            row.status.stringValue = L10n.tr(status)
            row.status.textColor = allowed && !blocked ? .systemGreen : .labelColor
            let request = (kind == .screen && !allowed) || (kind == .microphone && microphone == .notDetermined)
            row.action.title = L10n.tr(request ? "MAC_PERM_GRANT_BTN" : "MAC_PERM_OPEN_SETTINGS")
            row.action.isEnabled = !blocked
            row.action.setAccessibilityLabel(kind.title + " · " + row.action.title)
        }
        reveal.title = L10n.tr("MAC_PERM_FINDER")
        restart.title = L10n.tr("MAC_PERM_RECHECK")
        restart.isHidden = !replaced && (temporary || PermissionState.granted)
        done.title = L10n.tr(PermissionState.granted ? "OK_BTN" : "MAC_PERM_LATER")
        let buttons = rows.map(\.action) + [reveal, restart, done]
        let active = buttons.filter { $0.isEnabled && !$0.isHidden }
        for button in buttons {
            button.focusRingType = .exterior
            button.nextKeyView = nil
        }
        for (button, next) in zip(active, active.dropFirst() + [active[0]]) { button.nextKeyView = next }
        let panel = window!
        panel.initialFirstResponder = active.first
        panel.setContentSize(panel.contentView!.fittingSize)
        panel.layoutIfNeeded()
    }

    @objc private func authorize(_ sender: NSButton) {
        refresh()
        guard sender.isEnabled, let kind = GuidePermission(rawValue: sender.tag) else { return }
        dock?.close()
        if kind == .screen && !kind.allowed && PermissionState.request() { return refresh() }
        if kind == .microphone && PermissionState.microphoneStatus == .notDetermined {
            Task {
                _ = await PermissionState.requestMicrophoneAccess()
                refresh()
            }
            return
        }
        if !kind.allowed {
            showDock(kind)
        }
        switch kind {
        case .screen: PermissionState.openSettings()
        case .accessibility: PermissionState.openAccessibilitySettings()
        case .microphone: PermissionState.openMicrophoneSettings()
        }
    }

    @objc private func showInFinder() {
        NSWorkspace.shared.activateFileViewerSelecting([AppBundle.bundleURL])
    }

    @objc private func checkAgain() {
        refresh()
        if !restart.isHidden { onRestart() }
    }
}
