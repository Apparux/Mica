import AppKit

@MainActor struct RulerConfig {
    let defaults: UserDefaults

    var crossColor: UInt32 {
        get {
            if let value = defaults.object(forKey: "cross_color") as? NSNumber {
                return value.uint32Value & 0xFFFFFF
            }
            guard let hex = defaults.string(forKey: "cross_color"), hex.count == 6,
                  let rgb = UInt32(hex, radix: 16) else { return 0x00D6F5 }
            return rgb
        }
        nonmutating set { defaults.set(String(format: "%06X", newValue & 0xFFFFFF), forKey: "cross_color") }
    }

    var edges: Bool {
        get { defaults.bool(forKey: "mac_edge_ruler") }
        nonmutating set { defaults.set(newValue, forKey: "mac_edge_ruler") }
    }

    var crosshair: Bool {
        get { defaults.bool(forKey: "mac_crosshair") }
        nonmutating set { defaults.set(newValue, forKey: "mac_crosshair") }
    }
}

@MainActor protocol RulerSessionControlling: AnyObject {
    func mount(_ snapshot: DisplaySnapshot, in canvas: NSView)
    func handle(_ event: NSEvent, at point: CGPoint)
    func teardown()
}
