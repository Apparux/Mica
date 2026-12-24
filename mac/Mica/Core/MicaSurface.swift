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

    static func writePNG(_ image: CGImage, to url: URL) throws {
        guard let destination = CGImageDestinationCreateWithURL(url as CFURL, UTType.png.identifier as CFString, 1, nil)
        else { throw CocoaError(.fileWriteUnknown, userInfo: [NSURLErrorKey: url]) }
        CGImageDestinationAddImage(destination, image, nil)
        guard CGImageDestinationFinalize(destination) else {
            throw CocoaError(.fileWriteUnknown, userInfo: [NSURLErrorKey: url])
        }
    }
}
