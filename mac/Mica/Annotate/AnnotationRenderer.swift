import AppKit
import MicaCore

struct AnnotationRenderer {
    let scale: CGFloat

    static func copy(_ rect: RECT, from source: Surf, to destination: Surf) {
        var source = source, destination = destination
        let bytes = Int(rect.right - rect.left) * 4
        for y in rect.top..<rect.bottom {
            memcpy(surf_at(&destination, rect.left, y), surf_at(&source, rect.left, y), bytes)
        }
    }

    static func box(_ a: OvAnno) -> RECT {
        rect_corners(a.pt[0], a.pt[Int(a.npt) - 1])
    }

    static func bounds(_ a: OvAnno, from start: Int = 0) -> RECT {
        var r = rect_corners(a.pt[start], a.pt[start])
        for index in (start + 1)..<Int(a.npt) {
            r = rect_union(r, rect_corners(a.pt[index], a.pt[index]))
        }
        switch a.tool {
        case T_ARROW: return rect_inflate(r, 4 * a.size + 52)
        case T_ELLIPSE: return rect_inflate(r, a.size + 2)
        case T_PEN, T_MARKER, T_LINE, T_MOSAIC: return rect_inflate(r, a.size / 2 + 3)
        default: return r
        }
    }

    func replay(_ annotations: [OwnedAnno], on canvas: Surf, includeSpots: Bool = true) {
        DrawQueue.assertIsolated()
        let top = annotations.lastIndex { $0.raw.tool == T_SPOT }
        for (index, item) in annotations.enumerated() {
            if item.raw.tool == T_SPOT {
                if includeSpots && index == top {
                    let holes = annotations.filter { $0.raw.tool == T_SPOT }.map { Self.box($0.raw) }
                    spot(holes, on: canvas)
                }
                continue
            }
            draw(item.raw, on: canvas, source: canvas)
        }
    }

    func spot(_ holes: [RECT], on dst: Surf) {
        DrawQueue.assertIsolated()
        var dst = dst
        d_spot(&dst, holes, Int32(holes.count))
        // d_dim_row writes BGRX with X = 0. Core Animation consumes opaque BGRA.
        for y in dst.clip.top..<dst.clip.bottom {
            let row = surf_at(&dst, dst.clip.left, y)!
            for x in 0..<Int(dst.clip.right - dst.clip.left) { row[x] |= 0xff000000 }
        }
    }

    func draw(_ a: OvAnno, on dst: Surf, source: Surf) {
        DrawQueue.assertIsolated()
        var a = a, dst = dst, source = source
        let first = a.pt[0]
        let last = a.pt[Int(a.npt) - 1]
        let r = rect_corners(first, last)
        let width = Float(a.size)
        switch a.tool {
        case T_RECT where a.radius > 0, T_HIGHLIGHT:
            ov_style_region(&a, &dst)
        case T_RECT where a.fill == SHAPE_GRADIENT, T_ELLIPSE where a.fill == SHAPE_GRADIENT:
            ov_style_gradient(&a, &dst)
        case T_RECT where a.fill == SHAPE_SOLID:
            d_fill(&dst, r, a.color)
        case T_RECT:
            d_frame(&dst, r, a.size, a.color)
        case T_ELLIPSE where a.fill == SHAPE_SOLID:
            ov_style_ellipse(&a, &dst)
        case T_ELLIPSE:
            let rx = Float(r.right - r.left) * 0.5 - width * 0.5
            let ry = Float(r.bottom - r.top) * 0.5 - width * 0.5
            d_ellipse(&dst, Float(r.left + r.right) * 0.5, Float(r.top + r.bottom) * 0.5,
                      rx, ry, width, a.color, 255)
        case T_LINE where a.stroke & STROKE_GRADIENT == 0:
            d_line(&dst, Float(first.x) + 0.5, Float(first.y) + 0.5, Float(last.x) + 0.5,
                   Float(last.y) + 0.5, width, a.color, 255)
        case T_LINE, T_ARROW:
            ov_stroke_draw(&a, &dst)
        case T_MARKER where a.fill == MARKER_AREA:
            ov_marker_render(&a, &dst)
        case T_PEN, T_MARKER:
            let marker = a.tool == T_MARKER
            withUnsafeTemporaryAllocation(of: Float.self, capacity: Int(a.npt) * 2) { xy in
                for index in 0..<Int(a.npt) {
                    xy[index * 2] = Float(a.pt[index].x) + 0.5
                    xy[index * 2 + 1] = Float(a.pt[index].y) + 0.5
                }
                d_polyline(&dst, xy.baseAddress, a.npt, width, a.color, marker ? 230 : 255, marker)
            }
        case T_MOSAIC where a.fill == MOSAIC_BLUR:
            d_gaussian_blur(&dst, &source, r, a.size)
        case T_MOSAIC where a.fill == MOSAIC_BRUSH:
            d_mosaic_brush(&dst, &source, a.pt, a.npt, a.size)
        case T_MOSAIC:
            d_mosaic(&dst, &source, r, a.size)
        case T_LENS:
            d_lens(&dst, &source, r, a.size)
            d_frame(&dst, r, max(1, Int32(lroundf(1.5 * Float(scale)))), a.color)
        default: preconditionFailure("Unexpected annotation tool")
        }
    }

    @MainActor func icon(_ id: Int, head: Int32? = nil) -> NSImage {
        let size = Int(20 * scale)
        let pixels = OwnedImg(width: size, height: size)!
        DrawQueue.sync {
            pixels.withSurf { surface in
                if let head {
                    let box = surface.clip
                    ov_arrow_icon_draw(&surface, box, head, 0xffffff, Float(scale))
                    return
                }
                d_icon(&surface, Int32(id), 0, 0, Float(size), 0xffffff)
            }
        }
        for index in 0..<(size * size) {
            pixels.raw.px[index] <<= 24
        }
        let template = MicaSurface.makeCGImage(from: pixels, colorSpace: CGColorSpaceCreateDeviceRGB(),
                                                alphaInfo: .premultipliedFirst)!
        let image = NSImage(cgImage: template, size: CGSize(width: 20, height: 20))
        image.isTemplate = true
        return image
    }
}
