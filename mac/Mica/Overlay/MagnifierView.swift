import AppKit

extension AppConfig {
    var colorHex: Bool {
        get { defaults.bool(forKey: "color_hex") }
        set {
            defaults.set(newValue, forKey: "color_hex")
            NotificationCenter.default.post(name: .micaConfigDidChange, object: self, userInfo: ["key": "color_hex"])
        }
    }
}

extension DisplaySnapshot {
    final class Pixels {
        let image: CGImage
        private lazy var storage: (data: CFData, stride: Int, red: Int, blue: Int) = {
            let validAlpha: [CGImageAlphaInfo] = [
                .first, .premultipliedFirst, .noneSkipFirst,
                .last, .premultipliedLast, .noneSkipLast
            ]
            let validOrder: [CGImageByteOrderInfo] = [
                .orderDefault, .order32Little, .order32Big
            ]
            if image.bitsPerComponent == 8, image.bitsPerPixel == 32,
               !image.bitmapInfo.contains(.floatComponents), image.pixelFormatInfo == .packed,
               validAlpha.contains(image.alphaInfo), validOrder.contains(image.byteOrderInfo),
               let raw = image.dataProvider?.data {
                let little = image.byteOrderInfo == .order32Little
                let first = [.first, .premultipliedFirst, .noneSkipFirst].contains(image.alphaInfo)
                let red = first ? 1 : 0
                return (raw, image.bytesPerRow, little ? 3 - red : red, little ? 1 - red : red + 2)
            }
            let space = MicaSurface.extended(image) ? CGColorSpace(name: CGColorSpace.displayP3)! :
                (image.colorSpace?.model == .rgb ? image.colorSpace : nil)
                ?? CGColorSpace(name: CGColorSpace.sRGB)!
            let stride = image.width * 4
            var buffer = Data(count: image.height * stride)
            buffer.withUnsafeMutableBytes { ptr in
                let info = CGBitmapInfo.byteOrder32Little.rawValue | CGImageAlphaInfo.noneSkipFirst.rawValue
                let context = CGContext(data: ptr.baseAddress, width: image.width, height: image.height,
                                        bitsPerComponent: 8, bytesPerRow: stride, space: space, bitmapInfo: info)!
                context.interpolationQuality = .none
                context.draw(image, in: CGRect(x: 0, y: 0, width: image.width, height: image.height))
            }
            return (buffer as CFData, stride, 2, 0)
        }()

        init(_ image: CGImage) {
            self.image = image
        }

        func color(x: Int, y: Int, hex: Bool) -> String {
            let s = storage
            let bytes = CFDataGetBytePtr(s.data) + y * s.stride + x * 4
            let red = bytes[s.red]
            let green = bytes[(s.red + s.blue) / 2]
            let blue = bytes[s.blue]
            return hex ? String(format: "#%02X%02X%02X", red, green, blue) : "\(red), \(green), \(blue)"
        }
    }
}

final class MagnifierView: NSView {
    private let pixels: DisplaySnapshot.Pixels
    private let scale: CGFloat
    private let safeTop: CGFloat
    private let hints = [L10n.tr("MAG_HINT_COPY"), L10n.tr("MAG_HINT_FMT")]
    private let hintFont = NSFont.systemFont(ofSize: 11)
    private var x = 0
    private var y = 0
    private(set) var color = ""
    override var isFlipped: Bool { true }
    override func hitTest(_ point: NSPoint) -> NSView? { nil }

    init(_ snapshot: DisplaySnapshot) {
        pixels = DisplaySnapshot.Pixels(snapshot.cgImage)
        scale = snapshot.scale
        safeTop = snapshot.safeTopInset
        let font = hintFont
        let width = hints.map { ($0 as NSString).size(withAttributes: [.font: font]).width }.max()!
        super.init(frame: CGRect(x: 0, y: 0, width: max(145, ceil(width) + 20), height: 202))
        wantsLayer = true
        isHidden = true
    }

    required init?(coder: NSCoder) { fatalError() }

    static func origin(at point: CGPoint, size: CGSize, bounds: CGRect, safeTop: CGFloat,
                       avoiding actions: CGRect = .null) -> CGPoint {
        let right = bounds.maxX - size.width
        let bottom = bounds.maxY - size.height
        let left = point.x - size.width - 20
        let above = point.y - size.height - 24
        let x = point.x + 20 <= right ? point.x + 20 : left
        let y = point.y + 24 <= bottom ? point.y + 24 : above
        let preferred = CGPoint(x: min(max(bounds.minX, x), right), y: min(max(safeTop, y), bottom))
        guard CGRect(origin: preferred, size: size).intersects(actions) else { return preferred }
        let flipX = x == left ? point.x + 20 : left
        let flipY = y == above ? point.y + 24 : above
        let alternatives = [CGPoint(x: preferred.x, y: flipY), CGPoint(x: flipX, y: preferred.y),
                            CGPoint(x: flipX, y: flipY), CGPoint(x: preferred.x, y: actions.maxY + 8),
                            CGPoint(x: preferred.x, y: actions.minY - size.height - 8)]
        return alternatives.first {
            let card = CGRect(origin: $0, size: size)
            return card.minY >= safeTop && bounds.contains(card) && !card.intersects(actions)
        } ?? preferred
    }

    func follow(_ point: CGPoint, in bounds: CGRect, avoiding actions: CGRect = .null) {
        let origin = Self.origin(at: point, size: frame.size, bounds: bounds, safeTop: safeTop, avoiding: actions)
        setFrameOrigin(origin)
        x = min(max(Int(point.x * scale), 0), pixels.image.width - 1)
        y = min(max(Int(point.y * scale), 0), pixels.image.height - 1)
        color = pixels.color(x: x, y: y, hex: AppConfig.shared.colorHex)
        isHidden = false
        needsDisplay = true
    }

    override func draw(_ dirtyRect: NSRect) {
        let card = NSBezierPath(roundedRect: bounds.insetBy(dx: 0.5, dy: 0.5), xRadius: 12, yRadius: 12)
        NSColor(srgbRed: 15/255, green: 23/255, blue: 42/255, alpha: 1).setFill()
        card.fill()
        let outline = NSColor(srgbRed: 51/255, green: 65/255, blue: 85/255, alpha: 1)
        outline.set()
        card.stroke()
        CGRect(x: 10, y: 154, width: bounds.width - 20, height: 1).fill()

        let context = NSGraphicsContext.current!.cgContext
        let grid = CGRect(x: floor((bounds.width - 125) / 2), y: 10, width: 125, height: 95)
        let center = CGRect(x: grid.minX + 60, y: grid.minY + 45, width: 5, height: 5)
        let source = CGRect(x: x - 12, y: y - 9, width: 25, height: 19)
        let image = pixels.image
        let part = source.intersection(CGRect(x: 0, y: 0, width: image.width, height: image.height))
        let target = CGRect(x: grid.minX + (part.minX - source.minX) * 5,
                            y: grid.minY + (part.minY - source.minY) * 5,
                            width: part.width * 5, height: part.height * 5)
        NSColor.black.setFill()
        grid.fill()
        context.saveGState()
        context.interpolationQuality = .none
        context.translateBy(x: 0, y: target.maxY)
        context.scaleBy(x: 1, y: -1)
        context.draw(image.cropping(to: part)!, in: CGRect(x: target.minX, y: 0, width: target.width, height: target.height))
        context.restoreGState()

        NSColor(srgbRed: 37/255, green: 99/255, blue: 235/255, alpha: 0.35).setFill()
        CGRect(x: grid.minX, y: center.minY, width: 60, height: 5).fill()
        CGRect(x: center.maxX, y: center.minY, width: 60, height: 5).fill()
        CGRect(x: center.minX, y: grid.minY, width: 5, height: 45).fill()
        CGRect(x: center.minX, y: center.maxY, width: 5, height: 45).fill()
        NSColor.white.setStroke()
        context.stroke(center.insetBy(dx: -0.5 / scale, dy: -0.5 / scale), width: 1 / scale)

        let swatch = CGRect(x: 10, y: 131, width: 14, height: 14)
        context.saveGState()
        NSBezierPath(roundedRect: swatch, xRadius: 3, yRadius: 3).addClip()
        context.draw(image.cropping(to: CGRect(x: x, y: y, width: 1, height: 1))!, in: swatch)
        context.restoreGState()
        let soft = NSColor(srgbRed: 203/255, green: 213/255, blue: 225/255, alpha: 1)
        ("\(x), \(y)" as NSString).draw(at: CGPoint(x: 10, y: 110), withAttributes: [
            .font: NSFont.monospacedDigitSystemFont(ofSize: 12, weight: .regular), .foregroundColor: soft
        ])
        (color as NSString).draw(at: CGPoint(x: 30, y: 129), withAttributes: [
            .font: NSFont.monospacedSystemFont(ofSize: 13, weight: .semibold), .foregroundColor: NSColor.white
        ])
        for (index, hint) in hints.enumerated() {
            (hint as NSString).draw(at: CGPoint(x: 10, y: 161 + 16 * index),
                                    withAttributes: [.font: hintFont, .foregroundColor: soft])
        }
    }
}
