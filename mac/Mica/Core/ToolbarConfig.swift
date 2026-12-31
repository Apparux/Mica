import AppKit
import MicaCore

enum ToolbarItem: String {
    case rect, ellipse, line, arrow, pen, marker, mosaic, text, number, spotlight, magnifier
    case ocr, ocrcopy, translatePicture = "translate", long, rec, gif, privacy, beautify, pin, save, close, copy
    case undo, redo, more

    static let tools: [Self] = [.rect, .ellipse, .line, .arrow, .pen, .marker, .mosaic, .text,
                                .number, .spotlight, .magnifier]
    static let actions: [Self] = [.ocr, .ocrcopy, .translatePicture, .long, .rec, .gif, .privacy, .beautify, .pin, .save, .close, .copy]
    static let pictureOff: Set<Self> = [.pin, .ocrcopy, .long, .rec, .gif, .beautify, .translatePicture]

    var fixedKey: Bool { self == .close || self == .copy }

    private var details: (tag: Int, title: String, icon: Int, key: String?) {
        switch self {
        case .undo: return (-1, "SC_UNDO", IC_UNDO, "Cmd+Z")
        case .redo: return (-2, "TIP_REDO", IC_REDO, "Cmd+Shift+Z")
        case .save: return (-3, "SC_SAVE", IC_SAVE, "Cmd+S")
        case .close: return (-4, "SC_CANCEL", IC_CLOSE, nil)
        case .copy: return (-5, "SC_COPY", IC_COPY, nil)
        case .beautify: return (-6, "SC_BEAUTIFY", IC_BEAUTIFY, "Cmd+Shift+B")
        case .pin: return (-7, "SC_PIN", IC_PIN, "Cmd+T")
        case .ocr: return (-8, "TIP_OCR", IC_OCR, "Cmd+O")
        case .ocrcopy: return (-9, "TIP_OCRCOPY", IC_OCRCOPY, "Cmd+Shift+C")
        case .privacy: return (-10, "TIP_PRIVACY", IC_PRIVACY, "Cmd+Shift+O")
        case .long: return (-11, "TIP_LONG", IC_LONG, "Cmd+L")
        case .rec: return (-12, "TIP_REC", IC_REC, "Cmd+Shift+R")
        case .gif: return (-13, "TIP_GIF", IC_GIF, "Cmd+Shift+G")
        case .more: return (-14, "TIP_MORE", 0, nil)
        case .translatePicture: return (-15, "TR_TRANSLATE", IC_TRANSLATE, nil)
        default:
            let index = Self.tools.firstIndex(of: self)!
            return (index + 1, "TIP_TOOL\(index + 1)", index, nil)
        }
    }

    var tag: Int { details.tag }
    var defaultKey: HotkeyBinding? { details.key.flatMap(HotkeyBinding.init) }
    @MainActor var title: String { L10n.tr(details.title).components(separatedBy: "  ").first! }

    @MainActor func image(scale: CGFloat, picture: Bool = false) -> NSImage {
        if self == .more { return NSImage(systemSymbolName: "ellipsis", accessibilityDescription: title)! }
        return MicaIcons.template(self == .copy && picture ? IC_OK : details.icon, scale: scale)
    }
}

struct ToolbarConfig {
    var tools = ToolbarItem.tools
    var actions = ToolbarItem.actions
    var disabled = Set<ToolbarItem>()
    var folded: Set<ToolbarItem> = [.number, .spotlight, .magnifier, .ocrcopy, .beautify, .translatePicture]
    var fold = true
    var custom = [ToolbarItem: HotkeyBinding]()

    init() {}

    init(defaults: UserDefaults) {
        fold = defaults.object(forKey: "toolbar_fold") as? Bool ?? true
        for (group, items) in [("tool", ToolbarItem.tools), ("action", ToolbarItem.actions)] {
            let name = "toolbar_\(group)s"
            var order = [ToolbarItem]()
            for entry in (defaults.string(forKey: name) ?? "").split(separator: ",") {
                let token = entry.trimmingCharacters(in: .whitespaces).lowercased()
                let off = token.hasPrefix("-")
                let id = off ? String(token.dropFirst()) : token
                guard let item = ToolbarItem(rawValue: id), items.contains(item), !order.contains(item) else { continue }
                order.append(item)
                if off { disabled.insert(item) }
            }
            let addedTranslation = group == "action" && !order.contains(.translatePicture)
            order += items.filter { !order.contains($0) }
            if group == "tool" { tools = order }
            if group == "action" { actions = order }
            if let more = defaults.string(forKey: name + "_more") {
                folded.subtract(items)
                if addedTranslation { folded.insert(.translatePicture) }
                for entry in more.split(separator: ",") {
                    let id = entry.trimmingCharacters(in: .whitespaces).lowercased()
                    if let item = ToolbarItem(rawValue: id), items.contains(item) { folded.insert(item) }
                }
            }
            let shortcuts = defaults.string(forKey: "toolbar_\(group)_keys") ?? ""
            for entry in shortcuts.split(separator: ",") {
                let parts = entry.split(separator: "=", maxSplits: 1)
                guard parts.count == 2,
                      let item = ToolbarItem(rawValue: parts[0].trimmingCharacters(in: .whitespaces).lowercased()),
                      items.contains(item), !item.fixedKey,
                      let key = HotkeyBinding(parts[1].trimmingCharacters(in: .whitespaces)),
                      key.isUnset || (key.keyCode != nil && !Self.reserved.contains(key)) else { continue }
                custom[item] = key
            }
        }
    }

    func save(to defaults: UserDefaults) {
        for (group, items) in [("tool", tools), ("action", actions)] {
            let name = "toolbar_\(group)s"
            let order = items.map { (disabled.contains($0) ? "-" : "") + $0.rawValue }
            let more = items.filter(folded.contains).map(\.rawValue)
            let keys = items.compactMap { item in custom[item].map { item.rawValue + "=" + $0.iniString } }
            defaults.set(order.joined(separator: ","), forKey: name)
            defaults.set(more.joined(separator: ","), forKey: name + "_more")
            defaults.set(keys.joined(separator: ","), forKey: "toolbar_\(group)_keys")
        }
        defaults.set(fold, forKey: "toolbar_fold")
        defaults.set(3, forKey: "toolbar_ver")
    }

    static let reserved = Set(["Cmd", "Ctrl"].flatMap { modifier in
        ["C", "A", "R", "E", "Z", "Shift+Z", "Y", "B", "I", "U"].compactMap { HotkeyBinding(modifier + "+" + $0) }
    })

    func snapshot(picture: Bool = false) -> ToolbarSnapshot {
        let enabled = tools.filter { !disabled.contains($0) }
        let visible = actions.filter { item in
            if picture && item.fixedKey { return true }
            return !disabled.contains(item) && !(picture && ToolbarItem.pictureOff.contains(item))
        }
        func inMore(_ item: ToolbarItem) -> Bool {
            fold && folded.contains(item) && !(picture && item.fixedKey)
        }
        var primary = enabled.filter { !inMore($0) } + [.undo]
        var secondary = [ToolbarItem]()
        var buttons = visible.filter { !inMore($0) }
        if fold {
            secondary = enabled.filter(inMore) + [.redo] + visible.filter(inMore)
            let position = buttons.lastIndex { !$0.fixedKey }.map { $0 + 1 } ?? 0
            buttons.insert(.more, at: position)
        }
        if !fold { primary.append(.redo) }

        var keys = [ToolbarItem: HotkeyBinding]()
        for item in actions + enabled {
            if let key = custom[item] ?? item.defaultKey, !item.fixedKey, !key.isUnset { keys[item] = key }
        }
        let used = Set(keys.values)
        var digits = (1...9).map { HotkeyBinding("Cmd+\($0)")! }.filter { !used.contains($0) }.makeIterator()
        for item in enabled where custom[item] == nil { keys[item] = digits.next() }
        if picture { for item in ToolbarItem.pictureOff { keys.removeValue(forKey: item) } }
        return ToolbarSnapshot(main: primary + buttons, more: secondary, keys: keys, picture: picture)
    }
}

struct ToolbarSnapshot {
    let main: [ToolbarItem]
    let more: [ToolbarItem]
    let keys: [ToolbarItem: HotkeyBinding]
    let picture: Bool

    func shortcut(_ item: ToolbarItem) -> String {
        if item == .close { return "Esc" }
        if item == .copy { return picture ? "↩" : "⌘C / ↩" }
        if item == .undo || item == .redo { return item.defaultKey!.displayString }
        return keys[item]?.displayString ?? ""
    }

    @MainActor func tip(_ item: ToolbarItem) -> String {
        if picture && item == .copy { return L10n.tr("PIN_EDIT_DONE") }
        let key = shortcut(item)
        return key.isEmpty ? item.title : item.title + "  " + key
    }

    func match(_ event: NSEvent) -> ToolbarItem? {
        guard let key = HotkeyBinding(event: event) else { return nil }
        let items = ToolbarItem.tools + ToolbarItem.actions
        if let hit = items.first(where: { keys[$0] == key }) { return hit }
        guard key.iniString.hasPrefix("Ctrl+"),
              let alias = HotkeyBinding("Cmd+" + key.iniString.dropFirst(5)) else { return nil }
        return items.first { keys[$0] == alias }
    }
}
