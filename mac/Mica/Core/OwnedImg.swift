import CoreGraphics
import MicaCore

final class OwnedImg {
    private(set) var raw = Img()
    var hdrCGImage: CGImage?

    init?(width: Int, height: Int) {
        guard let w = Int32(exactly: width), let h = Int32(exactly: height),
              img_create(&raw, w, h) else { return nil }
    }

    deinit { img_destroy(&raw) }

    func copy() -> OwnedImg? {
        let w = Int(raw.w), h = Int(raw.h)
        guard let image = OwnedImg(width: w, height: h) else { return nil }
        return withExtendedLifetime(self) {
            memcpy(image.raw.px, raw.px, w * h * 4)
            return image
        }
    }

    func withSurf<R>(ox: Int32 = 0, oy: Int32 = 0, _ body: (inout Surf) throws -> R) rethrows -> R {
        DrawQueue.assertIsolated()
        // surf_img sets the pixel stride and half-open clip in world coordinates.
        var surf = surf_img(&raw, ox, oy)
        return try withExtendedLifetime(self) { try body(&surf) }
    }
}
