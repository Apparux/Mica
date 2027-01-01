import AppKit

final class UpdateNoticePanel: NSPanel {
    private let release: UpdateRelease
    var onClose: (() -> Void)?
    var onSkip: (() -> Void)?
    override var canBecomeKey: Bool { true }

    init(_ release: UpdateRelease, on screen: NSScreen) {
        self.release = release
        let frame = screen.visibleFrame
        super.init(contentRect: CGRect(origin: frame.origin, size: .zero),
                   styleMask: [.borderless, .nonactivatingPanel], backing: .buffered, defer: false)
        level = .statusBar
        hidesOnDeactivate = false
        isReleasedWhenClosed = false
        isOpaque = false
        backgroundColor = .clear
        hasShadow = true
        animationBehavior = AccessibilityStyle.reduceMotion ? .none : .utilityWindow
        autorecalculatesKeyViewLoop = true

        let heading = NSTextField(labelWithString: L10n.tr("UPD_BALLOON_TITLE"))
        heading.font = .systemFont(ofSize: 14, weight: .semibold)
        title = heading.stringValue
        setAccessibilityLabel(title)
        let versions = NSTextField(labelWithString: "v\(UpdateChecker.current) → \(release.tag)")
        versions.textColor = .secondaryLabelColor
        let dismiss = SettingsButton(title: "×", target: self, action: #selector(close))
        dismiss.isBordered = false
        dismiss.setAccessibilityLabel(L10n.tr("TR_CLOSE"))
        dismiss.keyEquivalent = "\u{1b}"
        let top = NSStackView(views: [heading, NSView(), dismiss])
        let later = SettingsButton(title: L10n.tr("UPD_LATER_BTN"), target: self, action: #selector(close))
        let skip = SettingsButton(title: L10n.tr("UPD_SKIP_BTN"), target: self, action: #selector(skipVersion))
        let open = SettingsButton(title: L10n.tr(release.dmg == nil || !MacSignatureVerifier.canInstall ? "MAC_DOWNLOAD" : "U_INSTALL_BTN"), target: self, action: #selector(download))
        let actions = NSStackView(views: [skip, later, open])
        for button in [skip, later, open] { button.setAccessibilityLabel(button.title) }
        let stack = NSStackView(views: [top, versions, actions])
        stack.orientation = .vertical
        stack.alignment = .leading
        stack.edgeInsets = NSEdgeInsets(top: 14, left: 16, bottom: 14, right: 16)
        top.trailingAnchor.constraint(equalTo: stack.trailingAnchor, constant: -16).isActive = true
        let effect = NSVisualEffectView()
        effect.material = .popover
        effect.state = .active
        effect.wantsLayer = true
        effect.layer?.cornerRadius = 14
        effect.layer?.masksToBounds = true
        stack.translatesAutoresizingMaskIntoConstraints = false
        effect.addSubview(stack)
        NSLayoutConstraint.activate([
            stack.leadingAnchor.constraint(equalTo: effect.leadingAnchor),
            stack.trailingAnchor.constraint(equalTo: effect.trailingAnchor),
            stack.topAnchor.constraint(equalTo: effect.topAnchor),
            stack.bottomAnchor.constraint(equalTo: effect.bottomAnchor)
        ])
        contentView = effect
        let size = effect.fittingSize
        setFrame(CGRect(x: frame.maxX - size.width - 16, y: frame.minY + 16,
                        width: size.width, height: size.height), display: false)
        AccessibilityStyle.applyChromeContrast(to: stack, cornerRadius: 14)
        initialFirstResponder = open
        open.nextKeyView = dismiss
        dismiss.nextKeyView = skip
        skip.nextKeyView = later
        later.nextKeyView = open
    }

    @objc private func download() {
        close()
        NotificationCenter.default.post(name: UpdateConfig.install, object: release)
    }

    @objc private func skipVersion() {
        UpdateConfig.shared.skipUpdate = release.tag
        onSkip?()
        close()
    }

    override func cancelOperation(_ sender: Any?) { close() }

    override func close() {
        super.close()
        onClose?()
    }
}
