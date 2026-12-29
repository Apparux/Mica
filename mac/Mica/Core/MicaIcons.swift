import AppKit
import MicaCore

@MainActor enum MicaIcons {
    static func template(_ id: Int, scale: CGFloat) -> NSImage {
        let side = Int((20 * scale).rounded())
        let pixels = OwnedImg(width: side, height: side)!
        DrawQueue.sync {
            pixels.withSurf { surface in
                d_icon(&surface, Int32(id), 0, 0, Float(side), 0xffffff)
            }
        }
        for index in 0..<(side * side) { pixels.raw.px[index] <<= 24 }
        let image = MicaSurface.makeCGImage(from: pixels, colorSpace: CGColorSpaceCreateDeviceRGB(),
                                             alphaInfo: .premultipliedFirst)!
        let icon = NSImage(cgImage: image, size: CGSize(width: 20, height: 20))
        icon.isTemplate = true
        return icon
    }
}
