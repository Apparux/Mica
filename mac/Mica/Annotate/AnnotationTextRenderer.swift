import AppKit
import CoreText
import MicaCore

struct AnnotationTextRenderer {
    let font: CTFont
    let ascentPx: CGFloat
    let descentPx: CGFloat
    let leadingPx: CGFloat
    let lineHeightPx: CGFloat
    let color: UInt32
    private let lines: [CTLine]
    private let underline: Bool
    let widthPx: CGFloat
    var heightPx: CGFloat { lineHeightPx * CGFloat(lines.count) }

    init(_ item: OwnedAnno) {
        let number = item.raw.tool == T_NUMBER
        let size = number ? DrawQueue.sync { ov_num_font_px(item.raw.size) } : item.raw.size
        self.init(text: item.text, pixelSize: CGFloat(size), name: item.fontName, style: item.textStyle,
                  color: number ? item.numberTextColor ?? item.raw.color : item.raw.color)
    }

    private init(text: String, pixelSize: CGFloat, name: String, style: Int32, color: UInt32) {
        let base = name.isEmpty ? CTFontCreateUIFontForLanguage(.system, pixelSize, nil)! :
            CTFontCreateWithName(name as CFString, pixelSize, nil)
        let weight = style & OwnedAnno.bold == 0 ? base :
            CTFontCreateCopyWithSymbolicTraits(base, 0, nil, .traitBold, .traitBold) ?? base
        var shear = CGAffineTransform(a: 1, b: 0, c: 0.212556, d: 1, tx: 0, ty: 0)
        font = style & OwnedAnno.italic == 0 ? weight :
            CTFontCreateCopyWithSymbolicTraits(weight, 0, nil, .traitItalic, .traitItalic) ??
            CTFontCreateCopyWithAttributes(weight, 0, &shear, nil)
        ascentPx = ceil(CTFontGetAscent(font))
        descentPx = ceil(CTFontGetDescent(font))
        leadingPx = ceil(CTFontGetLeading(font))
        lineHeightPx = max(pixelSize, ascentPx + descentPx + leadingPx)
        self.color = color
        underline = style & OwnedAnno.underline != 0
        let attributes: [NSAttributedString.Key: Any] = [
            .font: font, NSAttributedString.Key(kCTForegroundColorFromContextAttributeName as String): true
        ]
        lines = text.split(omittingEmptySubsequences: false, whereSeparator: \.isNewline).map {
            CTLineCreateWithAttributedString(NSAttributedString(string: String($0), attributes: attributes))
        }
        let advance = lines.map { CTLineGetTypographicBounds($0, nil, nil, nil) }.max()!
        let overhang = style & OwnedAnno.italic != 0 && !text.isEmpty ? ceil(pixelSize * 0.22) : 0
        widthPx = max(1, ceil(advance) + overhang)
    }

    func bounds(at origin: POINT) -> RECT {
        RECT(left: origin.x, top: origin.y, right: origin.x + Int32(widthPx), bottom: origin.y + Int32(heightPx))
    }

    func draw(at origin: POINT, on target: Surf) {
        let margin = Int32(ceil(CTFontGetSize(font) / 3))
        Self.composite(rect_inflate(bounds(at: origin), margin), on: target) { context in
            context.setFillColor(Self.ink(color))
            for (row, line) in lines.enumerated() {
                let baseline = CGFloat(origin.y) + CGFloat(row) * lineHeightPx + ascentPx
                context.textPosition = CGPoint(x: CGFloat(origin.x), y: -baseline)
                CTLineDraw(line, context)
                if underline {
                    let thickness = max(1, CTFontGetUnderlineThickness(font).rounded())
                    let bottom = -baseline + CTFontGetUnderlinePosition(font).rounded() - thickness
                    context.fill(CGRect(x: CGFloat(origin.x), y: bottom,
                                        width: CTLineGetTypographicBounds(line, nil, nil, nil), height: thickness))
                }
            }
        }
    }

    static func drawNumber(_ value: Int32, at center: POINT, radius: Int32, color: UInt32, on target: Surf) {
        let digits = String(value)
        let size = max(8, (CGFloat(radius) * (digits.count > 1 ? 1.05 : 1.25)).rounded(.down))
        let label = Self(text: digits, pixelSize: size, name: "", style: OwnedAnno.bold, color: color)
        let line = label.lines[0]
        let inkBounds = CTLineGetBoundsWithOptions(line, .useGlyphPathBounds)
        let factor = min(1, CGFloat(radius) * 1.64 / inkBounds.width)
        composite(rect_inflate(rect_corners(center, center), radius), on: target) { context in
            context.setFillColor(ink(color))
            context.translateBy(x: CGFloat(center.x) + 0.5, y: -CGFloat(center.y) - 0.5)
            context.scaleBy(x: factor, y: factor)
            context.textPosition = CGPoint(x: -inkBounds.midX, y: -inkBounds.midY)
            CTLineDraw(line, context)
        }
    }

    static func ink(_ rgb: UInt32) -> CGColor {
        let channels = [16, 8, 0].map { CGFloat((rgb >> $0) & 255) / 255 }
        return CGColor(colorSpace: CGColorSpaceCreateDeviceRGB(), components: channels + [1])!
    }

    // The temporary bitmap uses world x and negated world y, even for a clipped tile.
    static func composite(_ bounds: RECT, on target: Surf, draw: (CGContext) -> Void) {
        DrawQueue.assertIsolated()
        var clip = rect_isect(bounds, target.clip)
        guard !rect_empty(&clip) else { return }
        let width = Int(clip.right - clip.left), height = Int(clip.bottom - clip.top)
        let format = CGBitmapInfo.byteOrder32Little.rawValue | CGImageAlphaInfo.premultipliedFirst.rawValue
        guard let context = CGContext(data: nil, width: width, height: height, bitsPerComponent: 8,
                                      bytesPerRow: width * 4, space: CGColorSpaceCreateDeviceRGB(),
                                      bitmapInfo: format) else { return }
        context.setShouldSmoothFonts(false)
        context.setShouldSubpixelQuantizeFonts(false)
        context.setShouldAntialias(true)
        context.translateBy(x: -CGFloat(clip.left), y: CGFloat(clip.bottom))
        context.textMatrix = .identity
        draw(context)
        withExtendedLifetime(context) {
            var surface = target
            let pixels = context.data!.assumingMemoryBound(to: UInt32.self)
            for y in 0..<height {
                let row = surf_at(&surface, clip.left, clip.top + Int32(y))!
                let source = pixels + y * width
                for x in 0..<width where source[x] != 0 {
                    let src = source[x], dst = row[x]
                    let invA = 255 - (src >> 24)
                    let red = min(255, ((src >> 16) & 255) + (((dst >> 16) & 255) * invA + 127) / 255)
                    let green = min(255, ((src >> 8) & 255) + (((dst >> 8) & 255) * invA + 127) / 255)
                    let blue = min(255, (src & 255) + ((dst & 255) * invA + 127) / 255)
                    row[x] = 0xff000000 | (red << 16) | (green << 8) | blue
                }
            }
        }
    }
}
