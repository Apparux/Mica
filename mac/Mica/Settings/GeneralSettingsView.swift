import AppKit
import ServiceManagement

final class GeneralSettingsView: SettingsPage {
    private let languages = ["auto"] + L10n.languages
    private let themes = ["auto", "light", "dark"]
    private let login = SettingsButton(checkboxWithTitle: "", target: nil, action: nil)
    private let permission = NSTextField(labelWithString: "")
    private let accessibility = NSTextField(labelWithString: "")
    let hint = NSTextField(wrappingLabelWithString: L10n.tr("MAC_AUTOSTART_APPROVAL_HINT"))
    private let loginSettings = SettingsButton()
    private lazy var themeMenu = popup(["MAC_THEME_AUTO", "G_THEME_LIGHT", "G_THEME_DARK"].map(L10n.tr),
                                       selected: themes.firstIndex(of: config.theme) ?? 0, action: #selector(changeTheme))

    override init() {
        super.init()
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
        login.target = self
        login.action = #selector(toggleLogin)
        login.setAccessibilityLabel(L10n.tr("MAC_AUTOSTART"))
        row(NSTextField(labelWithString: L10n.tr("MAC_AUTOSTART")), login)
        hint.textColor = .secondaryLabelColor
        hint.preferredMaxLayoutWidth = rowWidth
        addArrangedSubview(hint)
        loginSettings.title = L10n.tr("MAC_PERM_OPEN_SETTINGS")
        loginSettings.target = self
        loginSettings.action = #selector(openLogin)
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
        NotificationCenter.default.addObserver(self, selector: #selector(refresh),
                                               name: NSApplication.didBecomeActiveNotification, object: nil)
        refresh()
    }

    required init?(coder: NSCoder) { fatalError() }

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
        themeMenu.selectItem(at: 0)
        config.theme = "auto"
        config.lang = "auto"
    }
}
