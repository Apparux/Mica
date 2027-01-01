import AppKit
import Carbon

@MainActor final class GlobalHotkeyManager: NSObject {
    enum Status { case unset, registered, conflict }

    enum Rule { case normal, yield, keep }

    private var rule = Rule.normal
    private var excluded = false
    private var tap: CFMachPort?
    private var tapSource: CFRunLoopSource?
    private var topRow = [UInt32: HotkeyAction]()
    private var held = Set<UInt32>()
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
        NSWorkspace.shared.notificationCenter.addObserver(self, selector: #selector(activated),
            name: NSWorkspace.activeSpaceDidChangeNotification, object: nil)
        NotificationCenter.default.addObserver(self, selector: #selector(configChanged),
                                               name: .micaConfigDidChange, object: nil)
    }

    deinit {
        if let tapSource { CFRunLoopSourceInvalidate(tapSource) }
        if let tap { CFMachPortInvalidate(tap) }
        for ref in registrations.values { UnregisterEventHotKey(ref) }
        if let handler { RemoveEventHandler(handler) }
        NSWorkspace.shared.notificationCenter.removeObserver(self)
        NotificationCenter.default.removeObserver(self)
    }

    @objc private func configChanged(_ note: Notification) {
        guard let key = note.userInfo?["key"] as? String,
              key == "block_apps" || key == "block_fullscreen" || HotkeyAction(rawValue: key) != nil else { return }
        registerHotkeys()
    }

    static func matches(_ list: String, name: String?, executable: String?, bundle: String?) -> Rule {
        func normalized(_ value: String) -> String {
            let text = value.trimmingCharacters(in: .whitespacesAndNewlines).lowercased()
            return text.hasSuffix(".app") || text.hasSuffix(".exe") ? String(text.dropLast(4)) : text
        }
        let names = [name, executable, bundle].compactMap { $0.map(normalized) }
        var result = Rule.normal
        for entry in list.split(separator: "|") {
            let token = normalized(String(entry))
            let keep = token.hasPrefix("!")
            let name = keep ? normalized(String(token.dropFirst())) : token
            guard !name.isEmpty, names.contains(name) else { continue }
            if keep { return .keep }
            result = .yield
        }
        return result
    }

    private func shouldYield(to application: NSRunningApplication?) -> Bool {
        let config = AppConfig.shared
        let list = config.blockApps
        rule = list.isEmpty ? .normal : Self.matches(list, name: application?.localizedName,
            executable: application?.executableURL?.lastPathComponent, bundle: application?.bundleIdentifier)
        return rule == .yield || (rule == .normal && config.blockFullscreen && frontWindowIsFullscreen())
    }

    @objc private func activated(_ notification: Notification) {
        let app = notification.userInfo?[NSWorkspace.applicationUserInfoKey] as? NSRunningApplication
        let next = shouldYield(to: app ?? NSWorkspace.shared.frontmostApplication)
        let changed = !topRow.isEmpty && (tap != nil) != PermissionState.accessibilityGranted
        if next != excluded || changed { applyRegistrations(excluding: next) }
    }

    func pinsChanged() {
        if excluded && allowRestore != hasClickThroughPins() { applyRegistrations(excluding: true) }
    }

    func registerHotkeys() {
        applyRegistrations(excluding: shouldYield(to: NSWorkspace.shared.frontmostApplication))
    }

    private func applyRegistrations(excluding blocked: Bool) {
        if let tapSource { CFRunLoopSourceInvalidate(tapSource) }
        if let tap { CFMachPortInvalidate(tap) }
        tapSource = nil
        tap = nil
        topRow.removeAll()
        held.removeAll()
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
            if let binding, binding.isTopRow, let code = binding.keyCode, topRow[code] == nil {
                if topRow.isEmpty && PermissionState.accessibilityGranted { installTap() }
                topRow[code] = action
                if tap != nil {
                    status[action] = .registered
                    continue
                }
            }
            let id = EventHotKeyID(signature: 0x4D494341, id: UInt32(index))
            var ref: EventHotKeyRef?
            if handler != nil, let binding, let code = binding.keyCode,
               !binding.isTopRow || tap == nil,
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

    private func canTrigger(_ action: HotkeyAction, fullscreen: @autoclosure () -> Bool) -> Bool {
        guard status[action] == .registered else { return false }
        if action == .pinThrough && hasClickThroughPins() { return true }
        return rule == .keep || (!excluded && (!AppConfig.shared.blockFullscreen || !fullscreen()))
    }

    var canStopRecording: Bool { canTrigger(.record, fullscreen: frontWindowIsFullscreen()) }

    func trigger(_ action: HotkeyAction, fullscreen: @autoclosure () -> Bool) {
        if canTrigger(action, fullscreen: fullscreen()) { onTrigger?(action) }
    }

    #if MICA_SELF_TEST
    var hasTopRowTap: Bool { tap != nil && tapSource != nil }
    func testApplyRegistrations(excluding blocked: Bool) {
        rule = blocked ? .yield : .normal
        applyRegistrations(excluding: blocked)
    }
    func testRecoverTap() { recoverTap() }
    #endif

    private func installTap() {
        let mask = (1 << CGEventType.keyDown.rawValue) | (1 << CGEventType.keyUp.rawValue) |
            (1 << NSEvent.EventType.systemDefined.rawValue)
        guard let port = CGEvent.tapCreate(tap: .cgSessionEventTap, place: .headInsertEventTap,
            options: .defaultTap, eventsOfInterest: CGEventMask(mask), callback: { _, type, event, context in
                let owner = Unmanaged<GlobalHotkeyManager>.fromOpaque(context!).takeUnretainedValue()
                return MainActor.assumeIsolated {
                    if type == .tapDisabledByTimeout || type == .tapDisabledByUserInput {
                        owner.recoverTap()
                        return Unmanaged.passUnretained(event)
                    }
                    if let key = NSEvent(cgEvent: event), owner.consume(key) { return nil }
                    return Unmanaged.passUnretained(event)
                }
            }, userInfo: Unmanaged.passUnretained(self).toOpaque()) else { return }
        let source = CFMachPortCreateRunLoopSource(nil, port, 0)!
        CFRunLoopAddSource(CFRunLoopGetMain(), source, .commonModes)
        tap = port
        tapSource = source
    }

    private func recoverTap() {
        held.removeAll()
        guard PermissionState.accessibilityGranted else { return registerHotkeys() }
        if let tap { CGEvent.tapEnable(tap: tap, enable: true) }
    }

    private func consume(_ event: NSEvent) -> Bool {
        guard let key = HotkeyBinding.topRow(event) else { return false }
        if !key.down { return held.remove(key.code) != nil }
        if key.repeated { return held.contains(key.code) }
        guard PermissionState.accessibilityGranted else {
            registerHotkeys()
            return false
        }
        guard event.modifierFlags.intersection([.command, .control, .option, .shift]).isEmpty,
              let action = topRow[key.code], canTrigger(action, fullscreen: frontWindowIsFullscreen()) else { return false }
        held.insert(key.code)
        DispatchQueue.main.async { [weak self] in
            guard let self, topRow[key.code] == action else { return }
            trigger(action, fullscreen: frontWindowIsFullscreen())
        }
        return true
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
