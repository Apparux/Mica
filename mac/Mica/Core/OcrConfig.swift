import Foundation

@MainActor final class OcrConfig {
    static let shared = OcrConfig()
    private let defaults = AppConfig.shared.defaults

    private init() {
        defaults.register(defaults: ["capture_live_text": true, "pin_live_text": true])
    }

    var captureLiveText: Bool {
        get { defaults.bool(forKey: "capture_live_text") }
        set { set(newValue, for: "capture_live_text") }
    }

    var pinLiveText: Bool {
        get { defaults.bool(forKey: "pin_live_text") }
        set { set(newValue, for: "pin_live_text") }
    }

    private func set(_ value: Bool, for key: String) {
        guard defaults.bool(forKey: key) != value else { return }
        defaults.set(value, forKey: key)
        NotificationCenter.default.post(name: .micaConfigDidChange, object: self, userInfo: ["key": key])
    }
}
