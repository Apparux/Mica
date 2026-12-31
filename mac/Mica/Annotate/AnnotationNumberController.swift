import CoreGraphics
import MicaCore

struct AnnotationNumberController {
    private var nextOverride: Int32?

    func next(in items: [OwnedAnno]) -> Int32 {
        if let nextOverride { return nextOverride }
        let highest = items.lazy.filter { $0.raw.tool == T_NUMBER }.map(\.number).max() ?? 0
        return min(999, highest + 1)
    }

    mutating func step(to value: Int32) { nextOverride = value }
    mutating func reset() { nextOverride = nil }
    mutating func placed(_ value: Int32) {
        if nextOverride != nil { nextOverride = min(value + 1, 999) }
    }

    static func box(_ item: OwnedAnno, layout: AnnotationTextRenderer) -> RECT {
        let a = item.raw
        var x: Int32 = 0, y: Int32 = 0
        ov_num_box_pad(a.size, &x, &y)
        var rect = layout.bounds(at: a.pt[1])
        if a.ntext == 0 { rect.right = rect.left + ov_num_font_px(a.size) * 3 }
        return RECT(left: rect.left - x, top: rect.top - y, right: rect.right + x, bottom: rect.bottom + y)
    }

    static func place(_ item: OwnedAnno, drag: POINT?, in limit: RECT, scale: CGFloat, label: AnnotationTextRenderer? = nil) -> Bool {
        DrawQueue.assertIsolated()
        let center = item.raw.pt[0], r = item.raw.size
        if item.raw.npt == 1 && !item.appendPoint(POINT()) { return false }
        item.raw.pt[1] = POINT()
        let empty = box(item, layout: label ?? AnnotationTextRenderer(item))
        let width = max(empty.right - empty.left, Int32(44 * scale) - 2 * empty.left)
        let height = empty.bottom - empty.top
        let x: Int32, y: Int32
        switch drag {
        case let drag?:
            let dx = drag.x - center.x, dy = drag.y - center.y
            let horizontal = abs(dx) >= abs(dy)
            x = drag.x - (horizontal ? (dx < 0 ? width : 0) : width / 2)
            y = drag.y - (horizontal ? height / 2 : (dy < 0 ? height : 0))
        case nil:
            let gap = r + max(24, r * 2)
            let right = center.x + gap, left = center.x - gap - width
            x = right + width > limit.right - 4 && left >= limit.left + 4 ? left : right
            y = center.y - height / 2
        }
        let margin: Int32 = drag == nil ? 4 : 0
        item.raw.pt[1] = POINT(x: max(limit.left + margin, min(x, limit.right - width - margin)) - empty.left,
                               y: max(limit.top + margin, min(y, limit.bottom - height - margin)) - empty.top)
        return true
    }

    private static func connector(_ a: OvAnno, _ box: RECT) -> (x: Float, y: Float, endX: Float, endY: Float)? {
        var x: Float = 0, y: Float = 0, endX: Float = 0, endY: Float = 0
        guard ov_num_connector_endpoints(a.pt[0], a.size, box, &x, &y, &endX, &endY) else { return nil }
        return (x, y, endX, endY)
    }

    static func draw(_ item: OwnedAnno, on target: Surf, editing: Bool, label: AnnotationTextRenderer? = nil,
                     digitInk: UInt32? = nil, background: CGColor? = nil) {
        DrawQueue.assertIsolated()
        let a = item.raw, center = a.pt[0]
        var surf = target
        let layout = a.npt > 1 ? label ?? AnnotationTextRenderer(item) : nil
        let frame = layout.map { box(item, layout: $0) }
        let width = ov_num_line_w(a.size)
        if let frame, let line = connector(a, frame) {
            d_line(&surf, line.x, line.y, line.endX, line.endY, width, a.color, 255)
        }
        d_disc(&surf, Float(center.x) + 0.5, Float(center.y) + 0.5, Float(a.size), a.color, 255)
        AnnotationTextRenderer.drawNumber(item.number, at: center, radius: a.size, color: digitInk ?? ov_num_ink(a.color), on: target)
        guard let layout, let frame else { return }
        AnnotationTextRenderer.composite(frame, on: target) { context in
            let margin = CGFloat(width) / 2
            let radius = CGFloat(ov_num_corner_r(a.size)) - margin
            var rect = DisplayPx(clip: frame).rect
            rect.origin.y = -rect.maxY
            let path = CGPath(roundedRect: rect.insetBy(dx: margin, dy: margin), cornerWidth: radius,
                              cornerHeight: radius, transform: nil)
            context.setLineWidth(CGFloat(width))
            context.setStrokeColor(AnnotationTextRenderer.ink(a.color))
            context.addPath(path)
            if item.numberStyle == NUM_STYLE_CARD || background != nil {
                context.setFillColor(background ?? AnnotationTextRenderer.ink(ov_num_card_bg(layout.color)))
                context.drawPath(using: .fillStroke)
                return
            }
            context.strokePath()
        }
        if !editing { layout.draw(at: a.pt[1], on: target) }
    }

    static func hit(_ item: OwnedAnno, at point: POINT, margin: Int32) -> Int32? {
        let a = item.raw, center = a.pt[0]
        if hypotf(Float(point.x - center.x), Float(point.y - center.y)) <= Float(a.size + margin) {
            return END_A
        }
        guard a.npt > 1 else { return nil }
        let frame = box(item, layout: AnnotationTextRenderer(item))
        if rect_inflate(frame, margin).contains(point) { return END_B }
        if let line = connector(a, frame),
           ov_num_line_distance(point, line.x, line.y, line.endX, line.endY) <= Float(margin) + ov_num_line_w(a.size) / 2 + 1 {
            return 0
        }
        return nil
    }

    static func drag(_ item: OwnedAnno, from original: OwnedAnno, code: Int32, delta: POINT,
                     shift: Bool, in limit: RECT) {
        let a = original.raw
        let index = code == END_A ? 0 : 1
        let origin = a.pt[index]
        var point = POINT(x: origin.x + delta.x, y: origin.y + delta.y)
        guard a.npt > 1 else {
            item.raw.pt[0] = limit.clamp(point)
            return
        }
        let frame = box(original, layout: AnnotationTextRenderer(original))
        if shift {
            let direction: Int32 = index == 0 ? 1 : -1
            let dx = delta.x + direction * (a.pt[0].x - (frame.left + frame.right) / 2)
            let dy = delta.y + direction * (a.pt[0].y - (frame.top + frame.bottom) / 2)
            if abs(dx) < abs(dy) { point.x -= dx }
            if abs(dx) >= abs(dy) { point.y -= dy }
        }
        point = limit.clamp(point)
        if index == 1 {
            if frame.right - frame.left <= limit.right - limit.left {
                point.x = min(max(point.x, origin.x + limit.left - frame.left), origin.x + limit.right - frame.right)
            }
            if frame.bottom - frame.top <= limit.bottom - limit.top {
                point.y = min(max(point.y, origin.y + limit.top - frame.top), origin.y + limit.bottom - frame.bottom)
            }
        }
        item.raw.pt[index] = point
    }
}
