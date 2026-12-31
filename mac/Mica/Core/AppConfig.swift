import AppKit

extension Notification.Name {
    static let micaConfigDidChange = Notification.Name("micaConfigDidChange")
}

@MainActor final class AppConfig {
    static let defaultsSuite: String? = {
        let args = CommandLine.arguments
        guard let index = args.firstIndex(of: "--defaults-suite") else { return nil }
        guard index + 1 < args.count, !args[index + 1].isEmpty, !args[index + 1].hasPrefix("-"),
              args[index + 1] != Bundle.main.bundleIdentifier else {
            FileHandle.standardError.write(Data("Expected an isolated --defaults-suite name\n".utf8))
            exit(1)
        }
        return args[index + 1]
    }()
    static let shared = AppConfig()
    let defaults: UserDefaults

    private init() {
        defaults = Self.defaultsSuite.map { UserDefaults(suiteName: $0)! } ?? .standard
        defaults.register(defaults: [
            "lang": "auto", "theme": "auto",
            "hotkey": "Ctrl+Alt+A", "copy_hotkey": "none", "quick_hotkey": "none",
            "delay_hotkey": "none", "pick_hotkey": "none",
            "ocr_hotkey": "none", "ocr_copy_hotkey": "none",
            "pin_hotkey": "Ctrl+Alt+P", "toggle_hotkey": "none", "through_hotkey": "none",
            "record_hotkey": "none", "shelf_toggle_hotkey": "none", "shelf_add_hotkey": "none",
            "translate_hotkey": "none", "translate_clipboard_hotkey": "none", "translate_capture_hotkey": "none",
            "hotkeys_warned": "", "block_fullscreen": false,
            "save_dir": "", "last_dir": "", "also_save": false,
            "file_name": "Mica_yyyy-MM-dd_HH-mm-ss", "app_name": false, "app_title": 0,
            "exit_ask": true, "capture_delay": 3, "color_hex": true,
            "mac_onboarding_shown": false
        ])
    }

    var lang: String {
        get { defaults.string(forKey: "lang")! }
        set { set(newValue, for: "lang") }
    }

    var theme: String {
        get { defaults.string(forKey: "theme")! }
        set { set(newValue, for: "theme") }
    }

    subscript(action: HotkeyAction) -> String {
        get { defaults.string(forKey: action.rawValue)! }
        set { set(newValue, for: action.rawValue) }
    }

    var hotkeysWarned: String {
        get { defaults.string(forKey: "hotkeys_warned")! }
        set { set(newValue, for: "hotkeys_warned") }
    }

    var blockApps: String {
        get { defaults.string(forKey: "block_apps") ?? "" }
        set { set(newValue, for: "block_apps") }
    }

    var blockFullscreen: Bool {
        get { defaults.bool(forKey: "block_fullscreen") }
        set { set(newValue, for: "block_fullscreen") }
    }

    var onboardingShown: Bool {
        get { defaults.bool(forKey: "mac_onboarding_shown") }
        set { set(newValue, for: "mac_onboarding_shown") }
    }

    private func set<T: Equatable>(_ value: T, for key: String) {
        guard defaults.object(forKey: key) as? T != value else { return }
        defaults.set(value, forKey: key)
        if key == "theme" { applyTheme() }
        if key == "lang" { L10n.reload() }
        NotificationCenter.default.post(name: .micaConfigDidChange, object: self, userInfo: ["key": key])
    }

    func applyTheme() {
        switch theme {
        case "light": NSApp.appearance = NSAppearance(named: .aqua)
        case "dark": NSApp.appearance = NSAppearance(named: .darkAqua)
        default: NSApp.appearance = nil
        }
    }
}
