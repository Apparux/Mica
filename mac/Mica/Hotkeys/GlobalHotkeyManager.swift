import AppKit
import Carbon

@MainActor final class GlobalHotkeyManager: NSObject {
    enum Status { case unset, registered, conflict }

    private var excluded = false
    private var allowRestore = false
    private var handler: EventHandlerRef?
    private var registrations = [HotkeyAction: EventHotKeyRef]()
    private(set) var status = [HotkeyAction: Status]()
    var onTrigger: ((HotkeyAction) -> Void)?
    var hasClickThroughPins: () -> Bool = { false }
    var onConflict: (([String]) -> Void)?
    var isTemporarilyDisabled = false {
        didSet { registerHotkeys() }
    }

    override init() {
        super.init()
        var type = EventTypeSpec(eventClass: OSType(kEventClassKeyboard), eventKind: UInt32(kEventHotKeyPressed))
        let result = InstallEventHandler(GetApplicationEventTarget(), { _, event, context in
            var key = EventHotKeyID()
            let result = GetEventParameter(event, EventParamName(kEventParamDirectObject),
                                           EventParamType(typeEventHotKeyID), nil,
                                           MemoryLayout<EventHotKeyID>.size, nil, &key)
            guard result == noErr, key.signature == 0x4D494341,
                  HotkeyAction.allCases.indices.contains(Int(key.id)) else { return OSStatus(eventNotHandledErr) }
            let manager = Unmanaged<GlobalHotkeyManager>.fromOpaque(context!).takeUnretainedValue()
            MainActor.assumeIsolated {
                manager.trigger(HotkeyAction.allCases[Int(key.id)], fullscreen: manager.frontWindowIsFullscreen())
            }
            return noErr
        }, 1, &type, Unmanaged.passUnretained(self).toOpaque(), &handler)
        if result != noErr { NSLog("InstallEventHandler failed (%d)", result) }
        NSWorkspace.shared.notificationCenter.addObserver(self, selector: #selector(activated),
            name: NSWorkspace.didActivateApplicationNotification, object: nil)
        NotificationCenter.default.addObserver(self, selector: #selector(configChanged),
                                               name: .micaConfigDidChange, object: nil)
    }

    deinit {
        for ref in registrations.values { UnregisterEventHotKey(ref) }
        if let handler { RemoveEventHandler(handler) }
        NSWorkspace.shared.notificationCenter.removeObserver(self)
        NotificationCenter.default.removeObserver(self)
    }

    @objc private func configChanged(_ note: Notification) {
        guard let key = note.userInfo?["key"] as? String,
              key == "block_apps" || HotkeyAction(rawValue: key) != nil else { return }
        registerHotkeys()
    }

    static func matches(_ list: String, name: String?, executable: String?, bundle: String?) -> Bool {
        func normalized(_ value: String) -> String {
            let text = value.trimmingCharacters(in: .whitespacesAndNewlines).lowercased()
            return text.hasSuffix(".app") || text.hasSuffix(".exe") ? String(text.dropLast(4)) : text
        }
        let names = [name, executable, bundle].compactMap { $0.map(normalized) }
        return list.split(separator: "|").contains { names.contains(normalized(String($0))) }
    }

    private func shouldYield(to application: NSRunningApplication?) -> Bool {
        let list = AppConfig.shared.blockApps
        guard !list.isEmpty, let application else { return false }
        return Self.matches(list, name: application.localizedName, executable: application.executableURL?.lastPathComponent,
                            bundle: application.bundleIdentifier)
    }

    @objc private func activated(_ notification: Notification) {
        let app = notification.userInfo?[NSWorkspace.applicationUserInfoKey] as? NSRunningApplication
        let next = shouldYield(to: app)
        if next != excluded { applyRegistrations(excluding: next) }
    }

    func pinsChanged() {
        if excluded && allowRestore != hasClickThroughPins() { applyRegistrations(excluding: true) }
    }

    func registerHotkeys() {
        applyRegistrations(excluding: shouldYield(to: NSWorkspace.shared.frontmostApplication))
    }

    private func applyRegistrations(excluding blocked: Bool) {
        excluded = blocked
        allowRestore = blocked && hasClickThroughPins()
        for ref in registrations.values { UnregisterEventHotKey(ref) }
        registrations.removeAll()
        status = Dictionary(uniqueKeysWithValues: HotkeyAction.allCases.map { ($0, .unset) })
        if isTemporarilyDisabled || (blocked && !allowRestore) { return }

        var systemKeys: Unmanaged<CFArray>?
        let result = CopySymbolicHotKeys(&systemKeys)
        let rawKeys = systemKeys?.takeRetainedValue()
        if result != noErr { NSLog("CopySymbolicHotKeys failed (%d)", result) }
        let shortcuts = result == noErr ? (rawKeys as? [NSDictionary]) : nil
        let reserved = shortcuts?.filter { ($0[kHISymbolicHotKeyEnabled] as? Bool) == true } ?? []

        let config = AppConfig.shared
        var warned = Set(config.hotkeysWarned.split(separator: ",").map(String.init))
        var conflicts = [String]()
        var activeWarnings = [String]()
        for (index, action) in HotkeyAction.allCases.enumerated() {
            if blocked && action != .pinThrough { continue }
            let raw = config[action]
            let binding = HotkeyBinding(raw)
            if binding?.isUnset == true { continue }
            let id = EventHotKeyID(signature: 0x4D494341, id: UInt32(index))
            var ref: EventHotKeyRef?
            if handler != nil, let binding, let code = binding.keyCode,
               !reserved.contains(where: { ($0[kHISymbolicHotKeyCode] as? NSNumber)?.uint32Value == code &&
                   ($0[kHISymbolicHotKeyModifiers] as? NSNumber)?.uint32Value == binding.carbonModifiers }),
               RegisterEventHotKey(code, binding.carbonModifiers, id, GetApplicationEventTarget(),
                                   OptionBits(kEventHotKeyExclusive), &ref) == noErr, let ref {
                registrations[action] = ref
                status[action] = .registered
            }
            let name = binding?.iniString ?? raw
            if registrations[action] == nil {
                status[action] = .conflict
                if warned.insert(name).inserted { conflicts.append(binding?.displayString ?? raw) }
            }
            if warned.contains(name) && !activeWarnings.contains(name) { activeWarnings.append(name) }
        }
        if !blocked { config.hotkeysWarned = activeWarnings.joined(separator: ",") }
        if !conflicts.isEmpty { onConflict?(conflicts) }
    }

    func trigger(_ action: HotkeyAction, fullscreen: @autoclosure () -> Bool) {
        guard registrations[action] != nil else { return }
        let restoring = action == .pinThrough && hasClickThroughPins()
        if !restoring && AppConfig.shared.blockFullscreen && fullscreen() { return }
        onTrigger?(action)
    }

    private func frontWindowIsFullscreen() -> Bool {
        guard let pid = NSWorkspace.shared.frontmostApplication?.processIdentifier,
              let windows = CGWindowListCopyWindowInfo([.optionOnScreenOnly, .excludeDesktopElements],
                                                        kCGNullWindowID) as? [NSDictionary] else { return false }
        for window in windows where window[kCGWindowOwnerPID] as? pid_t == pid {
            guard window[kCGWindowLayer] as? Int == 0,
                  let bounds = window[kCGWindowBounds] as? NSDictionary,
                  let rect = CGRect(dictionaryRepresentation: bounds) else { continue }
            return NSScreen.screens.contains { screen in
                let number = screen.deviceDescription[NSDeviceDescriptionKey("NSScreenNumber")] as! NSNumber
                return rect == CGDisplayBounds(number.uint32Value)
            }
        }
        return false
    }
}
