import CoreGraphics
import CoreText
import Foundation

struct TranslatePictureRenderer {
    func render(_ image: CGImage, paragraphs: [TranslateParagraph], translations: [String]) throws -> CGImage {
        try DrawQueue.sync {
            let width = image.width
            let height = image.height
            guard let space = image.colorSpace, space.model == .rgb,
                  let context = CGContext(data: nil, width: width, height: height, bitsPerComponent: 8,
                                          bytesPerRow: width * 4, space: space,
                                          bitmapInfo: CGImageAlphaInfo.premultipliedLast.rawValue |
                                            CGBitmapInfo.byteOrder32Big.rawValue),
                  let pixels = context.data?.assumingMemoryBound(to: UInt8.self) else {
                throw TranslateErrorCode.layout
            }
            let canvas = CGRect(x: 0, y: 0, width: width, height: height)
            context.draw(image, in: canvas)
            context.translateBy(x: 0, y: CGFloat(height))
            context.scaleBy(x: 1, y: -1)
            for (paragraph, text) in zip(paragraphs, translations) {
                try Task.checkCancellation()
                let rect = paragraph.bounds
                let textBox = rect.insetBy(dx: min(3, rect.width * 0.04), dy: min(2, rect.height * 0.06))
                let transform = CGAffineTransform(translationX: rect.midX, y: rect.midY)
                    .rotated(by: paragraph.angle).translatedBy(x: -rect.midX, y: -rect.midY)
                guard !textBox.isEmpty, canvas.contains(textBox.applying(transform)) else {
                    throw TranslateErrorCode.layout
                }
                let background = sampleBackground(pixels, width: width, height: height, rect: rect, transform: transform)
                let light = background[0] * 0.2126 + background[1] * 0.7152 + background[2] * 0.0722 > 0.48
                let ink = CGColor(gray: light ? 0 : 1, alpha: 1)
                guard let frame = fittedFrame(text, size: textBox.size, color: ink),
                      let fill = CGColor(colorSpace: space, components: background + [1]) else {
                    throw TranslateErrorCode.layout
                }
                context.saveGState()
                context.concatenate(transform)
                context.setFillColor(fill)
                context.fill(rect)
                context.translateBy(x: textBox.minX, y: textBox.maxY)
                context.scaleBy(x: 1, y: -1)
                context.textMatrix = .identity
                CTFrameDraw(frame, context)
                context.restoreGState()
            }
            guard let output = context.makeImage() else { throw TranslateErrorCode.layout }
            return output
        }
    }

    private func fittedFrame(_ text: String, size: CGSize, color: CGColor) -> CTFrame? {
        let path = CGPath(rect: CGRect(origin: .zero, size: size), transform: nil)
        func fit(_ fontSize: CGFloat) -> CTFrame? {
            let font = CTFontCreateUIFontForLanguage(.system, fontSize, nil)!
            let attributed = NSAttributedString(string: text, attributes: [
                NSAttributedString.Key(kCTFontAttributeName as String): font,
                NSAttributedString.Key(kCTForegroundColorAttributeName as String): color
            ])
            let framesetter = CTFramesetterCreateWithAttributedString(attributed)
            let frame = CTFramesetterCreateFrame(framesetter, CFRangeMake(0, 0), path, nil)
            guard CTFrameGetVisibleStringRange(frame).length == attributed.length else { return nil }
            let lines = CTFrameGetLines(frame) as! [CTLine]
            var origins = Array(repeating: CGPoint.zero, count: lines.count)
            CTFrameGetLineOrigins(frame, CFRangeMake(0, 0), &origins)
            for (line, origin) in zip(lines, origins) {
                var ascent: CGFloat = 0
                var descent: CGFloat = 0
                let width = CTLineGetTypographicBounds(line, &ascent, &descent, nil) - CTLineGetTrailingWhitespaceWidth(line)
                guard origin.x + width <= size.width, origin.y >= descent,
                      origin.y + ascent <= size.height + 0.5 else { return nil }
                let ink = CTLineGetBoundsWithOptions(line, .useGlyphPathBounds).offsetBy(dx: origin.x, dy: origin.y)
                if !ink.isEmpty && !path.boundingBoxOfPath.insetBy(dx: -0.5, dy: -0.5).contains(ink) { return nil }
            }
            return frame
        }
        var lower: CGFloat = 7
        var upper = min(120, size.height)
        guard var best = fit(lower) else { return nil }
        while upper - lower > 0.25 {
            let mid = (lower + upper) / 2
            guard let frame = fit(mid) else {
                upper = mid
                continue
            }
            best = frame
            lower = mid
        }
        return best
    }

    private func sampleBackground(_ pixels: UnsafePointer<UInt8>, width: Int, height: Int,
                                  rect: CGRect, transform: CGAffineTransform) -> [CGFloat] {
        var offsets = [Int]()
        for step in 0...8 {
            let ratio = CGFloat(step) / 8
            let points = [
                CGPoint(x: rect.minX + rect.width * ratio, y: rect.minY - 3),
                CGPoint(x: rect.minX + rect.width * ratio, y: rect.maxY + 3),
                CGPoint(x: rect.minX - 3, y: rect.minY + rect.height * ratio),
                CGPoint(x: rect.maxX + 3, y: rect.minY + rect.height * ratio)
            ]
            for point in points {
                let sampled = point.applying(transform)
                let x = min(max(Int(sampled.x.rounded()), 0), width - 1)
                let y = min(max(Int(sampled.y.rounded()), 0), height - 1)
                offsets.append((y * width + x) * 4)
            }
        }
        return (0..<3).map { channel in
            let values = offsets.map { pixels[$0 + channel] }.sorted()
            return CGFloat(values[values.count / 2]) / 255
        }
    }
}
