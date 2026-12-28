import AppKit
import IOSurface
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

    static func pointBounds(_ a: OvAnno, from start: Int = 0) -> RECT {
        var r = rect_corners(a.pt[start], a.pt[start])
        for index in (start + 1)..<Int(a.npt) {
            r = rect_union(r, rect_corners(a.pt[index], a.pt[index]))
        }
        return r
    }

    static func bounds(_ item: OwnedAnno, from start: Int = 0) -> RECT {
        let a = item.raw
        if a.tool == T_TEXT {
            return rect_inflate(AnnotationTextRenderer(item).bounds(at: a.pt[0]), (a.size + 2) / 3)
        }
        if a.tool == T_NUMBER {
            let circle = rect_inflate(rect_corners(a.pt[0], a.pt[0]), a.size + 2)
            guard a.npt > 1 else { return circle }
            return DrawQueue.sync {
                let frame = AnnotationNumberController.box(item, layout: AnnotationTextRenderer(item))
                return rect_union(circle, rect_inflate(frame, a.size / 2 + 3))
            }
        }
        if a.tool == T_MARKER && (a.fill == MARKER_AREA || a.fill == MARKER_TEXT) {
            return DrawQueue.sync {
                var marker = a, bounds = RECT()
                ov_marker_bounds(&bounds, &marker)
                return bounds
            }
        }
        let r = pointBounds(a, from: start)
        switch a.tool {
        case T_ARROW: return rect_inflate(r, 4 * a.size + 52)
        case T_ELLIPSE: return rect_inflate(r, a.size + 2)
        case T_PEN, T_MARKER, T_LINE, T_MOSAIC: return rect_inflate(r, a.size / 2 + 3)
        default: return r
        }
    }

    static func editRegion(_ dirty: RECT, index: Int, in items: [OwnedAnno], canvas: RECT) -> RECT {
        // Rebuild from the frozen frame when a sampler needs pixels outside the dirty band.
        let blur = items[index].raw.isBlur
        for (layer, item) in items.enumerated() {
            let a = item.raw
            guard a.tool == T_LENS || a.tool == T_MOSAIC else { continue }
            if layer > index && (a.isBlur || blur || a.tool == T_LENS) { return canvas }
            var overlap = rect_isect(bounds(item), dirty)
            if !rect_empty(&overlap) { return canvas }
        }
        return rect_isect(dirty, canvas)
    }

    func replay(_ annotations: [OwnedAnno], on canvas: Surf, includeSpots: Bool = true, hiding: Int? = nil) {
        DrawQueue.assertIsolated()
        let top = annotations.lastIndex { $0.raw.tool == T_SPOT }
        for (index, item) in annotations.enumerated() {
            if index == hiding { continue }
            if item.raw.tool == T_SPOT {
                if includeSpots && index == top {
                    let holes = annotations.filter { $0.raw.tool == T_SPOT }.map { Self.box($0.raw) }
                    spot(holes, on: canvas)
                }
                continue
            }
            draw(item, on: canvas, source: canvas)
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

    func draw(_ item: OwnedAnno, on dst: Surf, source: Surf) {
        DrawQueue.assertIsolated()
        var a = item.raw, dst = dst, source = source
        let first = a.pt[0]
        let last = a.pt[Int(a.npt) - 1]
        let r = rect_corners(first, last)
        let width = Float(a.size)
        switch a.tool {
        case T_TEXT:
            AnnotationTextRenderer(item).draw(at: first, on: dst)
        case T_NUMBER:
            AnnotationNumberController.draw(item, on: dst, editing: false)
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
        case T_MARKER where a.fill == MARKER_AREA || a.fill == MARKER_TEXT:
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

@MainActor final class AnnotationPreview {
    let layer: CALayer
    private let outline = CAShapeLayer()
    private let dots = CAShapeLayer()
    private(set) var anchor = CGPoint.zero

    init(layer: CALayer, scale: CGFloat, clipped: Bool) {
        self.layer = layer
        layer.masksToBounds = clipped
        layer.contentsScale = scale
        layer.isOpaque = true
        layer.magnificationFilter = .nearest
        outline.lineDashPattern = [4, 3]
        outline.lineWidth = 1
        dots.lineWidth = 1.5
        dots.fillColor = NSColor.white.cgColor
        for shape in [outline, dots] {
            shape.contentsScale = scale
            shape.strokeColor = NSColor.controlAccentColor.cgColor
            layer.addSublayer(shape)
        }
    }

    func position(_ selection: CGRect, pixels: RECT) {
        let scale = layer.contentsScale
        anchor = CGPoint(x: selection.minX - CGFloat(pixels.left) / scale,
                         y: selection.minY - CGFloat(pixels.top) / scale)
    }

    func display(_ surface: IOSurface, canvas: RECT, visible: RECT) {
        let scale = layer.contentsScale
        let area = DisplayPx(clip: visible).rect
        layer.frame = CGRect(x: anchor.x + area.minX / scale, y: anchor.y + area.minY / scale,
                             width: area.width / scale, height: area.height / scale)
        let width = CGFloat(canvas.right - canvas.left), height = CGFloat(canvas.bottom - canvas.top)
        outline.frame = layer.bounds
        dots.frame = layer.bounds
        layer.contentsRect = CGRect(x: (area.minX - CGFloat(canvas.left)) / width,
                                    y: (area.minY - CGFloat(canvas.top)) / height,
                                    width: area.width / width, height: area.height / height)
        layer.contents = nil
        layer.contents = surface
    }

    func decorate(_ selected: OwnedAnno?, quick: RECT?, visible: RECT, tester: AnnotationHitTester) {
        let scale = tester.scale
        func point(_ p: POINT) -> CGPoint {
            CGPoint(x: CGFloat(p.x - visible.left) / scale, y: CGFloat(p.y - visible.top) / scale)
        }
        func box(_ r: RECT) -> CGRect {
            CGRect(origin: point(POINT(x: r.left, y: r.top)),
                   size: CGSize(width: CGFloat(r.right - r.left) / scale, height: CGFloat(r.bottom - r.top) / scale))
        }
        dots.path = nil
        outline.fillColor = nil
        if let quick {
            outline.fillColor = NSColor.controlAccentColor.withAlphaComponent(0.16).cgColor
            outline.path = CGPath(rect: box(quick), transform: nil)
            return
        }
        guard let selected else {
            outline.path = nil
            return
        }
        let a = selected.raw
        let path = CGMutablePath()
        let handles = tester.handles(a)
        if a.tool == T_ARROW {
            for index in 0...1 {
                path.move(to: point(handles[index].center))
                path.addLine(to: point(handles[index + 2].center))
            }
        }
        switch a.tool {
        case T_TEXT:
            path.addRect(box(AnnotationTextRenderer(selected).bounds(at: a.pt[0])).insetBy(dx: -2, dy: -2))
        case T_NUMBER:
            path.addEllipse(in: box(rect_inflate(rect_corners(a.pt[0], a.pt[0]), a.size + tester.pixels(3))))
            if a.npt > 1 {
                let frame = DrawQueue.sync { AnnotationNumberController.box(selected, layout: AnnotationTextRenderer(selected)) }
                path.addRect(box(frame).insetBy(dx: -2, dy: -2))
            }
        default:
            if !a.isSegment {
                path.addRect(box(a.isFreehand || a.isTextMarker ? AnnotationRenderer.bounds(selected) : AnnotationRenderer.box(a)))
            }
        }
        outline.path = path
        let circles = CGMutablePath()
        for handle in handles where !layer.masksToBounds || visible.contains(handle.center) {
            let center = point(handle.center)
            let radius = (CGFloat(handle.radius) + 0.5) / scale
            let frame = CGRect(x: center.x - radius, y: center.y - radius, width: 2 * radius, height: 2 * radius)
            if handle.code == CTRL_A || handle.code == CTRL_B {
                circles.addRect(frame)
                continue
            }
            circles.addEllipse(in: frame)
        }
        dots.path = circles
    }
}
