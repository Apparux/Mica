import AppKit

@MainActor final class ShelfConfig {
    static let shared = ShelfConfig(defaults: AppConfig.shared.defaults)
    private let defaults: UserDefaults

    init(defaults: UserDefaults) {
        self.defaults = defaults
        defaults.register(defaults: [
            "shelf_enabled": true,
            "shelf_auto_capture": false,
            "shelf_max_items": 24
        ])
    }

    var enabled: Bool {
        get { defaults.bool(forKey: "shelf_enabled") }
        set { set(newValue, for: "shelf_enabled") }
    }

    var autoCapture: Bool {
        get { defaults.bool(forKey: "shelf_auto_capture") }
        set { set(newValue, for: "shelf_auto_capture") }
    }

    var maximum: Int {
        get { min(100, max(5, defaults.integer(forKey: "shelf_max_items"))) }
        set { set(min(100, max(5, newValue)), for: "shelf_max_items") }
    }

    func resetDefaults() {
        for key in ["shelf_enabled", "shelf_auto_capture", "shelf_max_items"] {
            defaults.removeObject(forKey: key)
        }
        NotificationCenter.default.post(name: .micaConfigDidChange, object: defaults,
                                        userInfo: ["key": "shelf_defaults"])
    }

    private func set<T: Equatable>(_ value: T, for key: String) {
        guard defaults.object(forKey: key) as? T != value else { return }
        defaults.set(value, forKey: key)
        NotificationCenter.default.post(name: .micaConfigDidChange, object: defaults, userInfo: ["key": key])
    }
}

@MainActor protocol ShelfControlling: AnyObject {
    var itemCount: Int { get }
    func toggle()
    func addClipboardImage() -> Bool
    func add(_ image: CGImage, reveal: Bool) -> Bool
    func dropPin(_ image: CGImage, at point: CGPoint) -> Bool
    func updateMaximum()
    func updateTrigger()
    func close()
}
