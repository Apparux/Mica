import Foundation

@MainActor final class PinConfig {
    static let shared = PinConfig()
    private let defaults = AppConfig.shared.defaults

    private init() {
        defaults.register(defaults: [
            "pin_top": true,
            "pin_frame": true
        ])
    }

    var pinTop: Bool {
        get { defaults.bool(forKey: "pin_top") }
        set { set(newValue, for: "pin_top") }
    }

    var pinFrame: Bool {
        get { defaults.bool(forKey: "pin_frame") }
        set { set(newValue, for: "pin_frame") }
    }

    func resetDefaults() {
        for key in ["pin_top", "pin_frame"] {
            defaults.removeObject(forKey: key)
        }
        NotificationCenter.default.post(name: .micaConfigDidChange, object: self, userInfo: ["key": "pin_defaults"])
    }

    private func set(_ value: Bool, for key: String) {
        guard defaults.bool(forKey: key) != value else { return }
        defaults.set(value, forKey: key)
        NotificationCenter.default.post(name: .micaConfigDidChange, object: self, userInfo: ["key": key])
    }
}
