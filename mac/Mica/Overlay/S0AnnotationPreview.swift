import AppKit
import CoreVideo
import MicaCore

enum S0AnnotationPreview {
    private static let width = 800, height = 500
    private static var window: NSWindow?

    private static func tile(_ x: Int, _ y: Int) -> UInt32 {
        (x / 40 + y / 40).isMultiple(of: 2) ? 0xFF20232A : 0xFF282C34
    }

    private static func background() -> OwnedImg? {
        var buffer: CVPixelBuffer?
        let attributes = [kCVPixelBufferBytesPerRowAlignmentKey: 256] as CFDictionary
        guard CVPixelBufferCreate(nil, width, height, kCVPixelFormatType_32BGRA, attributes, &buffer) == kCVReturnSuccess,
              let buffer, CVPixelBufferLockBaseAddress(buffer, []) == kCVReturnSuccess else { return nil }
        do {
            defer { CVPixelBufferUnlockBaseAddress(buffer, []) }
            let pitch = CVPixelBufferGetBytesPerRow(buffer)
            guard pitch > width * 4, let base = CVPixelBufferGetBaseAddress(buffer) else { return nil }
            for y in 0..<height {
                let row = (base + y * pitch).assumingMemoryBound(to: UInt32.self)
                for x in 0..<width { row[x] = tile(x, y) }
                row[width] = 0xFFFF00FF
            }
        }
        guard let image = MicaSurface.copyFromBGRA(pixelBuffer: buffer) else { return nil }
        for y in 0..<height {
            guard image.raw.px[y * width] == tile(0, y),
                  image.raw.px[(y + 1) * width - 1] == tile(width - 1, y) else { return nil }
        }
        return image
    }

    private static func render() throws -> CGImage {
        guard let original = background(), let image = original.copy(),
              let corners = MicaBuffer<POINT>(count: 2), let ends = MicaBuffer<POINT>(count: 2)
        else { throw CocoaError(.coderInvalidValue) }

        let box = MicaSurface.pixelRect(CGRect(x: 56, y: 48, width: 288, height: 154), scale: 2)
        corners[0] = POINT(x: box.left, y: box.top)
        corners[1] = POINT(x: box.right - 1, y: box.bottom - 1)
        ends[0] = POINT(x: corners[0].x + 96, y: corners[1].y - 56)
        ends[1] = POINT(x: corners[1].x - 96, y: corners[0].y + 56)

        DrawQueue.sync {
            defer { DrawQueue.releaseScratch() }
            image.withSurf { surf in
                var rect = OvAnno()
                rect.tool = T_RECT
                rect.fill = SHAPE_GRADIENT
                rect.radius = 12
                rect.size = 4
                rect.pt = corners.baseAddress
                rect.npt = 2
                rect.cap = 2
                withExtendedLifetime(corners) { ov_style_region(&rect, &surf) }

                var arrow = OvAnno()
                arrow.tool = T_ARROW
                arrow.stroke = ARROW_HEAD_TAPERED << STROKE_HEAD_SHIFT
                arrow.color = 0xFF4D4F
                arrow.size = 6
                arrow.pt = ends.baseAddress
                arrow.npt = 2
                arrow.cap = 2
                withExtendedLifetime(ends) { ov_stroke_draw(&arrow, &surf) }
                d_icon(&surf, Int32(IC_ARROW), 32, 32, 36, 0xFFFFFF)
            }
        }
        guard let result = MicaSurface.makeCGImage(from: image) else { throw CocoaError(.coderInvalidValue) }
        return result
    }

    static func exportPNG(to path: String) throws {
        try MicaSurface.writePNG(render(), to: URL(fileURLWithPath: path))
    }

    @MainActor static func showWindow() throws {
        if window == nil {
            let image = try render()
            let panel = NSWindow(contentRect: NSRect(x: 0, y: 0, width: 400, height: 250),
                                 styleMask: [.titled, .closable], backing: .buffered, defer: false)
            panel.isReleasedWhenClosed = false
            panel.title = "Mica"
            panel.center()
            let view = NSView(frame: panel.contentLayoutRect)
            panel.contentView = view
            view.wantsLayer = true
            view.layer?.contentsScale = panel.backingScaleFactor
            view.layer?.contents = image
            window = panel
        }
        NSApp.activate()
        window?.makeKeyAndOrderFront(nil)
    }
}
