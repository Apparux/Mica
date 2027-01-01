import AppKit
import ServiceManagement

final class GeneralSettingsView: SettingsPage {
    private let languages = ["auto"] + L10n.languages
    private let themes = ["auto", "light", "dark"]
    private lazy var login = option("", action: #selector(toggleLogin))
    private let permission = NSTextField(labelWithString: "")
    private let accessibility = NSTextField(labelWithString: "")
    let hint = NSTextField(wrappingLabelWithString: L10n.tr("MAC_AUTOSTART_APPROVAL_HINT"))
    private lazy var loginSettings = actionButton(L10n.tr("MAC_PERM_OPEN_SETTINGS"), action: #selector(openLogin))
    private lazy var themeMenu = popup(["MAC_THEME_AUTO", "G_THEME_LIGHT", "G_THEME_DARK"].map(L10n.tr),
                                       selected: themes.firstIndex(of: config.theme) ?? 0, action: #selector(changeTheme))

    var onCheck: (() -> Void)?
    private var release: UpdateRelease?
    private lazy var automatic = option(L10n.tr("U_AUTO"), action: #selector(toggleAuto))
    private lazy var install = option(L10n.tr("U_AUTO_INSTALL"), action: #selector(toggleInstall))
    private let updateStatus = NSTextField(labelWithString: "")
    lazy var checkButton = actionButton(L10n.tr("U_CHECK_BTN"), action: #selector(check))
    private lazy var download = actionButton(L10n.tr("MAC_DOWNLOAD"), action: #selector(openDownload))

    override init() {
        super.init()
        spacing = 10
        let names = ["English", "简体中文", "繁體中文", "日本語", "한국어", "Français", "Deutsch", "Español"]
        let system = Bundle.preferredLocalizations(from: L10n.languages).first!
        let auto = L10n.format("G_LANG_AUTO", names[L10n.languages.firstIndex(of: system)!])
        let language = popup([auto] + names, selected: languages.firstIndex(of: config.lang) ?? 0,
                             action: #selector(changeLanguage))
        for button in [language, themeMenu] {
            button.widthAnchor.constraint(equalToConstant: 256).isActive = true
        }
        row(NSTextField(labelWithString: title("G_LANG")), language)
        row(NSTextField(labelWithString: title("G_THEME")), themeMenu)
        separator()
        login.setAccessibilityLabel(L10n.tr("MAC_AUTOSTART"))
        row(NSTextField(labelWithString: L10n.tr("MAC_AUTOSTART")), login)
        hint.textColor = .secondaryLabelColor
        hint.preferredMaxLayoutWidth = rowWidth
        addArrangedSubview(hint)
        addArrangedSubview(loginSettings)
        separator()
        for (key, label, action) in [("MAC_PERM_TITLE", permission, #selector(openPrivacy)),
                                       ("MAC_AX_TITLE", accessibility, #selector(openAccessibility))] {
            let settings = SettingsButton(title: L10n.tr("MAC_PERM_OPEN_SETTINGS"), target: self, action: action)
            settings.isBordered = false
            settings.contentTintColor = .linkColor
            let status = NSStackView(views: [NSTextField(labelWithString: L10n.tr(key)), label])
            status.orientation = .vertical
            status.alignment = .leading
            status.spacing = 3
            label.setAccessibilityTitleUIElement(status.arrangedSubviews[0])
            settings.setAccessibilityLabel(L10n.tr(key) + " · " + settings.title)
            label.font = .systemFont(ofSize: 12)
            row(status, settings)
        }
        separator()
        let heading = NSTextField(labelWithString: L10n.tr("MAC_ABOUT_UPDATES"))
        heading.font = .boldSystemFont(ofSize: 13)
        let project = SettingsButton(title: L10n.tr("P_GITHUB"), target: self, action: #selector(openProject))
        project.isBordered = false
        project.contentTintColor = .linkColor
        row(heading, project)
        let version = L10n.format("U_VERSION", "v" + UpdateChecker.current)
        let info = NSTextField(labelWithString: version + "  ·  " + L10n.tr("A_LICENSE"))
        info.setAccessibilityTitleUIElement(heading)
        addArrangedSubview(info)
        automatic.state = UpdateConfig.shared.autoUpdate ? .on : .off
        let note = NSTextField(wrappingLabelWithString: L10n.tr("U_HINT"))
        note.font = .systemFont(ofSize: 12)
        note.textColor = .secondaryLabelColor
        note.preferredMaxLayoutWidth = rowWidth
        automatic.setAccessibilityHelp(note.stringValue)
        row(automatic, checkButton)
        install.state = MacSignatureVerifier.canInstall && UpdateConfig.shared.autoInstall ? .on : .off
        install.isEnabled = automatic.state == .on && MacSignatureVerifier.canInstall
        install.setAccessibilityHelp(L10n.tr("U_AUTO_INSTALL_HINT"))
        addArrangedSubview(install)
        addArrangedSubview(note)
        updateStatus.setAccessibilityTitleUIElement(heading)
        row(updateStatus, download)
        display(.idle)
        NotificationCenter.default.addObserver(self, selector: #selector(refresh),
                                               name: NSApplication.didBecomeActiveNotification, object: nil)
        refresh()
    }

    required init?(coder: NSCoder) { fatalError() }

    func display(_ state: UpdateState) {
        release = state.release
        checkButton.isEnabled = state != .checking
        download.isHidden = release == nil
        download.title = L10n.tr(release?.dmg == nil || !MacSignatureVerifier.canInstall ? "MAC_DOWNLOAD" : "U_INSTALL_BTN")
        updateStatus.superview?.isHidden = state == .idle
        switch state {
        case .idle: updateStatus.stringValue = ""
        case .checking: updateStatus.stringValue = L10n.tr("U_CHECKING")
        case .newer(let update): updateStatus.stringValue = L10n.format("U_NEWER", update.tag)
        case .latest: updateStatus.stringValue = L10n.tr("U_LATEST")
        case .unpublished: updateStatus.stringValue = L10n.tr("U_NONE")
        case .failed: updateStatus.stringValue = L10n.tr("U_NET_FAILED")
        }
        window?.setContentSize(fittingSize)
    }

    @objc private func openProject() { NSWorkspace.shared.open(URL(string: UpdateRelease.project)!) }
    @objc private func openDownload() {
        if let release { NotificationCenter.default.post(name: UpdateConfig.install, object: release) }
    }

    @objc private func toggleAuto() {
        UpdateConfig.shared.autoUpdate = automatic.state == .on
        install.isEnabled = automatic.state == .on && MacSignatureVerifier.canInstall
    }
    @objc private func toggleInstall() { UpdateConfig.shared.autoInstall = install.state == .on }

    deinit { NotificationCenter.default.removeObserver(self) }
    @objc private func check() { onCheck?() }

    @objc private func changeLanguage(_ sender: NSPopUpButton) {
        config.lang = languages[sender.indexOfSelectedItem]
    }

    @objc private func changeTheme(_ sender: NSPopUpButton) {
        config.theme = themes[sender.indexOfSelectedItem]
    }

    @objc private func refresh() {
        for (label, granted) in [(permission, PermissionState.granted),
                                 (accessibility, PermissionState.accessibilityGranted)] {
            label.stringValue = L10n.tr(granted ? "MAC_PERM_STATUS_OK" : "MAC_PERM_STATUS_DENIED")
            label.textColor = granted ? .systemGreen : .secondaryLabelColor
        }
        updateLogin()
    }

    private func updateLogin(failed: Bool = false) {
        let status = SMAppService.mainApp.status
        login.state = status == .enabled ? .on : .off
        hint.isHidden = !failed && status != .requiresApproval
        loginSettings.isHidden = hint.isHidden
        window?.setContentSize(fittingSize)
    }

    @objc private func toggleLogin() {
        do {
            if login.state == .on {
                try SMAppService.mainApp.register()
                updateLogin()
                return
            }
            try SMAppService.mainApp.unregister()
            updateLogin()
        } catch {
            updateLogin(failed: true)
        }
    }

    @objc private func openLogin() { SMAppService.openSystemSettingsLoginItems() }
    @objc private func openAccessibility() { PermissionState.openAccessibilitySettings() }
    @objc private func openPrivacy() { PermissionState.openSettings() }

    override func resetPage() {
        if [.enabled, .requiresApproval].contains(SMAppService.mainApp.status) {
            login.state = .off
            toggleLogin()
        }
        automatic.state = .on
        install.state = MacSignatureVerifier.canInstall ? .on : .off
        UpdateConfig.shared.autoInstall = true
        toggleAuto()
        UpdateConfig.shared.skipUpdate = ""
        themeMenu.selectItem(at: 0)
        config.theme = "auto"
        config.lang = "auto"
    }
}
