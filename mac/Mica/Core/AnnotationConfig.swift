import Foundation
import MicaCore

@MainActor final class AnnotationConfig {
    static let shared = AnnotationConfig()
    private let defaults = AppConfig.shared.defaults
    private let common: [UInt32]
    private let markers: [UInt32]
    private let sameColor: Bool
    private var sizes: [Int]
    private var sharedColor: UInt32
    private var markerColor: UInt32
    private var toolColors = [String: UInt32]()
    private let names = [T_RECT: "rect", T_ELLIPSE: "ellipse", T_LINE: "line", T_ARROW: "arrow",
                         T_PEN: "pen", T_LENS: "magnifier"]

    var fill: Int32 { didSet { defaults.set(fill, forKey: "anno_fill") } }
    var stroke: Int32 { didSet { defaults.set(stroke, forKey: "anno_stroke") } }
    var mosaic: Int32 { didSet { defaults.set(mosaic, forKey: "anno_mosaic") } }
    var marker: Int32 { didSet { defaults.set(marker, forKey: "anno_marker") } }
    var highlight: Bool { didSet { defaults.set(highlight, forKey: "anno_highlight") } }

    private init() {
        let palette = "EF4444,F59E0B,16A34A,2563EB,7C3AED,0F172A,FFFFFF,06B6D4"
        let markerPalette = "FFFF00,55FF7F,FFAA00,55FFFF,AAAAFF,FFAAFF"
        let initial = [4, 16, 10, 24, 13, 3]
        defaults.register(defaults: [
            "anno_sizes": "4,16,10,24,13,3", "anno_palette": palette, "anno_marker_palette": markerPalette,
            "anno_same_color": true, "anno_color_idx": 0, "anno_custom_color": "2563EB",
            "anno_tool_colors": "", "anno_marker_color": "FFFF00", "anno_fill": 0, "anno_stroke": 0,
            "anno_mosaic": 0, "anno_marker": 0, "anno_highlight": false
        ])
        let store = defaults
        func colors(_ key: String, _ fallback: String) -> [UInt32] {
            let values = store.string(forKey: key)!.split(separator: ",").compactMap { UInt32($0, radix: 16) }
            if (1...12).contains(values.count), values.allSatisfy({ $0 <= 0xffffff }) { return values }
            return fallback.split(separator: ",").map { UInt32($0, radix: 16)! }
        }
        common = colors("anno_palette", palette)
        markers = colors("anno_marker_palette", markerPalette)
        sameColor = store.bool(forKey: "anno_same_color")
        let index = store.integer(forKey: "anno_color_idx")
        sharedColor = common.indices.contains(index) ? common[index] : colors("anno_custom_color", "2563EB")[0]
        markerColor = colors("anno_marker_color", "FFFF00")[0]
        for pair in store.string(forKey: "anno_tool_colors")!.split(separator: ",") {
            let parts = pair.split(separator: "=")
            if parts.count == 2, let value = UInt32(parts[1], radix: 16), value <= 0xffffff {
                toolColors[String(parts[0])] = value
            }
        }
        let storedSizes = store.string(forKey: "anno_sizes")!.split(separator: ",").compactMap { Int($0) }
        sizes = storedSizes.count == initial.count ? storedSizes : initial
        for tool in [T_PEN, T_MARKER, T_MOSAIC, T_LENS] {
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
    }

    static func spec(_ tool: Int32) -> (index: Int, range: ClosedRange<Int>, step: Int, presets: [Int]) {
        switch tool {
        case T_MARKER: return (1, 4...60, 2, [8, 16, 28, 44])
        case T_MOSAIC: return (2, 3...40, 1, [6, 10, 18, 30])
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
        tool == T_MARKER || tool == T_HIGHLIGHT ? markers : common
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
            let index = common.firstIndex(of: newValue)
            defaults.set(index ?? -1, forKey: "anno_color_idx")
            if index == nil { defaults.set(hex, forKey: "anno_custom_color") }
        }
    }
}
