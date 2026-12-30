import AppKit

@MainActor final class PermissionGuideWindowController: NSWindowController {
    private let heading = NSTextField(labelWithString: "")
    private let body = NSTextField(wrappingLabelWithString: "")
    private let status = NSTextField(labelWithString: "")
    private lazy var grant = SettingsButton(title: "", target: self, action: #selector(authorize))
    private lazy var settings = SettingsButton(title: "", target: self, action: #selector(openSettings))
    private lazy var recheck = SettingsButton(title: "", target: self, action: #selector(checkAgain))
    private lazy var later = SettingsButton(title: "", target: self, action: #selector(close))
    private let onRestart: () -> Void

    init(onRestart: @escaping () -> Void) {
        self.onRestart = onRestart
        let panel = NSWindow(contentRect: .zero, styleMask: [.titled, .closable, .fullSizeContentView],
                             backing: .buffered, defer: true)
        super.init(window: panel)
        panel.title = "Mica"
        panel.autorecalculatesKeyViewLoop = true
        panel.initialFirstResponder = grant
        panel.titlebarAppearsTransparent = true
        panel.titleVisibility = .hidden
        panel.isReleasedWhenClosed = false

        let icon = NSImageView(image: NSApp.applicationIconImage)
        icon.imageScaling = .scaleProportionallyUpOrDown
        icon.widthAnchor.constraint(equalToConstant: 64).isActive = true
        icon.heightAnchor.constraint(equalToConstant: 64).isActive = true

        heading.font = .systemFont(ofSize: 20, weight: .semibold)
        body.alignment = .center
        body.textColor = .secondaryLabelColor
        body.widthAnchor.constraint(equalToConstant: 408).isActive = true
        status.font = .systemFont(ofSize: 12, weight: .medium)
        let badge = NSStackView(views: [status])
        badge.edgeInsets = NSEdgeInsets(top: 4, left: 10, bottom: 4, right: 10)
        badge.wantsLayer = true
        badge.layer?.cornerRadius = 11
        badge.layer?.backgroundColor = NSColor.systemGray.withAlphaComponent(0.13).cgColor

        AccessibilityStyle.applyChromeContrast(to: badge, cornerRadius: 11)
        status.setAccessibilityTitleUIElement(heading)
        grant.keyEquivalent = "\r"
        later.keyEquivalent = "\u{1b}"
        let actions = NSStackView(views: [later, settings, grant])
        actions.alignment = .firstBaseline
        let content = NSStackView(views: [icon, heading, body, badge, actions, recheck])
        content.orientation = .vertical
        content.alignment = .centerX
        content.spacing = 12
        content.setCustomSpacing(20, after: badge)
        let container = panel.contentView!
        content.translatesAutoresizingMaskIntoConstraints = false
        container.addSubview(content)
        NSLayoutConstraint.activate([
            content.topAnchor.constraint(equalTo: container.topAnchor, constant: 32),
            content.leadingAnchor.constraint(equalTo: container.leadingAnchor, constant: 32),
            container.trailingAnchor.constraint(equalTo: content.trailingAnchor, constant: 32),
            container.bottomAnchor.constraint(equalTo: content.bottomAnchor, constant: 24)
        ])
        NotificationCenter.default.addObserver(self, selector: #selector(refresh),
                                               name: .micaLanguageDidChange, object: nil)
        NotificationCenter.default.addObserver(self, selector: #selector(refresh),
                                               name: NSApplication.didBecomeActiveNotification, object: nil)
        refresh()
        panel.center()
    }

    @available(*, unavailable)
    required init?(coder: NSCoder) { fatalError() }

    func present() {
        NSApp.activate()
        refresh()
        showWindow(nil)
    }

    @objc private func refresh() {
        let granted = PermissionState.granted
        heading.stringValue = L10n.tr("MAC_PERM_TITLE")
        body.stringValue = L10n.tr("MAC_PERM_BODY")
        body.isHidden = granted
        status.stringValue = L10n.tr(granted ? "MAC_PERM_STATUS_OK" : "MAC_PERM_STATUS_DENIED")
        status.textColor = granted ? .systemGreen : .labelColor
        grant.title = L10n.tr(granted ? "OK_BTN" : "MAC_PERM_GRANT_BTN")
        grant.action = granted ? #selector(close) : #selector(authorize)
        settings.title = L10n.tr("MAC_PERM_OPEN_SETTINGS")
        recheck.title = L10n.tr("MAC_PERM_RECHECK")
        recheck.isHidden = granted
        later.title = L10n.tr("MAC_PERM_LATER")
        later.isHidden = granted
        let panel = window!
        panel.setContentSize(panel.contentView!.fittingSize)
    }

    @objc private func authorize() {
        if !PermissionState.request() { openSettings() }
        refresh()
    }

    @objc private func openSettings() {
        PermissionState.openSettings()
    }

    @objc private func checkAgain() {
        if PermissionState.granted {
            refresh()
            return
        }
        onRestart()
    }
}
