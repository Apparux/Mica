import AppKit
import MicaCore

extension OvAnno {
    var isFreehand: Bool {
        tool == T_PEN || (tool == T_MARKER && fill == MARKER_SMART) ||
            (tool == T_MOSAIC && fill == MOSAIC_BRUSH)
    }

    var isTextMarker: Bool { tool == T_MARKER && fill == MARKER_TEXT }
    var isSegment: Bool { tool == T_LINE || tool == T_ARROW || (tool == T_MARKER && fill == MARKER_LINE) }
    var isBlur: Bool { tool == T_MOSAIC && fill == MOSAIC_BLUR }
    var hasRadius: Bool { tool == T_RECT || tool == T_HIGHLIGHT || (tool == T_MARKER && fill == MARKER_AREA) }
}

extension RECT {
    func contains(_ p: POINT) -> Bool {
        p.x >= left && p.x < right && p.y >= top && p.y < bottom
    }

    func clamp(_ p: POINT) -> POINT {
        POINT(x: min(max(left, p.x), right - 1), y: min(max(top, p.y), bottom - 1))
    }
}

struct AnnotationHitTester {
    struct Handle {
        let center: POINT
        let code: Int32
        let radius: Int32

        @MainActor var cursor: NSCursor {
            if code == AnnotationHitTester.radiusCode { return .resizeLeftRight }
            if code >= END_A { return .crosshair }
            return AnnotationEdges(rawValue: code).cursor
        }
    }

    static let radiusCode: Int32 = 256
    let scale: CGFloat

    func pixels(_ value: CGFloat) -> Int32 { Int32((value * scale).rounded()) }

    func hit(_ items: [OwnedAnno], at p: POINT, outlinesOnly: Bool = false) -> Int? {
        DrawQueue.sync {
            var hole: Int?
            for index in items.indices.reversed() {
                var a = items[index].raw
                if a.tool == T_TEXT {
                    let box = AnnotationTextRenderer(items[index]).bounds(at: a.pt[0])
                    if rect_inflate(box, pixels(3)).contains(p) { return index }
                    continue
                }
                if a.tool == T_NUMBER {
                    if AnnotationNumberController.hit(items[index], at: p, margin: pixels(3)) != nil { return index }
                    continue
                }
                if outlinesOnly {
                    if a.isFreehand || a.isTextMarker { continue }
                    if a.tool == T_MOSAIC || a.tool == T_LENS || a.tool == T_HIGHLIGHT ||
                        (a.tool == T_MARKER && a.fill == MARKER_AREA) {
                        a.tool = T_RECT
                        a.size = 0
                        a.fill = 0
                    }
                    if (a.tool == T_RECT || a.tool == T_ELLIPSE) && a.fill == SHAPE_SOLID { a.fill = 0 }
                }
                if a.tool == T_SPOT {
                    let box = AnnotationRenderer.box(a)
                    if !rect_inflate(box, pixels(4)).contains(p) { continue }
                    if !rect_inflate(box, -pixels(4)).contains(p) { return index }
                    if hole == nil && !outlinesOnly { hole = index }
                    continue
                }
                if contains(a, p) { return index }
            }
            return hole
        }
    }

    private func contains(_ item: OvAnno, _ p: POINT) -> Bool {
        var a = item
        let margin = pixels(4)
        let rect = AnnotationRenderer.box(a)
        let tolerance = Float(margin) + Float(a.size) * 0.5
        switch a.tool {
        case T_RECT where a.radius == 0 && a.fill != SHAPE_SOLID:
            return rect_inflate(rect, margin).contains(p) && !rect_inflate(rect, -a.size - margin).contains(p)
        case T_ELLIPSE where a.fill == 0:
            let width = rect.right - rect.left, height = rect.bottom - rect.top
            let pad = max(2, a.size + 2 - min(width, height) / 2)
            guard rect_inflate(rect, pad + margin).contains(p) else { return false }
            let rx = max(1, Float(width - a.size) * 0.5)
            let ry = max(1, Float(height - a.size) * 0.5)
            let u = Float(p.x) + 0.5 - Float(rect.left + rect.right) * 0.5
            let v = Float(p.y) + 0.5 - Float(rect.top + rect.bottom) * 0.5
            let f = u*u / (rx*rx) + v*v / (ry*ry) - 1
            let g = 2 * sqrtf(u*u / (rx*rx*rx*rx) + v*v / (ry*ry*ry*ry))
            return g > 1e-6 && abs(f) / g <= tolerance
        case T_RECT, T_HIGHLIGHT, T_ELLIPSE:
            return ov_style_hit(&a, p, margin)
        case T_ARROW:
            return ov_arrow_hit(&a, p, margin)
        case T_MARKER where a.fill == MARKER_AREA || a.fill == MARKER_TEXT:
            return ov_marker_hit(&a, p, margin)
        case T_LENS: return rect_inflate(rect, pixels(2)).contains(p)
        case T_MOSAIC where a.fill != MOSAIC_BRUSH:
            return rect_inflate(rect, pixels(2)).contains(p)
        case T_LINE, T_PEN, T_MARKER, T_MOSAIC:
            for index in (a.npt == 1 ? 0 : 1)..<Int(a.npt) {
                let start = a.pt[max(0, index - 1)], end = a.pt[index]
                if ov_num_line_distance(p, Float(start.x) + 0.5, Float(start.y) + 0.5,
                                       Float(end.x) + 0.5, Float(end.y) + 0.5) <= tolerance { return true }
            }
            return false
        default: return false
        }
    }

    func handles(_ item: OvAnno) -> [Handle] {
        if item.isFreehand || item.isTextMarker || item.tool == T_TEXT || item.tool == T_NUMBER { return [] }
        let half = (pixels(7) | 1) / 2
        if item.tool == T_ARROW {
            var a = item
            var points = [POINT](repeating: POINT(), count: 4)
            var codes = [Int32](repeating: 0, count: 4)
            let count = DrawQueue.sync { ov_arrow_handles(&points, &codes, &a) }
            return (0..<Int(count)).map { Handle(center: points[$0], code: codes[$0], radius: half) }
        }
        if item.isSegment {
            return [Handle(center: item.pt[0], code: END_A, radius: half),
                    Handle(center: item.pt[Int(item.npt) - 1], code: END_B, radius: half)]
        }
        let box = AnnotationRenderer.box(item)
        let midX = (box.left + box.right) / 2, midY = (box.top + box.bottom) / 2
        let edges: [AnnotationEdges] = [[.top, .left], .top, [.top, .right], .left, .right,
                                        [.bottom, .left], .bottom, [.bottom, .right]]
        var result = edges.map { edge in
            let x = edge.contains(.left) ? box.left : (edge.contains(.right) ? box.right : midX)
            let y = edge.contains(.top) ? box.top : (edge.contains(.bottom) ? box.bottom : midY)
            return Handle(center: POINT(x: x, y: y), code: edge.rawValue, radius: half)
        }
        if item.hasRadius {
            let limit = DrawQueue.sync { ov_max_radius(box) }
            if limit >= 4 {
                let dot = max(1, min(pixels(4), limit / 3))
                let pad = min(dot * 3, limit - 1)
                let center = POINT(x: box.right - 1 - pad - min(item.radius, limit), y: box.top + pad)
                result.append(Handle(center: center, code: Self.radiusCode, radius: dot))
            }
        }
        return result
    }

    func handle(_ a: OvAnno, at p: POINT, clip: RECT?) -> Handle? {
        if let clip, !clip.contains(p) { return nil }
        let r = AnnotationRenderer.box(a)
        let width = r.right - r.left - 1, height = r.bottom - r.top - 1
        let extent = a.isSegment ? max(width, height) : min(width, height)
        return handles(a).reversed().first { handle in
            if let clip, !clip.contains(handle.center) { return false }
            let tolerance = handle.code == Self.radiusCode ? handle.radius + pixels(1.5) :
                min(handle.radius + pixels(3), max(1, extent / 6))
            return abs(p.x - handle.center.x) <= tolerance && abs(p.y - handle.center.y) <= tolerance
        }
    }

    func translation(_ delta: POINT, for item: OwnedAnno, in limit: RECT) -> POINT {
        let first = item.raw.pt[0]
        let bounds = item.raw.tool == T_TEXT ? AnnotationTextRenderer(item).bounds(at: first) :
            AnnotationRenderer.pointBounds(item.raw)
        let fitsX = bounds.right - bounds.left <= limit.right - limit.left
        let fitsY = bounds.bottom - bounds.top <= limit.bottom - limit.top
        let lowX = limit.left - (fitsX ? bounds.left : first.x)
        let highX = limit.right - (fitsX ? bounds.right : first.x + 1)
        let lowY = limit.top - (fitsY ? bounds.top : first.y)
        let highY = limit.bottom - (fitsY ? bounds.bottom : first.y + 1)
        return POINT(x: min(max(lowX, delta.x), highX), y: min(max(lowY, delta.y), highY))
    }

    func constrained(from start: POINT, to end: POINT, segment: Bool, in limit: RECT) -> POINT {
        let dx = end.x - start.x, dy = end.y - start.y
        if segment {
            let slope = sqrt(2.0) - 1
            if Double(abs(dx)) < Double(abs(dy)) * slope { return POINT(x: start.x, y: end.y) }
            if Double(abs(dy)) < Double(abs(dx)) * slope { return POINT(x: end.x, y: start.y) }
        }
        let roomX = dx < 0 ? start.x - limit.left : limit.right - 1 - start.x
        let roomY = dy < 0 ? start.y - limit.top : limit.bottom - 1 - start.y
        let side = max(0, min(max(abs(dx), abs(dy)), roomX, roomY))
        return POINT(x: start.x + (dx < 0 ? -side : side), y: start.y + (dy < 0 ? -side : side))
    }

    func drag(_ current: OwnedAnno, from original: OwnedAnno, code: Int32, delta: POINT,
              shift: Bool, in limit: RECT) {
        let a = original.raw
        let box = AnnotationRenderer.box(a)
        func moved(_ p: POINT) -> POINT {
            limit.clamp(POINT(x: p.x + delta.x, y: p.y + delta.y))
        }
        switch code {
        case 0:
            let offset = translation(delta, for: original, in: limit)
            for i in 0..<Int(a.npt) {
                current.raw.pt[i] = POINT(x: a.pt[i].x + offset.x, y: a.pt[i].y + offset.y)
            }
        case Self.radiusCode:
            let maxRadius = ov_max_radius(box)
            current.raw.radius = min(maxRadius, max(0, min(a.radius, maxRadius) - delta.x))
        case CTRL_A, CTRL_B:
            ov_arrow_move_control(&current.raw, &original.raw, code, delta)
            if current.raw.npt == 4 {
                let index = code == CTRL_A ? 1 : 2
                current.raw.pt[index] = limit.clamp(current.raw.pt[index])
            }
        case END_A, END_B:
            if a.tool == T_NUMBER {
                AnnotationNumberController.drag(current, from: original, code: code, delta: delta, shift: shift, in: limit)
                return
            }
            let index = code == END_A ? 0 : Int(a.npt) - 1
            let fixed = a.pt[Int(a.npt) - 1 - index]
            let end = moved(a.pt[index])
            current.raw.pt[index] = shift ? constrained(from: fixed, to: end, segment: true, in: limit) : end
        default:
            let edge = AnnotationEdges(rawValue: code)
            let horizontal = !edge.intersection([.left, .right]).isEmpty
            let vertical = !edge.intersection([.top, .bottom]).isEmpty
            let fixed = POINT(x: edge.contains(.left) ? box.right - 1 : box.left,
                              y: edge.contains(.top) ? box.bottom - 1 : box.top)
            let corner = POINT(x: edge.contains(.left) ? box.left : box.right - 1,
                               y: edge.contains(.top) ? box.top : box.bottom - 1)
            let target = moved(corner)
            var end = POINT(x: horizontal ? target.x : corner.x, y: vertical ? target.y : corner.y)
            if shift {
                if !horizontal { end.x = fixed.x + abs(end.y - fixed.y) }
                if !vertical { end.y = fixed.y + abs(end.x - fixed.x) }
                end = constrained(from: fixed, to: end, segment: false, in: limit)
            }
            let resized = rect_corners(fixed, end)
            current.raw.pt[0] = POINT(x: resized.left, y: resized.top)
            current.raw.pt[1] = POINT(x: resized.right - 1, y: resized.bottom - 1)
            if a.hasRadius { current.raw.radius = min(a.radius, ov_max_radius(resized)) }
        }
    }
}
