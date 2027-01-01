import AppKit
import Carbon

enum HotkeyAction: String, CaseIterable {
    case capture = "hotkey"
    case captureAndCopy = "copy_hotkey"
    case quickCapture = "quick_hotkey"
    case delayedCapture = "delay_hotkey"
    case colorPicker = "pick_hotkey"
    case ocr = "ocr_hotkey"
    case ocrCopy = "ocr_copy_hotkey"
    case pin = "pin_hotkey"
    case togglePins = "toggle_hotkey"
    case pinThrough = "through_hotkey"
    case record = "record_hotkey"
    case shelfToggle = "shelf_toggle_hotkey"
    case shelfAdd = "shelf_add_hotkey"
    case translate = "translate_hotkey"
    case translateClipboard = "translate_clipboard_hotkey"
    case translateCapture = "translate_capture_hotkey"
    case pinRestore = "pin_restore_hotkey"
}

struct HotkeyBinding: Hashable {
    private static let codes: [String: UInt32] = {
        let keys = [
            kVK_ANSI_A, kVK_ANSI_B, kVK_ANSI_C, kVK_ANSI_D, kVK_ANSI_E, kVK_ANSI_F,
            kVK_ANSI_G, kVK_ANSI_H, kVK_ANSI_I, kVK_ANSI_J, kVK_ANSI_K, kVK_ANSI_L,
            kVK_ANSI_M, kVK_ANSI_N, kVK_ANSI_O, kVK_ANSI_P, kVK_ANSI_Q, kVK_ANSI_R,
            kVK_ANSI_S, kVK_ANSI_T, kVK_ANSI_U, kVK_ANSI_V, kVK_ANSI_W, kVK_ANSI_X,
            kVK_ANSI_Y, kVK_ANSI_Z, kVK_ANSI_0, kVK_ANSI_1, kVK_ANSI_2, kVK_ANSI_3,
            kVK_ANSI_4, kVK_ANSI_5, kVK_ANSI_6, kVK_ANSI_7, kVK_ANSI_8, kVK_ANSI_9
        ]
        let functions = [
            kVK_F1, kVK_F2, kVK_F3, kVK_F4, kVK_F5, kVK_F6, kVK_F7, kVK_F8, kVK_F9, kVK_F10,
            kVK_F11, kVK_F12, kVK_F13, kVK_F14, kVK_F15, kVK_F16, kVK_F17, kVK_F18, kVK_F19, kVK_F20
        ]
        let names = "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789".map(String.init)
        var codes = Dictionary(uniqueKeysWithValues: zip(names, keys.map(UInt32.init)))
        for (index, code) in functions.enumerated() {
            codes["F\(index + 1)"] = UInt32(code)
        }
        return codes
    }()

    private static let modifiers: [(name: String, mask: UInt32, symbol: String)] = [
        ("Ctrl", UInt32(controlKey), "⌃"), ("Alt", UInt32(optionKey), "⌥"),
        ("Shift", UInt32(shiftKey), "⇧"), ("Cmd", UInt32(cmdKey), "⌘")
    ]

    private let key: String
    let carbonModifiers: UInt32
    var keyCode: UInt32? { Self.codes[key] }
    var isUnset: Bool { key == "none" }

    init?(_ text: String) {
        let tokens = text.uppercased().components(separatedBy: "+")
        var flags: UInt32 = 0
        for token in tokens.dropLast() {
            let name = token == "WIN" ? "CMD" : token
            guard let modifier = Self.modifiers.first(where: { $0.name.uppercased() == name }),
                  flags & modifier.mask == 0 else { return nil }
            flags |= modifier.mask
        }
        let name = tokens.last!
        self.init(key: name == "NONE" ? "none" : name, flags: flags)
    }

    static func topRow(_ event: NSEvent) -> (code: UInt32, down: Bool, repeated: Bool)? {
        if event.type == .systemDefined {
            guard event.subtype.rawValue == 8 else { return nil }
            let code: Int
            switch (event.data1 >> 16) & 0xffff {
            case 3: code = kVK_F1
            case 2: code = kVK_F2
            case 160: code = kVK_F3
            case 13, 131, 177: code = kVK_F4
            default: return nil
            }
            let state = (event.data1 >> 8) & 0xff
            guard state == 10 || state == 11 else { return nil }
            return (UInt32(code), state == 10, event.data1 & 1 != 0)
        }
        let code: Int
        switch Int(event.keyCode) {
        case kVK_F1, 145: code = kVK_F1
        case kVK_F2, 144: code = kVK_F2
        case kVK_F3, 160: code = kVK_F3
        case kVK_F4, 131, 177: code = kVK_F4
        default: return nil
        }
        return (UInt32(code), event.type == .keyDown, event.isARepeat)
    }

    var isTopRow: Bool {
        carbonModifiers == 0 && ["F1", "F2", "F3", "F4"].contains(key)
    }

    init?(event: NSEvent, topRowCode: UInt32? = nil) {
        let flags = event.modifierFlags
        var mask: UInt32 = 0
        if flags.contains(.control) { mask |= UInt32(controlKey) }
        if flags.contains(.option) { mask |= UInt32(optionKey) }
        if flags.contains(.shift) { mask |= UInt32(shiftKey) }
        if flags.contains(.command) { mask |= UInt32(cmdKey) }
        self.init(keyCode: topRowCode ?? UInt32(event.keyCode), carbonModifiers: mask)
    }

    init?(keyCode: UInt32, carbonModifiers: UInt32) {
        guard let key = Self.codes.first(where: { $0.value == keyCode })?.key,
              carbonModifiers & ~UInt32(controlKey | optionKey | shiftKey | cmdKey) == 0 else { return nil }
        self.init(key: key, flags: carbonModifiers)
    }

    private init?(key: String, flags: UInt32) {
        // Carbon has no virtual keys for F21–F24. Preserve their INI names without aliasing other keys.
        guard Self.codes[key] != nil || ["F21", "F22", "F23", "F24"].contains(key)
                || (key == "none" && flags == 0) else { return nil }
        if flags == 0 && key.count == 1 { return nil }
        if flags == UInt32(shiftKey | cmdKey) && ["3", "4", "5"].contains(key) { return nil }
        self.key = key
        carbonModifiers = flags
    }

    var iniString: String {
        var parts = carbonModifiers & UInt32(cmdKey) == 0 ? [] : ["Cmd"]
        for modifier in Self.modifiers.dropLast() where carbonModifiers & modifier.mask != 0 {
            parts.append(modifier.name)
        }
        return (parts + [key]).joined(separator: "+")
    }

    var displayString: String {
        if isUnset { return "" }
        return Self.modifiers.filter { carbonModifiers & $0.mask != 0 }.map(\.symbol).joined() + key
    }
}
