import AppKit
import MicaCore

extension CALayer {
    func setEDR(_ enabled: Bool) {
        guard #available(macOS 15, *) else { return }
        toneMapMode = enabled ? .never : .automatic
        if #available(macOS 26, *) {
            preferredDynamicRange = enabled ? .high : .standard
            return
        }
        wantsExtendedDynamicRangeContent = enabled
    }
}

extension MicaSurface {
    static func extended(_ image: CGImage) -> Bool {
        guard image.bitsPerComponent >= 10, #available(macOS 15, *), let space = image.colorSpace else { return false }
        return CGColorSpaceUsesExtendedRange(space) || CGColorSpaceUsesITUR_2100TF(space)
    }

    static func hasHighlights(_ image: CGImage) -> Bool {
        extended(image) && calculateHeadroom(image) > 1.005
    }

    static func linearCanvas(_ width: Int, _ height: Int) -> CGContext? {
        let info = CGBitmapInfo.byteOrder16Little.rawValue | CGBitmapInfo.floatComponents.rawValue |
            CGImageAlphaInfo.premultipliedLast.rawValue
        return CGContext(data: nil, width: width, height: height, bitsPerComponent: 16, bytesPerRow: width * 8,
                         space: CGColorSpace(name: CGColorSpace.extendedLinearSRGB)!, bitmapInfo: info)
    }

    static func calculateHeadroom(_ image: CGImage) -> Float {
        if #available(macOS 26, *) { return image.calculatedContentHeadroom }
        return scanHeadroom(image)
    }

    static func scanHeadroom(_ image: CGImage) -> Float {
        guard #available(macOS 15, *), let strip = linearCanvas(image.width, 16) else { return 1 }
        strip.setBlendMode(.copy)
        let pixels = strip.data!.assumingMemoryBound(to: SIMD4<Float16>.self)
        var peak = SIMD4<Float16>(repeating: 1)
        for row in stride(from: 0, to: image.height, by: 16) {
            let count = min(16, image.height - row)
            let rect = CGRect(x: 0, y: row, width: image.width, height: count)
            guard let part = image.cropping(to: rect) else { return 1 }
            strip.draw(part, in: CGRect(x: 0, y: 16 - count, width: image.width, height: count))
            for i in 0..<(image.width * count) { peak = pointwiseMax(peak, pixels[i]) }
        }
        return Float(max(peak.x, peak.y, peak.z))
    }

    @available(macOS 15, *)
    static func drawToneMapped(_ crop: CGImage, in context: CGContext, rect: CGRect) -> Bool {
        let peak = calculateHeadroom(crop)
        guard peak > 1.005 else {
            // Quartz rejects explicit tone mapping for untagged linear canvases.
            guard let white = crop.contentHeadroom == 0 ? CGImageCreateCopyWithContentHeadroom(1, crop) : crop
            else { return false }
            return context.draw(white, in: rect, by: .none, options: nil)
        }
        guard let tagged = CGImageCreateCopyWithContentHeadroom(peak, crop) else { return false }
        return context.draw(tagged, in: rect, by: .referenceWhiteBased, options: nil)
    }

    static func makeToneMappedOwnedImg(_ crop: CGImage, targetSpace: CGColorSpace) -> OwnedImg? {
        let info = CGBitmapInfo.byteOrder32Little.rawValue | CGImageAlphaInfo.premultipliedFirst.rawValue
        guard #available(macOS 15, *), let output = OwnedImg(width: crop.width, height: crop.height),
              let context = CGContext(data: output.raw.px, width: crop.width, height: crop.height,
                                      bitsPerComponent: 8, bytesPerRow: crop.width * 4,
                                      space: targetSpace, bitmapInfo: info) else { return nil }
        let rect = CGRect(x: 0, y: 0, width: crop.width, height: crop.height)
        context.setFillColor(CGColor(gray: 1, alpha: 1))
        context.fill(rect)
        return drawToneMapped(crop, in: context, rect: rect) ? output : nil
    }

    static func exportImage(_ image: CGImage, hdr: Bool) throws -> CGImage {
        if hdr { return image }
        guard let standard = sdrImage(image) else { throw CocoaError(.fileWriteUnknown) }
        return standard
    }

    static func sdrImage(_ image: CGImage) -> CGImage? {
        guard extended(image) else { return image }
        let space = CGColorSpace(name: CGColorSpace.displayP3)!
        guard let output = makeToneMappedOwnedImg(image, targetSpace: space) else { return nil }
        return makeCGImage(from: output, colorSpace: space)
    }

    // The shared renderer places the screenshot differently for each frame style.
    // Two solid inputs give the exact aperture, including its anti-aliased corners.
    static func beautifyHDR(_ image: CGImage, prefs: BeautifyPrefs, space: CGColorSpace) -> CGImage? {
        let width = image.width, height = image.height
        guard #available(macOS 15, *), let input = OwnedImg(width: width, height: height) else { return nil }
        memset(input.raw.px, 0, width * height * 4)
        guard let black = applyBeautify(to: input, prefs: prefs, colorSpace: space) else { return nil }
        memset(input.raw.px, 255, width * height * 4)
        guard let white = applyBeautify(to: input, prefs: prefs, colorSpace: space),
              let dark = black.dataProvider?.data, let light = white.dataProvider?.data,
              let frame = linearCanvas(black.width, black.height),
              let source = linearCanvas(width, height) else { return nil }
        source.draw(image, in: CGRect(x: 0, y: 0, width: width, height: height))
        frame.draw(black, in: CGRect(x: 0, y: 0, width: black.width, height: black.height))
        return withExtendedLifetime((dark, light)) {
            let a = CFDataGetBytePtr(dark)!, b = CFDataGetBytePtr(light)!
            let count = black.width * black.height
            // Some title bars also sample the input. Locate the bottom of the card first.
            guard let last = (0..<count).last(where: { b[$0 * 4] > a[$0 * 4] }) else { return nil }
            let y0 = last / black.width + 1 - height
            guard y0 >= 0 else { return nil }
            let middle = (y0 + height / 2) * black.width
            guard let x0 = (0...black.width - width).first(where: {
                b[(middle + $0) * 4] > a[(middle + $0) * 4]
            }) else { return nil }
            let src = source.data!.assumingMemoryBound(to: SIMD4<Float16>.self)
            let dst = frame.data!.assumingMemoryBound(to: SIMD4<Float16>.self)
            for y in 0..<height {
                for x in 0..<width {
                    let i = (y0 + y) * black.width + x0 + x
                    let coverage = Float16(Int(b[i * 4]) - Int(a[i * 4])) / 255
                    let pixel = src[y * width + x]
                    dst[i] += SIMD4(pixel.x, pixel.y, pixel.z, 0) * coverage * dst[i].w
                }
            }
            return frame.makeImage()
        }
    }
}
