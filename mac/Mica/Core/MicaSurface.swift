import AppKit
import CoreVideo
import Foundation
import ImageIO
import MicaCore
import UniformTypeIdentifiers

enum MicaSurface {
    // Local top-left points to a half-open pixel clip.
    static func pixelRect(_ rect: CGRect, scale: CGFloat) -> RECT {
        RECT(left: Int32(floor(rect.minX * scale)), top: Int32(floor(rect.minY * scale)),
             right: Int32(ceil(rect.maxX * scale)), bottom: Int32(ceil(rect.maxY * scale)))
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

    static func makeCGImage(from image: OwnedImg) -> CGImage? {
        let w = Int(image.raw.w), h = Int(image.raw.h)
        let data = withExtendedLifetime(image) {
            Data(bytes: image.raw.px, count: w * h * 4)
        }
        guard let provider = CGDataProvider(data: data as CFData) else { return nil }
        let format: CGBitmapInfo = [.byteOrder32Little, CGBitmapInfo(rawValue: CGImageAlphaInfo.noneSkipFirst.rawValue)]
        return CGImage(width: w, height: h, bitsPerComponent: 8, bitsPerPixel: 32, bytesPerRow: w * 4,
                       space: CGColorSpace(name: CGColorSpace.sRGB)!, bitmapInfo: format, provider: provider,
                       decode: nil, shouldInterpolate: false, intent: .defaultIntent)
    }

    static func cropSelection(_ quartzSel: CGRect, from snapshots: [DisplaySnapshot])
        -> (image: CGImage, pointSize: CGSize)? {
        let screens = snapshots.filter { !$0.quartzFrame.intersection(quartzSel).isEmpty }
        guard let first = screens.first else { return nil }
        if first.quartzFrame.contains(quartzSel) {
            let pixels = first.pixels(quartzSel).rect
            guard let image = first.cgImage.cropping(to: pixels) else { return nil }
            return (image, CGSize(width: pixels.width / first.scale, height: pixels.height / first.scale))
        }

        let scale = DisplayGeometry.scale(for: quartzSel, in: screens)
        let wide = screens.contains { $0.cgImage.colorSpace?.name != CGColorSpace.sRGB }
        let space = CGColorSpace(name: wide ? CGColorSpace.displayP3 : CGColorSpace.sRGB)!
        let width = Int((quartzSel.width * scale).rounded())
        let height = Int((quartzSel.height * scale).rounded())
        guard let context = CGContext(data: nil, width: width, height: height, bitsPerComponent: 8,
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
            context.draw(image, in: CGRect(x: x, y: y, width: clip.width * factor, height: clip.height * factor))
        }
        guard let image = context.makeImage() else { return nil }
        return (image, quartzSel.size)
    }

    enum ImageFormat {
        case png
        case jpeg(quality: Double)
    }

    private static func encoded(_ image: CGImage, format: ImageFormat) throws -> Data {
        let type: UTType
        let properties: CFDictionary?
        switch format {
        case .png:
            type = .png
            properties = nil
        case .jpeg(let quality):
            type = .jpeg
            properties = [kCGImageDestinationLossyCompressionQuality: quality] as CFDictionary
        }
        let data = NSMutableData()
        guard let destination = CGImageDestinationCreateWithData(data, type.identifier as CFString, 1, nil)
        else { throw CocoaError(.fileWriteUnknown) }
        CGImageDestinationAddImage(destination, image, properties)
        guard CGImageDestinationFinalize(destination) else { throw CocoaError(.fileWriteUnknown) }
        return data as Data
    }

    static func writeImage(_ image: CGImage, format: ImageFormat, to url: URL) throws {
        try encoded(image, format: format).write(to: url, options: .atomic)
    }

    @MainActor static func copyToPasteboard(_ image: CGImage, pointSize: CGSize) throws {
        let item = NSPasteboardItem()
        guard let tiff = NSImage(cgImage: image, size: pointSize).tiffRepresentation,
              item.setData(try encoded(image, format: .png), forType: .png),
              item.setData(tiff, forType: .tiff) else { throw CocoaError(.fileWriteUnknown) }
        let pasteboard = NSPasteboard.general
        pasteboard.clearContents()
        guard pasteboard.writeObjects([item]) else { throw CocoaError(.fileWriteUnknown) }
    }
}
