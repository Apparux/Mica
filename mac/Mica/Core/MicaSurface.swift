import AppKit
import CoreText
import CoreVideo
import Foundation
import ImageIO
import IOSurface
import MicaCore
import UniformTypeIdentifiers

enum MicaSurface {
    // Local top-left points to a half-open pixel clip.
    static func pixelRect(_ rect: CGRect, scale: CGFloat) -> RECT {
        RECT(left: Int32(floor(rect.minX * scale)), top: Int32(floor(rect.minY * scale)),
             right: Int32(ceil(rect.maxX * scale)), bottom: Int32(ceil(rect.maxY * scale)))
    }

    static func copy(_ rect: RECT, from source: Surf, to destination: Surf) {
        var source = source, destination = destination
        let bytes = Int(rect.right - rect.left) * 4
        for y in rect.top..<rect.bottom {
            memcpy(surf_at(&destination, rect.left, y), surf_at(&source, rect.left, y), bytes)
        }
    }

    static func copyFromBGRA(pixelBuffer: CVPixelBuffer) -> OwnedImg? {
        guard CVPixelBufferGetPixelFormatType(pixelBuffer) == kCVPixelFormatType_32BGRA,
              CVPixelBufferLockBaseAddress(pixelBuffer, .readOnly) == kCVReturnSuccess else { return nil }
        defer { CVPixelBufferUnlockBaseAddress(pixelBuffer, .readOnly) }

        let w = CVPixelBufferGetWidth(pixelBuffer), h = CVPixelBufferGetHeight(pixelBuffer)
        let bytesPerRow = CVPixelBufferGetBytesPerRow(pixelBuffer)
        guard bytesPerRow % 4 == 0, bytesPerRow / 4 >= w,
              let source = CVPixelBufferGetBaseAddress(pixelBuffer),
              let image = OwnedImg(width: w, height: h) else { return nil }
        // Surf stride is in pixels. Only PanelTile.pitch stays in bytes.
        let stride = bytesPerRow / 4
        let pixels = source.assumingMemoryBound(to: UInt32.self)
        if stride == w {
            memcpy(image.raw.px, pixels, w * h * 4)
        } else {
            for y in 0..<h {
                memcpy(image.raw.px + y * w, pixels + y * stride, w * 4)
            }
        }
        return image
    }

    static func copyToOwnedImg(_ image: CGImage) -> (img: OwnedImg, colorSpace: CGColorSpace)? {
        let space = extended(image) ? CGColorSpace(name: CGColorSpace.displayP3)! :
            image.colorSpace ?? CGColorSpace(name: CGColorSpace.sRGB)!
        guard let img = copyToOwnedImg(image, in: space) else { return nil }
        if hasHighlights(image) { img.hdrCGImage = image }
        return (img, space)
    }

    static func copyToOwnedImg(_ image: CGImage, in space: CGColorSpace) -> OwnedImg? {
        if extended(image) { return makeToneMappedOwnedImg(image, targetSpace: space) }
        let info = CGBitmapInfo.byteOrder32Little.rawValue | CGImageAlphaInfo.premultipliedFirst.rawValue
        guard let result = OwnedImg(width: image.width, height: image.height),
              let context = CGContext(data: result.raw.px, width: image.width, height: image.height,
                                      bitsPerComponent: 8, bytesPerRow: image.width * 4,
                                      space: space, bitmapInfo: info) else { return nil }
        context.setBlendMode(.copy)
        context.draw(image, in: CGRect(x: 0, y: 0, width: image.width, height: image.height))
        return result
    }

    static func makeDisplayIOSurface(width: Int, height: Int, colorSpace: CGColorSpace) -> IOSurface? {
        let bytesPerRow = (width * 4 + 63) & ~63
        guard let surface = IOSurface(properties: [.width: width, .height: height, .bytesPerElement: 4,
                                                   .bytesPerRow: bytesPerRow, .pixelFormat: kCVPixelFormatType_32BGRA])
        else { return nil }
        if let icc = colorSpace.copyICCData() {
            IOSurfaceSetValue(surface, kIOSurfaceColorSpace, icc)
            return surface
        }
        if let name = colorSpace.name { IOSurfaceSetValue(surface, kIOSurfaceColorSpace, name) }
        return surface
    }

    @discardableResult
    static func withLockedSurf(surface: IOSurface, ox: Int32 = 0, oy: Int32 = 0, clip: RECT,
                               _ body: (inout Surf) -> Void) -> Bool {
        DrawQueue.assertIsolated()
        guard IOSurfaceLock(surface, [], nil) == 0 else { return false }
        let pixels = IOSurfaceGetBaseAddress(surface).assumingMemoryBound(to: UInt32.self)
        var surf = Surf(px: pixels, stride: Int32(IOSurfaceGetBytesPerRow(surface) / 4), ox: ox, oy: oy, clip: clip)
        body(&surf)
        return IOSurfaceUnlock(surface, [], nil) == 0
    }

    static func makeCGImage(from image: OwnedImg, colorSpace: CGColorSpace,
                            alphaInfo: CGImageAlphaInfo = .noneSkipFirst) -> CGImage? {
        let w = Int(image.raw.w), h = Int(image.raw.h)
        let data = withExtendedLifetime(image) {
            Data(bytes: image.raw.px, count: w * h * 4)
        }
        return makeCGImage(data: data, width: w, height: h, colorSpace: colorSpace, alphaInfo: alphaInfo)
    }

    private static func makeCGImage(data: Data, width: Int, height: Int, colorSpace: CGColorSpace,
                                    alphaInfo: CGImageAlphaInfo) -> CGImage? {
        guard let provider = CGDataProvider(data: data as CFData) else { return nil }
        let format: CGBitmapInfo = [.byteOrder32Little, CGBitmapInfo(rawValue: alphaInfo.rawValue)]
        return CGImage(width: width, height: height, bitsPerComponent: 8, bitsPerPixel: 32, bytesPerRow: width * 4,
                       space: colorSpace, bitmapInfo: format, provider: provider,
                       decode: nil, shouldInterpolate: false, intent: .defaultIntent)
    }

    static func applyBeautify(to source: OwnedImg, prefs: BeautifyPrefs, colorSpace: CGColorSpace) -> CGImage? {
        var out = Img()
        var hasAlpha = false
        let ok = DrawQueue.sync {
            var prefs = prefs
            return withExtendedLifetime(source) {
                beautify_apply(source.raw.px, source.raw.w, source.raw.w, source.raw.h, &prefs, &out, &hasAlpha)
            }
        }
        guard ok else { return nil }
        let width = Int(out.w), height = Int(out.h)
        // The provider keeps the C allocation alive through pasteboard encoding and asynchronous saves.
        let data = Data(bytesNoCopy: out.px, count: width * height * 4, deallocator: .custom { [out] _, _ in
            var image = out
            img_destroy(&image)
        })
        // bt_over_pixel returns straight alpha.
        return makeCGImage(data: data, width: width, height: height, colorSpace: colorSpace,
                           alphaInfo: hasAlpha ? .first : .noneSkipFirst)
    }

    static func renderBeautifyPreview(width: Int, height: Int, prefs: BeautifyPrefs, dark: Bool) -> CGImage? {
        renderSettingsImage(width: width, height: height) { pixels, w, h in
            var prefs = prefs
            beautify_render_preview(pixels, w, w, h, &prefs, dark)
        }
    }

    static func renderBeautifySwatch(width: Int, height: Int, preset: Int32, dark: Bool) -> CGImage? {
        renderSettingsImage(width: width, height: height) { pixels, w, h in
            beautify_render_swatch(pixels, w, w, h, preset, dark)
        }
    }

    private static func renderSettingsImage(width: Int, height: Int,
                                            draw: (UnsafeMutablePointer<UInt32>, Int32, Int32) -> Void) -> CGImage? {
        var data = Data(count: width * height * 4)
        data.withUnsafeMutableBytes { bytes in
            DrawQueue.sync {
                draw(bytes.bindMemory(to: UInt32.self).baseAddress!, Int32(width), Int32(height))
            }
        }
        return makeCGImage(data: data, width: width, height: height,
                           colorSpace: CGColorSpace(name: CGColorSpace.sRGB)!, alphaInfo: .noneSkipFirst)
    }

    static func flattenStraightAlphaToWhite(_ image: CGImage) -> CGImage? {
        guard let raw = image.dataProvider?.data else { return nil }
        let width = image.width, height = image.height
        var data = Data(count: width * height * 4)
        withExtendedLifetime(raw) {
            let pixels = CFDataGetBytePtr(raw)!
            data.withUnsafeMutableBytes { bytes in
                let dst = bytes.bindMemory(to: UInt8.self)
                for y in 0..<height {
                    let row = pixels + y * image.bytesPerRow
                    for x in 0..<width {
                        let offset = (y * width + x) * 4
                        let alpha = Int(row[x * 4 + 3])
                        let white = 255 * (255 - alpha) + 127
                        for channel in 0..<3 {
                            dst[offset + channel] = UInt8((Int(row[x * 4 + channel]) * alpha + white) / 255)
                        }
                        dst[offset + 3] = 255
                    }
                }
            }
        }
        return makeCGImage(data: data, width: width, height: height, colorSpace: image.colorSpace!,
                           alphaInfo: .noneSkipFirst)
    }

    static func cropSelection(_ quartzSel: CGRect, from snapshots: [DisplaySnapshot], at targetScale: CGFloat? = nil)
        -> (image: CGImage, pointSize: CGSize)? {
        let screens = snapshots.filter { !$0.quartzFrame.intersection(quartzSel).isEmpty }
        guard let first = screens.first else { return nil }
        if first.quartzFrame.contains(quartzSel) && targetScale == nil {
            let pixels = first.pixels(quartzSel).rect
            guard let image = first.cgImage.cropping(to: pixels) else { return nil }
            return (image, CGSize(width: pixels.width / first.scale, height: pixels.height / first.scale))
        }

        let scale = targetScale ?? DisplayGeometry.scale(for: quartzSel, in: screens)
        let wide = screens.contains { $0.cgImage.colorSpace?.name != CGColorSpace.sRGB }
        let space = CGColorSpace(name: wide ? CGColorSpace.displayP3 : CGColorSpace.sRGB)!
        let width = Int((quartzSel.width * scale).rounded())
        let height = Int((quartzSel.height * scale).rounded())
        let hdr = screens.contains { extended($0.cgImage) }
        guard let context = hdr ? linearCanvas(width, height) :
            CGContext(data: nil, width: width, height: height, bitsPerComponent: 8,
                                      bytesPerRow: 0, space: space, bitmapInfo: CGImageAlphaInfo.noneSkipLast.rawValue)
        else { return nil }
        context.setFillColor(CGColor(gray: 0, alpha: 1))
        context.fill(CGRect(x: 0, y: 0, width: width, height: height))
        context.interpolationQuality = .none
        for screen in screens {
            let part = screen.quartzFrame.intersection(quartzSel)
            let clip = screen.pixels(part).rect
            guard let image = screen.cgImage.cropping(to: clip) else { return nil }
            // A mixed-scale edge may cut a source pixel. Clip the destination, never stretch the fragment.
            let factor = scale / screen.scale
            let x = (screen.quartzFrame.minX - quartzSel.minX) * scale + clip.minX * factor
            let y = (quartzSel.maxY - screen.quartzFrame.minY) * scale - clip.maxY * factor
            let target = CGRect(x: x, y: y, width: clip.width * factor, height: clip.height * factor)
            context.draw(image, in: target)
        }
        guard let image = context.makeImage() else { return nil }
        return (image, quartzSel.size)
    }

    enum ImageFormat {
        case png
        case jpeg(quality: Double)
    }

    private static func encoded(_ image: CGImage, format: ImageFormat) throws -> Data {
        try autoreleasepool {
            let type: UTType
            let properties: CFDictionary?
            var output = image
            switch format {
            case .png:
                type = .png
                properties = nil
            case .jpeg(let quality):
                type = .jpeg
                properties = [kCGImageDestinationLossyCompressionQuality: quality] as CFDictionary
                if image.alphaInfo == .first && image.byteOrderInfo == .order32Little && image.bitsPerPixel == 32 {
                    guard let flattened = flattenStraightAlphaToWhite(image) else { throw CocoaError(.fileWriteUnknown) }
                    output = flattened
                }
            }
            let data = NSMutableData()
            guard let destination = CGImageDestinationCreateWithData(data, type.identifier as CFString, 1, nil)
            else { throw CocoaError(.fileWriteUnknown) }
            CGImageDestinationAddImage(destination, output, properties)
            guard CGImageDestinationFinalize(destination) else { throw CocoaError(.fileWriteUnknown) }
            return data as Data
        }
    }

    static func encodeHDRPNG(_ image: CGImage) throws -> Data {
        let info = CGBitmapInfo.byteOrder16Little.rawValue | CGImageAlphaInfo.premultipliedLast.rawValue
        guard #available(macOS 15, *), hasHighlights(image),
              let space = CGColorSpace(name: CGColorSpace.itur_2100_PQ),
              let pq = CGContext(data: nil, width: image.width, height: image.height, bitsPerComponent: 16,
                                 bytesPerRow: image.width * 8, space: space, bitmapInfo: info)
        else { throw CocoaError(.fileWriteUnknown) }
        if let data = image.dataProvider?.data, let sourceSpace = image.colorSpace,
           let converter = CGColorConversionInfo(src: sourceSpace, dst: space) {
            let source = CGColorBufferFormat(version: 0, bitmapInfo: image.bitmapInfo,
                                             bitsPerComponent: image.bitsPerComponent,
                                             bitsPerPixel: image.bitsPerPixel, bytesPerRow: image.bytesPerRow)
            let destination = CGColorBufferFormat(version: 0, bitmapInfo: CGBitmapInfo(rawValue: info), bitsPerComponent: 16,
                                                  bitsPerPixel: 64, bytesPerRow: pq.bytesPerRow)
            guard withExtendedLifetime(data, {
                converter.convert(width: image.width, height: image.height, to: pq.data!, format: destination,
                                  from: CFDataGetBytePtr(data)!, format: source, options: nil)
            }) else { throw CocoaError(.fileWriteUnknown) }
        } else {
            pq.draw(image, in: CGRect(x: 0, y: 0, width: image.width, height: image.height))
        }
        guard let output = pq.makeImage() else { throw CocoaError(.fileWriteUnknown) }
        let data = try encoded(output, format: .png)
        guard data.count > 24, data[24] == 16 else { throw CocoaError(.fileWriteUnknown) }
        return data
    }

    static func writeImage(_ image: CGImage, format: ImageFormat, to url: URL) throws {
        if case .png = format, hasHighlights(image) {
            try encodeHDRPNG(image).write(to: url, options: .atomic)
            return
        }
        guard let sdr = sdrImage(image) else { throw CocoaError(.fileWriteUnknown) }
        try encoded(sdr, format: format).write(to: url, options: .atomic)
    }

    @MainActor static func copyToPasteboard(_ image: CGImage, pointSize: CGSize, to pasteboard: NSPasteboard = .general) throws {
        try autoreleasepool {
            let item = NSPasteboardItem()
            guard let sdr = sdrImage(image) else { throw CocoaError(.fileWriteUnknown) }
            let png = try hasHighlights(image) ? encodeHDRPNG(image) : encoded(sdr, format: .png)
            guard let tiff = NSImage(cgImage: sdr, size: pointSize).tiffRepresentation,
                  item.setData(png, forType: .png),
                  item.setData(tiff, forType: .tiff) else { throw CocoaError(.fileWriteUnknown) }
            pasteboard.clearContents()
            guard pasteboard.writeObjects([item]) else { throw CocoaError(.fileWriteUnknown) }
        }
    }

    @MainActor static func makePinTextCard(_ text: String, maximumWidth: CGFloat, scale: CGFloat)
        -> (img: OwnedImg, colorSpace: CGColorSpace, originScale: CGFloat)? {
        let dark = NSApp.effectiveAppearance.bestMatch(from: [.darkAqua, .aqua]) == .darkAqua
        let paragraph = NSMutableParagraphStyle()
        paragraph.lineBreakMode = .byCharWrapping
        paragraph.lineSpacing = 3
        let mono = NSFont.monospacedSystemFont(ofSize: 15, weight: .regular)
        let system = NSFont.systemFont(ofSize: 15)
        let attributed = NSMutableAttributedString(string: text, attributes: [
            .font: mono, .paragraphStyle: paragraph,
            .foregroundColor: NSColor(white: dark ? 0.94 : 0.1, alpha: 1)
        ])
        var offset = 0
        for character in text {
            let length = character.utf16.count
            if !character.isASCII {
                attributed.addAttribute(.font, value: system, range: NSRange(location: offset, length: length))
            }
            offset += length
        }

        let inset: CGFloat = 16
        let framesetter = CTFramesetterCreateWithAttributedString(attributed)
        let constraint = CGSize(width: maximumWidth - 2 * inset, height: CGFloat.greatestFiniteMagnitude)
        let size = CTFramesetterSuggestFrameSizeWithConstraints(framesetter, CFRange(), nil, constraint, nil)
        let width = min(floor(maximumWidth), max(96, ceil(size.width) + 2 * inset + 1))
        let height = max(56, ceil(size.height) + 2 * inset + 2)
        let pixelWidth = Int(ceil(width * scale))
        let pixelHeight = Int(ceil(height * scale))
        let space = CGColorSpace(name: CGColorSpace.sRGB)!
        let info = CGBitmapInfo.byteOrder32Little.rawValue | CGImageAlphaInfo.premultipliedFirst.rawValue
        guard let image = OwnedImg(width: pixelWidth, height: pixelHeight),
              let context = CGContext(data: image.raw.px, width: pixelWidth, height: pixelHeight,
                                      bitsPerComponent: 8, bytesPerRow: pixelWidth * 4,
                                      space: space, bitmapInfo: info) else { return nil }
        context.scaleBy(x: scale, y: scale)
        let card = CGRect(x: 0, y: 0, width: width, height: height)
        context.setFillColor(CGColor(gray: dark ? 0.12 : 0.94, alpha: 1))
        context.fill(card)
        context.setFillColor(CGColor(gray: dark ? 0.19 : 1, alpha: 1))
        context.addPath(CGPath(roundedRect: card, cornerWidth: 10, cornerHeight: 10, transform: nil))
        context.fillPath()
        let textPath = CGPath(rect: card.insetBy(dx: inset, dy: inset), transform: nil)
        let frame = CTFramesetterCreateFrame(framesetter, CFRange(), textPath, nil)
        CTFrameDraw(frame, context)
        return (image, space, scale)
    }

    @MainActor static func decodePasteboardImage(from pasteboard: NSPasteboard = .general)
        -> (img: OwnedImg, colorSpace: CGColorSpace, originScale: CGFloat)? {
        autoreleasepool {
            let urls = pasteboard.readObjects(forClasses: [NSURL.self],
                                              options: [.urlReadingFileURLsOnly: true]) as? [URL] ?? []
            if !urls.isEmpty {
                var hasImageURL = false
                for url in urls {
                    let fileType = (try? url.resourceValues(forKeys: [.contentTypeKey]).contentType)
                        ?? UTType(filenameExtension: url.pathExtension)
                    guard fileType?.conforms(to: .image) == true else { continue }
                    hasImageURL = true
                    if let decoded = decodeImageSource(CGImageSourceCreateWithURL(url as CFURL, nil)) {
                        return decoded
                    }
                }
                guard !hasImageURL, let types = pasteboard.types, types.contains(.png),
                      !types.contains(.init("com.apple.icns")) else { return nil }
            }

            let logicalSize = NSImage(pasteboard: pasteboard)?.size
            let tiffData = pasteboard.data(forType: .tiff)
            if let pngData = pasteboard.data(forType: .png),
               let decoded = decodeImageSource(CGImageSourceCreateWithData(pngData as CFData, nil),
                                               companionTIFFData: tiffData,
                                               fallbackLogicalSize: logicalSize) {
                return decoded
            }
            guard urls.isEmpty else { return nil }
            if let tiffData,
               let decoded = decodeImageSource(CGImageSourceCreateWithData(tiffData as CFData, nil),
                                               fallbackLogicalSize: logicalSize) {
                return decoded
            }
            for item in pasteboard.pasteboardItems ?? [] {
                for pboardType in item.types where pboardType.rawValue != "com.apple.icns" {
                    guard let utType = UTType(pboardType.rawValue), utType.conforms(to: .image),
                          let data = item.data(forType: pboardType) else { continue }
                    if let decoded = decodeImageSource(CGImageSourceCreateWithData(data as CFData, nil),
                                                       companionTIFFData: tiffData,
                                                       fallbackLogicalSize: logicalSize) {
                        return decoded
                    }
                }
            }
            return nil
        }
    }

    private static func snapDisplayScale(_ raw: CGFloat) -> CGFloat {
        guard raw.isFinite, raw > 1.02 else { return 1.0 }
        let rounded = raw.rounded()
        return abs(raw - rounded) < 0.08 ? rounded : raw
    }

    static func decodeImageSource(_ source: CGImageSource?,
                                          companionTIFFData: Data? = nil,
                                          fallbackLogicalSize: CGSize? = nil)
        -> (img: OwnedImg, colorSpace: CGColorSpace, originScale: CGFloat)? {
        guard let source, CGImageSourceGetCount(source) > 0,
              let cgImage = CGImageSourceCreateImageAtIndex(source, 0,
                                                            [kCGImageSourceShouldCache: false] as CFDictionary)
        else { return nil }

        let props = CGImageSourceCopyPropertiesAtIndex(source, 0, nil) as? [CFString: Any]
        let orientation = (props?[kCGImagePropertyOrientation] as? NSNumber)?.intValue ?? 1
        let srcW = cgImage.width, srcH = cgImage.height
        let transposed = (5...8).contains(orientation)
        let outW = transposed ? srcH : srcW
        let outH = transposed ? srcW : srcH
        guard outW >= 1, outH >= 1 else { return nil }

        var originScale: CGFloat = 1.0
        if let dpi = (props?[kCGImagePropertyDPIWidth] as? NSNumber).map({ CGFloat(truncating: $0) }), dpi > 72.5 {
            originScale = snapDisplayScale(dpi / 72.0)
        } else if let companionTIFFData,
                  let tiffSrc = CGImageSourceCreateWithData(companionTIFFData as CFData, nil),
                  let tiffProps = CGImageSourceCopyPropertiesAtIndex(tiffSrc, 0, nil) as? [CFString: Any],
                  (tiffProps[kCGImagePropertyPixelWidth] as? NSNumber)?.intValue == srcW,
                  (tiffProps[kCGImagePropertyPixelHeight] as? NSNumber)?.intValue == srcH,
                  let tiffDPI = (tiffProps[kCGImagePropertyDPIWidth] as? NSNumber).map({ CGFloat(truncating: $0) }),
                  tiffDPI > 72.5 {
            originScale = snapDisplayScale(tiffDPI / 72.0)
        } else if let logical = fallbackLogicalSize, logical.width > 0, CGFloat(outW) / logical.width > 1.02 {
            originScale = snapDisplayScale(CGFloat(outW) / logical.width)
        }

        var extendedP3: CGImage?
        if #available(macOS 15, *), extended(cgImage) {
            guard let linear = linearCanvas(outW, outH) else { return nil }
            orient(linear)
            let bounds = CGRect(x: 0, y: 0, width: srcW, height: srcH)
            linear.draw(cgImage, in: bounds)
            guard let image = linear.makeImage() else { return nil }
            if cgImage.colorSpace?.name != CGColorSpace.extendedDisplayP3 || cgImage.contentHeadroom != 1 {
                guard let mapped = copyToOwnedImg(image) else { return nil }
                return (mapped.img, mapped.colorSpace, originScale)
            }
            // Keep the original white-matted P3 preview for SDR-tagged extended gamut TIFFs.
            if hasHighlights(image) { extendedP3 = image }
        }
        guard let result = OwnedImg(width: outW, height: outH) else { return nil }
        result.hdrCGImage = extendedP3
        memset(result.raw.px, 0xFF, outW * outH * 4)
        let info = CGBitmapInfo.byteOrder32Little.rawValue | CGImageAlphaInfo.premultipliedFirst.rawValue
        func bitmapContext(_ space: CGColorSpace) -> CGContext? {
            CGContext(data: result.raw.px, width: outW, height: outH, bitsPerComponent: 8,
                      bytesPerRow: outW * 4, space: space, bitmapInfo: info)
        }
        let original = cgImage.colorSpace.flatMap { space -> CGContext? in
            guard space.model == .rgb, space.supportsOutput, !CGColorSpaceUsesExtendedRange(space) else { return nil }
            return bitmapContext(space)
        }
        let fallback = cgImage.colorSpace?.isWideGamutRGB == true ? CGColorSpace.displayP3 : CGColorSpace.sRGB
        guard let context = original ?? bitmapContext(CGColorSpace(name: fallback)!),
              let space = context.colorSpace else { return nil }
        context.interpolationQuality = .none
        let isOpaque = [.none, .noneSkipFirst, .noneSkipLast].contains(cgImage.alphaInfo)
        context.setBlendMode(isOpaque ? .copy : .normal)

        orient(context)
        func orient(_ context: CGContext) {
            switch orientation {
            case 2:
                context.translateBy(x: CGFloat(outW), y: 0)
                context.scaleBy(x: -1, y: 1)
            case 3:
                context.translateBy(x: CGFloat(outW), y: CGFloat(outH))
                context.rotate(by: .pi)
            case 4:
                context.translateBy(x: 0, y: CGFloat(outH))
                context.scaleBy(x: 1, y: -1)
            case 5:
                context.translateBy(x: CGFloat(outW), y: CGFloat(outH))
                context.scaleBy(x: -1, y: 1)
                context.rotate(by: -.pi / 2)
            case 6:
                context.translateBy(x: 0, y: CGFloat(outH))
                context.rotate(by: -.pi / 2)
            case 7:
                context.scaleBy(x: -1, y: 1)
                context.rotate(by: .pi / 2)
            case 8:
                context.translateBy(x: CGFloat(outW), y: 0)
                context.rotate(by: .pi / 2)
            default:
                break
            }
        }
        context.draw(cgImage, in: CGRect(x: 0, y: 0, width: srcW, height: srcH))
        if !isOpaque {
            let count = outW * outH
            for i in 0..<count {
                result.raw.px[i] |= 0xFF000000
            }
        }
        return (result, space, originScale)
    }
}
