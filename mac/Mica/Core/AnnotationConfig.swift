import Foundation
import MicaCore

@MainActor final class AnnotationConfig {
    static let shared = AnnotationConfig()
    static let defaultCommonPaletteHex = "EF4444,F59E0B,16A34A,2563EB,7C3AED,0F172A,FFFFFF,06B6D4"
    static let defaultMarkerPaletteHex = "FFFF00,55FF7F,FFAA00,55FFFF,AAAAFF,FFAAFF"
    static let defaultCommonPalette: [UInt32] = [
        0xEF4444, 0xF59E0B, 0x16A34A, 0x2563EB, 0x7C3AED, 0x0F172A, 0xFFFFFF, 0x06B6D4
    ]
    static let defaultMarkerPalette: [UInt32] = [
        0xFFFF00, 0x55FF7F, 0xFFAA00, 0x55FFFF, 0xAAAAFF, 0xFFAAFF
    ]
    static let beautifyPresetNames = [
        "transparent", "white", "slate", "ocean", "emerald",
        "sunset", "violet", "dawn", "aurora", "mist"
    ]
    static let beautifyFrameNames = [
        "none", "glass", "macos", "browser", "stack", "mbp_black", "mbp_silver"
    ]
    static let beautifyPaddingNames = ["compact", "standard", "wide"]

    private let defaults = AppConfig.shared.defaults
    private var sizes: [Int]
    private var sharedColor: UInt32
    private var markerColor: UInt32
    private var toolColors = [String: UInt32]()
    private let names = [T_RECT: "rect", T_ELLIPSE: "ellipse", T_LINE: "line", T_ARROW: "arrow",
                         T_PEN: "pen", T_MARKER: "marker", T_MOSAIC: "mosaic",
                         T_TEXT: "text", T_NUMBER: "number", T_SPOT: "spotlight", T_LENS: "magnifier"]

    enum Reedit: String, CaseIterable {
        case on, off, never, textOnly = "text_only"

        func allows(_ tool: Int32) -> Bool {
            self == .on || (self == .textOnly && tool == T_TEXT)
        }

        var toggled: Self { self == .on || self == .textOnly ? .never : .on }
    }

    enum PenCursor: String, CaseIterable {
        case crossDot = "cross_dot", cross, dot
    }

    var sameColor: Bool {
        get { defaults.bool(forKey: "anno_same_color") }
        set { defaults.set(newValue, forKey: "anno_same_color") }
    }

    var commonPalette: [UInt32] {
        get { Self.parsePalette(defaults.string(forKey: "anno_palette"), fallback: Self.defaultCommonPalette) }
        set {
            let clamped = Array(newValue.prefix(12)).map { $0 & 0xffffff }
            guard !clamped.isEmpty else { return }
            defaults.set(clamped.map { String(format: "%06X", $0) }.joined(separator: ","), forKey: "anno_palette")
            if let index = clamped.firstIndex(of: sharedColor) {
                defaults.set(index, forKey: "anno_color_idx")
            } else {
                let oldIndex = defaults.integer(forKey: "anno_color_idx")
                if oldIndex >= 0 {
                    let next = min(oldIndex, clamped.count - 1)
                    sharedColor = clamped[next]
                    defaults.set(next, forKey: "anno_color_idx")
                }
            }
        }
    }

    var markerPalette: [UInt32] {
        get { Self.parsePalette(defaults.string(forKey: "anno_marker_palette"), fallback: Self.defaultMarkerPalette) }
        set {
            let clamped = Array(newValue.prefix(12)).map { $0 & 0xffffff }
            guard !clamped.isEmpty else { return }
            defaults.set(clamped.map { String(format: "%06X", $0) }.joined(separator: ","),
                         forKey: "anno_marker_palette")
            if !clamped.contains(markerColor) {
                markerColor = clamped[0]
                defaults.set(String(format: "%06X", markerColor), forKey: "anno_marker_color")
            }
        }
    }

    var reedit: Reedit {
        get { Reedit(rawValue: defaults.string(forKey: "anno_reedit") ?? "on") ?? .on }
        set { defaults.set(newValue.rawValue, forKey: "anno_reedit") }
    }

    var quickMark: Bool {
        get { (defaults.string(forKey: "anno_quick_mark") ?? "on") == "on" }
        set { defaults.set(newValue ? "on" : "off", forKey: "anno_quick_mark") }
    }

    var penCursor: PenCursor {
        get { PenCursor(rawValue: defaults.string(forKey: "anno_pen_cursor") ?? "cross_dot") ?? .crossDot }
        set { defaults.set(newValue.rawValue, forKey: "anno_pen_cursor") }
    }

    var clipSelection: Bool {
        get { defaults.bool(forKey: "anno_clip_selection") }
        set { defaults.set(newValue, forKey: "anno_clip_selection") }
    }

    var recognizePenShapes: Bool {
        get { defaults.bool(forKey: "anno_shape_recognize") }
        set { defaults.set(newValue, forKey: "anno_shape_recognize") }
    }

    var rememberTool: Bool {
        get { defaults.bool(forKey: "anno_capture_remember_tool") }
        set { defaults.set(newValue, forKey: "anno_capture_remember_tool") }
    }

    var lastTool: Int32 {
        get {
            let name = defaults.string(forKey: "anno_last_tool")
            return names.first { $0.value == name }?.key ?? T_NONE
        }
        set { defaults.set(names[newValue] ?? "none", forKey: "anno_last_tool") }
    }

    var beautifyEnabled: Bool {
        get { defaults.bool(forKey: "beautify_enabled") }
        set { defaults.set(newValue, forKey: "beautify_enabled") }
    }

    var beautifyPreset: Int32 {
        get {
            Self.parseOption(defaults.string(forKey: "beautify_preset"),
                             parser: beautify_parse_preset, fallback: Int32(BEAUTIFY_BG_OCEAN))
        }
        set {
            let idx = min(max(Int(newValue), 0), Self.beautifyPresetNames.count - 1)
            defaults.set(Self.beautifyPresetNames[idx], forKey: "beautify_preset")
        }
    }

    var beautifyPadding: Int32 {
        get {
            Self.parseOption(defaults.string(forKey: "beautify_padding"),
                             parser: beautify_parse_padding, fallback: Int32(BEAUTIFY_PAD_COMPACT))
        }
        set {
            let idx = min(max(Int(newValue), 0), Self.beautifyPaddingNames.count - 1)
            defaults.set(Self.beautifyPaddingNames[idx], forKey: "beautify_padding")
        }
    }

    var beautifyFrame: Int32 {
        get {
            Self.parseOption(defaults.string(forKey: "beautify_frame"),
                             parser: beautify_parse_frame, fallback: Int32(BEAUTIFY_FRAME_NONE))
        }
        set {
            let idx = min(max(Int(newValue), 0), Self.beautifyFrameNames.count - 1)
            defaults.set(Self.beautifyFrameNames[idx], forKey: "beautify_frame")
        }
    }

    var beautifyShadow: Bool {
        get { defaults.bool(forKey: "beautify_shadow") }
        set { defaults.set(newValue, forKey: "beautify_shadow") }
    }

    var beautifyRound: Bool {
        get { defaults.bool(forKey: "beautify_round") }
        set { defaults.set(newValue, forKey: "beautify_round") }
    }

    var beautifyPrefs: BeautifyPrefs {
        BeautifyPrefs(enabled: beautifyEnabled, preset: beautifyPreset, padding: beautifyPadding,
                      frame: beautifyFrame, shadow: beautifyShadow, round: beautifyRound)
    }

    var fill: Int32 { didSet { defaults.set(fill, forKey: "anno_fill") } }
    var stroke: Int32 { didSet { defaults.set(stroke, forKey: "anno_stroke") } }
    var mosaic: Int32 { didSet { defaults.set(mosaic, forKey: "anno_mosaic") } }
    var marker: Int32 { didSet { defaults.set(marker, forKey: "anno_marker") } }
    var highlight: Bool { didSet { defaults.set(highlight, forKey: "anno_highlight") } }
    var numberStyle: Int32 { didSet { defaults.set(numberStyle, forKey: "anno_number") } }
    var textStyle: Int32 { didSet { defaults.set(textStyle, forKey: "anno_text_style") } }
    var fontName: String { didSet { defaults.set(fontName, forKey: "anno_font") } }
    var numberTextColor: UInt32? {
        didSet {
            defaults.set(numberTextColor.map { String(format: "%06X", $0) } ?? "auto", forKey: "anno_number_text_color")
        }
    }

    private init() {
        let initial = [4, 16, 10, 24, 13, 3]
        defaults.register(defaults: [
            "anno_sizes": "4,16,10,24,13,3",
            "anno_palette": Self.defaultCommonPaletteHex,
            "anno_marker_palette": Self.defaultMarkerPaletteHex,
            "anno_same_color": true, "anno_color_idx": 0, "anno_custom_color": "2563EB",
            "anno_tool_colors": "", "anno_marker_color": "FFFF00", "anno_fill": 0, "anno_stroke": 0,
            "anno_mosaic": 0, "anno_marker": 0, "anno_highlight": false,
            "anno_number": 1, "anno_text_style": 0, "anno_number_text_color": "auto", "anno_font": "",
            "anno_reedit": "on", "anno_quick_mark": "on", "anno_pen_cursor": "cross_dot",
            "anno_capture_remember_tool": false, "anno_clip_selection": true, "anno_last_tool": "none",
            "beautify_enabled": false, "beautify_preset": "ocean", "beautify_padding": "compact",
            "beautify_frame": "none", "beautify_shadow": true, "beautify_round": true
        ])
        let store = defaults
        let common = Self.parsePalette(store.string(forKey: "anno_palette"), fallback: Self.defaultCommonPalette)
        let index = store.integer(forKey: "anno_color_idx")
        sharedColor = common.indices.contains(index)
            ? common[index]
            : Self.parsePalette(store.string(forKey: "anno_custom_color"), fallback: [0x2563EB])[0]
        markerColor = Self.parsePalette(store.string(forKey: "anno_marker_color"), fallback: [0xFFFF00])[0]
        for pair in (store.string(forKey: "anno_tool_colors") ?? "").split(separator: ",") {
            let parts = pair.split(separator: "=")
            if parts.count == 2, let value = UInt32(parts[1], radix: 16), value <= 0xffffff {
                toolColors[String(parts[0])] = value
            }
        }
        let storedSizes = (store.string(forKey: "anno_sizes") ?? "").split(separator: ",").compactMap { Int($0) }
        sizes = storedSizes.count == initial.count ? storedSizes : initial
        for tool in [T_PEN, T_MARKER, T_MOSAIC, T_TEXT, T_NUMBER, T_LENS] {
            let spec = Self.spec(tool)
            sizes[spec.index] = min(spec.range.upperBound, max(spec.range.lowerBound, sizes[spec.index]))
        }
        func mode(_ key: String) -> Int32 { Int32(min(2, max(0, store.integer(forKey: key)))) }
        fill = mode("anno_fill")
        stroke = Int32(truncatingIfNeeded: store.integer(forKey: "anno_stroke")) &
            (STROKE_DASHED | STROKE_GRADIENT | STROKE_HEAD_MASK)
        mosaic = mode("anno_mosaic")
        marker = mode("anno_marker")
        highlight = store.bool(forKey: "anno_highlight")
        numberStyle = mode("anno_number")
        textStyle = Int32(store.integer(forKey: "anno_text_style") & 7)
        fontName = store.string(forKey: "anno_font") ?? ""
        numberTextColor = UInt32(store.string(forKey: "anno_number_text_color") ?? "auto", radix: 16).flatMap {
            $0 <= 0xffffff ? $0 : nil
        }
    }

    private static func parsePalette(_ raw: String?, fallback: [UInt32]) -> [UInt32] {
        guard let raw else { return fallback }
        let values = raw.split(separator: ",").compactMap { UInt32($0, radix: 16) }
        if (1...12).contains(values.count), values.allSatisfy({ $0 <= 0xffffff }) { return values }
        return fallback
    }

    private static func parseOption(
        _ raw: String?,
        parser: (UnsafePointer<UInt16>?, UnsafeMutablePointer<Int32>?) -> Bool,
        fallback: Int32
    ) -> Int32 {
        guard let raw, !raw.isEmpty else { return fallback }
        let units = Array(raw.utf16) + [0]
        var out = fallback
        return DrawQueue.sync {
            units.withUnsafeBufferPointer { parser($0.baseAddress, &out) } ? out : fallback
        }
    }

    func resetAnnotationPageDefaults() {
        for key in ["anno_same_color", "anno_palette", "anno_marker_palette", "anno_reedit",
                    "anno_quick_mark", "anno_pen_cursor", "anno_capture_remember_tool", "anno_clip_selection",
                    "anno_shape_recognize"] {
            defaults.removeObject(forKey: key)
        }
        let index = defaults.integer(forKey: "anno_color_idx")
        if index >= 0 {
            let clamped = min(index, Self.defaultCommonPalette.count - 1)
            sharedColor = Self.defaultCommonPalette[clamped]
            defaults.set(clamped, forKey: "anno_color_idx")
        }
        if !Self.defaultMarkerPalette.contains(markerColor) {
            markerColor = Self.defaultMarkerPalette[0]
            defaults.set("FFFF00", forKey: "anno_marker_color")
        }
    }

    func resetBeautifyDefaults() {
        for key in ["beautify_enabled", "beautify_preset", "beautify_padding",
                    "beautify_frame", "beautify_shadow", "beautify_round"] {
            defaults.removeObject(forKey: key)
        }
    }

    static func spec(_ tool: Int32) -> (index: Int, range: ClosedRange<Int>, step: Int, presets: [Int]) {
        switch tool {
        case T_MARKER: return (1, 4...60, 2, [8, 16, 28, 44])
        case T_MOSAIC: return (2, 3...40, 1, [6, 10, 18, 30])
        case T_TEXT: return (3, 10...72, 1, [12, 18, 24, 36])
        case T_NUMBER: return (4, 8...32, 1, [8, 13, 20, 28])
        case T_LENS: return (5, 2...6, 1, [2, 3, 4, 6])
        default: return (0, 1...30, 1, [2, 4, 8, 16])
        }
    }

    subscript(size tool: Int32) -> Int {
        get { sizes[Self.spec(tool).index] }
        set {
            let spec = Self.spec(tool)
            sizes[spec.index] = min(spec.range.upperBound, max(spec.range.lowerBound, newValue))
            defaults.set(sizes.map(String.init).joined(separator: ","), forKey: "anno_sizes")
        }
    }

    func palette(for tool: Int32) -> [UInt32] {
        tool == T_MARKER || tool == T_HIGHLIGHT ? markerPalette : commonPalette
    }

    subscript(color tool: Int32) -> UInt32 {
        get {
            if tool == T_MARKER || tool == T_HIGHLIGHT { return markerColor }
            if !sameColor, let name = names[tool], let color = toolColors[name] { return color }
            return sharedColor
        }
        set {
            let hex = String(format: "%06X", newValue)
            if tool == T_MARKER || tool == T_HIGHLIGHT {
                markerColor = newValue
                defaults.set(hex, forKey: "anno_marker_color")
                return
            }
            if !sameColor, let name = names[tool] {
                toolColors[name] = newValue
                let list = toolColors.map { $0.key + "=" + String(format: "%06X", $0.value) }.sorted()
                defaults.set(list.joined(separator: ","), forKey: "anno_tool_colors")
                return
            }
            sharedColor = newValue
            let index = commonPalette.firstIndex(of: newValue)
            defaults.set(index ?? -1, forKey: "anno_color_idx")
            if index == nil { defaults.set(hex, forKey: "anno_custom_color") }
        }
    }
}
