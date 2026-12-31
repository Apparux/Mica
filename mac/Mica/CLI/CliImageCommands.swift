import AppKit
import ImageIO
import MicaCore

struct CliBeautify: Decodable {
    var enabled = true
    var preset, padding, frame: String?
    var shadow, round: Bool?

    private enum Key: CodingKey { case preset, padding, frame, shadow, round }

    init(from decoder: Decoder) throws {
        let value = try decoder.singleValueContainer()
        if let flag = try? value.decode(Bool.self) {
            enabled = flag
            return
        }
        if let name = try? value.decode(String.self) {
            preset = name
            return
        }
        let fields = try decoder.container(keyedBy: Key.self)
        preset = try fields.decodeIfPresent(String.self, forKey: .preset)
        padding = try fields.decodeIfPresent(String.self, forKey: .padding)
        frame = try fields.decodeIfPresent(String.self, forKey: .frame)
        shadow = try fields.decodeIfPresent(Bool.self, forKey: .shadow)
        round = try fields.decodeIfPresent(Bool.self, forKey: .round)
    }
}

struct CliOp: Decodable {
    var type, color, text, font, textColor, calloutColor, labelColor, bg, background: String?
    var x, y, width, height, w, h, x1, y1, x2, y2, tx, ty, textX, textY: Double?
    var stroke, thickness, size, alpha, block, strength, radius, value, num, fontSize, maxWidth, bgAlpha: Int32?
    var bold, italic, underline, fill, card: Bool?
    var points: [[Double]]?
    var holes: [CliOp]?

    static let bad = CliReply.error(.usage, "bad_spec", "Invalid annotation specification")
    var weight: Int32? { (stroke ?? thickness ?? size).map { min(128, max(1, $0)) } }

    func point(_ a: Double?, _ b: Double?) throws -> POINT {
        guard let a, let b, abs(a) <= 1_000_000, abs(b) <= 1_000_000 else { throw Self.bad }
        return POINT(x: Int32(a.rounded()), y: Int32(b.rounded()))
    }

    func box() throws -> RECT {
        if let w = width ?? w, let h = height ?? h {
            let p = try point(x, y)
            let size = try point(w, h)
            guard size.x > 0, size.y > 0 else { throw Self.bad }
            return RECT(left: p.x, top: p.y, right: p.x + size.x, bottom: p.y + size.y)
        }
        let a = try point(x1, y1), b = try point(x2, y2)
        guard a.x != b.x, a.y != b.y else { throw Self.bad }
        return RECT(left: min(a.x,b.x), top: min(a.y,b.y), right: max(a.x,b.x), bottom: max(a.y,b.y))
    }

    static func rgb(_ string: String?, default fallback: UInt32) throws -> UInt32 {
        guard let name = string?.lowercased() else { return fallback }
        let colors: [String: UInt32] = ["red": 0xFF3B30, "green": 0x34C759, "blue": 0x007AFF,
            "yellow": 0xFFCC00, "orange": 0xFF9500, "purple": 0xAF52DE, "cyan": 0x32ADE6,
            "pink": 0xFF2D55, "white": 0xFFFFFF, "black": 0x111111, "gray": 0x8E8E93, "grey": 0x8E8E93]
        if let named = colors[name] { return named }
        let hex = name.dropFirst(name.hasPrefix("#") ? 1 : name.hasPrefix("0x") ? 2 : 0)
        guard hex.count == 6, hex.allSatisfy(\.isHexDigit), let value = UInt32(hex, radix: 16) else { throw bad }
        return value
    }

    func draw(on target: Surf, from source: Surf, sequence: inout Int32,
              label: (CliOp, Surf, UInt32, Int32?) throws -> Void) throws {
        var dst = target, src = source
        let ink = try Self.rgb(color, default: 0xFF3B30)
        let line = weight ?? 3
        let opacity = alpha.map { min(255, max(0, $0)) }
        switch type?.lowercased() {
        case "rect":
            let r = try box()
            if fill == true { d_fill_alpha(&dst, r, ink, opacity ?? 96) }
            if fill != true || weight != nil { d_frame(&dst, r, line, ink) }
        case "ellipse":
            let r = try box()
            let rx = Float(r.right - r.left - line) / 2, ry = Float(r.bottom - r.top - line) / 2
            if min(rx, ry) <= 0 { return d_frame(&dst, r, line, ink) }
            d_ellipse(&dst, Float(r.left + r.right) / 2, Float(r.top + r.bottom) / 2, rx, ry, Float(line), ink, opacity ?? 255)
        case "line", "arrow":
            let a = try point(x1,y1), b = try point(x2,y2)
            if type?.lowercased() == "arrow" {
                return d_arrow(&dst, Float(a.x)+0.5, Float(a.y)+0.5, Float(b.x)+0.5, Float(b.y)+0.5, Float(line), ink)
            }
            d_line(&dst, Float(a.x)+0.5, Float(a.y)+0.5, Float(b.x)+0.5, Float(b.y)+0.5, Float(line), ink, opacity ?? 255)
        case "highlight", "pen", "marker":
            guard let points, !points.isEmpty else { return d_fill_alpha(&dst, try box(), ink, opacity ?? 96) }
            let marker = type?.lowercased() != "pen"
            let size = Float(weight ?? (marker ? 18 : 3))
            let alpha = opacity ?? (marker ? 110 : 255)
            let xy = try points.flatMap { pair -> [Float] in
                guard pair.count == 2 else { throw Self.bad }
                let p = try point(pair[0], pair[1])
                return [Float(p.x) + 0.5, Float(p.y) + 0.5]
            }
            if points.count == 1 { return d_disc(&dst, xy[0], xy[1], size / 2, ink, alpha) }
            d_polyline(&dst, xy, Int32(points.count), size, ink, alpha, marker)
        case "mosaic": d_mosaic(&dst, &src, try box(), min(64, max(2, block ?? strength ?? weight ?? 12)))
        case "blur": d_gaussian_blur(&dst, &src, try box(), min(64, max(2, radius ?? strength ?? weight ?? 14)))
        case "spot":
            let areas = try holes?.map { try $0.box() } ?? [box()]
            guard !areas.isEmpty else { throw Self.bad }
            d_spot(&dst, areas, Int32(areas.count))
        case "number":
            try label(self, dst, ink, value ?? num ?? sequence)
            sequence += 1
        case "text": try label(self, dst, ink, nil)
        default: throw Self.bad
        }
    }
}

struct CliSpec: Decodable {
    let ops: [CliOp]?
    let beautify: CliBeautify?
}

extension CliCommand {
    static func load(_ url: URL) throws -> (img: OwnedImg, colorSpace: CGColorSpace, originScale: CGFloat) {
        guard let image = MicaSurface.decodeImageSource(CGImageSourceCreateWithURL(url as CFURL, nil)) else {
            throw CliReply.error(.failure, "image_read", "Cannot read \(url.path)")
        }
        return image
    }

    @MainActor func annotate(label: (CliOp, Surf, UInt32, Int32?) throws -> Void) throws -> CliReply {
        let sources = count("ops", "spec", "stdin")
        guard let path = self["image"], sources == 1 || (sources == 0 && has("beautify")) else { throw CliReply.usage }
        let data: Data
        switch (self["ops"], self["spec"], has("stdin")) {
        case (let ops?, _, _): data = Data(ops.utf8)
        case (_, let spec?, _) where spec != "-": data = try Data(contentsOf: file(spec), options: .mappedIfSafe)
        case (_, _, true): data = FileHandle.standardInput.readDataToEndOfFile()
        default: data = Data("[]".utf8)
        }
        guard data.count <= 16 * 1024 * 1024 else { throw CliOp.bad }
        let decoder = JSONDecoder()
        decoder.keyDecodingStrategy = .convertFromSnakeCase
        let spec: CliSpec
        switch try? decoder.decode([CliOp].self, from: data) {
        case let array?: spec = CliSpec(ops: array, beautify: nil)
        case nil:
            guard let object = try? decoder.decode(CliSpec.self, from: data) else { throw CliOp.bad }
            spec = object
        }
        let prefs = try beautify(spec.beautify)
        guard spec.ops != nil || prefs != nil else { throw CliOp.bad }
        let input = try Self.load(file(path))
        guard let canvas = input.img.copy() else { throw CocoaError(.fileReadTooLarge) }
        let ops = spec.ops ?? []
        try DrawQueue.sync {
            try input.img.withSurf { original in
                try canvas.withSurf { target in
                    var next: Int32 = 1
                    for op in ops { try op.draw(on: target, from: original, sequence: &next, label: label) }
                }
            }
        }
        let image = try Self.render(canvas, space: input.colorSpace, prefs: prefs)
        let url = destination()
        try Self.save(image, at: url)
        return CliReply(["path": url.path, "width": image.width, "height": image.height, "applied": ops.count], text: url.path)
    }

    static func render(_ source: OwnedImg, space: CGColorSpace, prefs: BeautifyPrefs?) throws -> CGImage {
        let result = prefs.map { MicaSurface.applyBeautify(to: source, prefs: $0, colorSpace: space) }
            ?? MicaSurface.makeCGImage(from: source, colorSpace: space)
        guard let result else { throw CocoaError(.fileWriteUnknown) }
        return result
    }

    static func save(_ image: CGImage, at url: URL) throws {
        let jpeg = ["jpg","jpeg"].contains(url.pathExtension.lowercased())
        try MicaSurface.writeImage(image, format: jpeg ? .jpeg(quality: 0.95) : .png, to: url)
    }
}
