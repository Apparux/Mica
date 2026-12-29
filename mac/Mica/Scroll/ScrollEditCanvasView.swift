import AppKit
import CoreText
import MicaCore

enum ScrollEditTool: Int, CaseIterable {
    case rectangle, ellipse, line, arrow, pen, marker, mosaic, text, number, mosaicBrush

    var freehand: Bool { self == .pen || self == .marker || self == .mosaicBrush }
}

private struct ScrollMark {
    let tool: ScrollEditTool
    let size: Int
    let color: UInt32
    let a: POINT
    var b: POINT
    var points = [POINT]()
    var text = ""

    var fontSize: CGFloat { [16, 24, 36][size] }

    mutating func extend(to point: POINT, shift: Bool, within bounds: CGRect) {
        if tool.freehand {
            if points.last?.x != point.x || points.last?.y != point.y { points.append(point) }
            return
        }
        b = point
        guard shift else { return }
        let dx = b.x - a.x, dy = b.y - a.y
        if tool == .line || tool == .arrow {
            if abs(dx) * 2 < abs(dy) { b.x = a.x; return }
            if abs(dy) * 2 < abs(dx) { b.y = a.y; return }
        }
        let side = max(abs(dx), abs(dy))
        b.x = max(Int32(bounds.minX), min(Int32(bounds.maxX) - 1, a.x + (dx < 0 ? -side : side)))
        b.y = max(Int32(bounds.minY), min(Int32(bounds.maxY) - 1, a.y + (dy < 0 ? -side : side)))
    }

    func draw(on target: inout Surf, original: inout Surf) {
        let stroke: Int32 = [2, 4, 8][size]
        let block: Int32 = [6, 10, 16][size]
        let rect = rect_corners(a, b)
        let x = Float(a.x) + 0.5, y = Float(a.y) + 0.5
        let endX = Float(b.x) + 0.5, endY = Float(b.y) + 0.5
        switch tool {
        case .rectangle:
            d_frame(&target, rect, stroke, color)
        case .ellipse:
            let rx = Float(rect.right - rect.left - stroke) / 2
            let ry = Float(rect.bottom - rect.top - stroke) / 2
            guard rx > 0, ry > 0 else {
                d_frame(&target, rect, stroke, color)
                return
            }
            d_ellipse(&target, (x + endX) / 2, (y + endY) / 2, rx, ry, Float(stroke), color, 255)
        case .line:
            d_line(&target, x, y, endX, endY, Float(stroke), color, 255)
        case .arrow:
            d_arrow(&target, x, y, endX, endY, Float(stroke), color)
        case .pen, .marker:
            let marker = tool == .marker
            let width: Float = marker ? [10, 16, 26][size] : Float(stroke)
            let alpha: Int32 = marker ? 110 : 255
            if points.count == 1 {
                d_disc(&target, x, y, width / 2, color, alpha)
                return
            }
            var xy = [Float]()
            xy.reserveCapacity(points.count * 2)
            for point in points {
                xy.append(Float(point.x) + 0.5)
                xy.append(Float(point.y) + 0.5)
            }
            d_polyline(&target, xy, Int32(points.count), width, color, alpha, marker)
        case .mosaic:
            d_mosaic(&target, &original, rect, block)
        case .mosaicBrush:
            d_mosaic_brush(&target, &original, points, Int32(points.count), 2 * block)
        case .number:
            let radius: Int32 = [10, 13, 18][size]
            d_disc(&target, x, y, Float(radius), color, 255)
            drawText(on: target, radius: CGFloat(radius))
        case .text:
            drawText(on: target, radius: 0)
        }
    }

    private func drawText(on target: Surf, radius: CGFloat) {
        let numbered = radius > 0
        let size = numbered ? floor(radius * 1.3) : fontSize
        let font = CTFontCreateUIFontForLanguage(numbered ? .emphasizedSystem : .system, size, nil)!
        let ascent = ceil(CTFontGetAscent(font))
        let step = ascent + ceil(CTFontGetDescent(font)) + ceil(CTFontGetLeading(font))
        let lines = text.split(omittingEmptySubsequences: false, whereSeparator: \.isNewline)
        let top = CGFloat(a.y) - radius
        let height = numbered ? radius * 2 + 1 : CGFloat(lines.count) * step
        guard top <= CGFloat(target.clip.bottom), top + height >= CGFloat(target.clip.top) else { return }
        let format = CGBitmapInfo.byteOrder32Little.rawValue | CGImageAlphaInfo.noneSkipFirst.rawValue
        guard let context = CGContext(data: target.px, width: Int(target.stride), height: Int(target.clip.bottom - target.oy),
                                      bitsPerComponent: 8, bytesPerRow: Int(target.stride) * 4,
                                      space: CGColorSpaceCreateDeviceRGB(), bitmapInfo: format) else { return }
        context.translateBy(x: -CGFloat(target.ox), y: CGFloat(target.clip.bottom))
        context.setShouldSmoothFonts(false)
        context.setShouldSubpixelQuantizeFonts(false)
        let rgb = [16, 8, 0].map { CGFloat(color >> $0 & 255) / 255 }
        let brightness = rgb[0] * 0.299 + rgb[1] * 0.587 + rgb[2] * 0.114
        context.setFillColor(red: rgb[0], green: rgb[1], blue: rgb[2], alpha: 1)
        if numbered { context.setFillColor(gray: brightness > 150 / 255 ? 0 : 1, alpha: 1) }
        for (row, content) in lines.enumerated() {
            let attributed = NSAttributedString(string: String(content), attributes: [
                .font: font, NSAttributedString.Key(kCTForegroundColorFromContextAttributeName as String): true
            ])
            let line = CTLineCreateWithAttributedString(attributed)
            context.textPosition = CGPoint(x: CGFloat(a.x), y: -CGFloat(a.y) - ascent - CGFloat(row) * step)
            if numbered {
                let ink = CTLineGetBoundsWithOptions(line, .useGlyphPathBounds)
                let fit = min(1, radius * 1.64 / ink.width)
                context.translateBy(x: CGFloat(a.x) + 0.5, y: -CGFloat(a.y) - 0.5)
                context.scaleBy(x: fit, y: fit)
                context.textPosition = CGPoint(x: -ink.midX, y: -ink.midY)
            }
            CTLineDraw(line, context)
        }
    }
}

private final class ScrollEditTextView: NSTextView {
    var finish: ((Bool) -> Void)?

    override func performKeyEquivalent(with event: NSEvent) -> Bool {
        if event.modifierFlags.contains(.command), event.keyCode == 36 || event.keyCode == 76 {
            if !hasMarkedText() { finish?(true) }
            return true
        }
        return super.performKeyEquivalent(with: event)
    }

    override func cancelOperation(_ sender: Any?) {
        if !hasMarkedText() { finish?(false) }
    }
}

final class ScrollEditCanvasView: NSView {
    private enum Edit {
        case draw(ScrollMark)
        case crop(before: CGRect, after: CGRect)
    }

    private var original: MmapImageBuffer?
    private let space: CGColorSpace
    private let scale: CGFloat
    private var history = [Edit]()
    private var index = 0
    private var live: ScrollMark?
    private var input: ScrollEditTextView?
    private var cropDrag: (edges: AnnotationEdges, start: CGPoint, rect: CGRect)?
    private var pan: (start: CGPoint, offset: CGPoint)?
    private var spaceDown = false
    private(set) var tool = ScrollEditTool.rectangle
    private(set) var crop: CGRect
    private(set) var draft: CGRect?
    private(set) var zoom: CGFloat = 1
    private(set) var offset = CGPoint.zero
    var color = AnnotationConfig.defaultCommonPalette[0]
    var sizeIndex = 1
    var onUpdate: (() -> Void)?
    var onAction: ((ScrollAction) -> Void)?
    var canUndo: Bool { index > 0 }
    var canRedo: Bool { index < history.count }
    var isEditingText: Bool { input != nil }
    var hasChanges: Bool { canUndo || draft != nil && draft != crop || input?.string.isEmpty == false }
    override var acceptsFirstResponder: Bool { true }
    override var isFlipped: Bool { true }
    override var isOpaque: Bool { true }

    init(picture: MmapImageBuffer, request: ScrollCaptureRequest) {
        original = picture
        scale = request.scale
        space = request.colorSpace
        crop = CGRect(x: 0, y: 0, width: picture.width, height: picture.height)
        super.init(frame: .zero)
    }

    required init?(coder: NSCoder) { nil }

    func release() {
        input?.removeFromSuperview()
        input = nil
        live = nil
        history.removeAll()
        index = 0
        original = nil
        onAction = nil
        onUpdate = nil
    }

    private var factor: CGFloat { zoom / scale }
    private var imageOrigin: CGPoint {
        CGPoint(x: max(0, (bounds.width - crop.width * factor) / 2) - offset.x - crop.minX * factor,
                y: max(0, (bounds.height - crop.height * factor) / 2) - offset.y - crop.minY * factor)
    }

    func viewRect(_ area: CGRect) -> CGRect {
        let origin = imageOrigin
        return CGRect(x: origin.x + area.minX * factor, y: origin.y + area.minY * factor,
                      width: area.width * factor, height: area.height * factor)
    }

    private func position(_ point: CGPoint) -> CGPoint {
        let origin = imageOrigin
        return CGPoint(x: (point.x - origin.x) / factor, y: (point.y - origin.y) / factor)
    }

    var viewport: CGRect {
        CGRect(origin: position(.zero), size: CGSize(width: bounds.width / factor, height: bounds.height / factor))
            .integral.intersection(crop)
    }

    // Keep the source surface in original pixel coordinates even when only a sliver is on screen.
    func render(_ area: CGRect) -> MmapImageBuffer? {
        guard let original, !area.isEmpty,
              let buffer = MmapImageBuffer(width: Int(area.width), height: Int(area.height)) else { return nil }
        let clip = MicaSurface.pixelRect(area, scale: 1)
        DrawQueue.sync {
            var source = Surf(px: original.pixels, stride: Int32(original.width), ox: 0, oy: 0,
                              clip: RECT(left: 0, top: 0, right: Int32(original.width), bottom: Int32(original.height)))
            var target = Surf(px: buffer.pixels, stride: Int32(buffer.width), ox: clip.left, oy: clip.top, clip: clip)
            for y in 0..<buffer.height {
                memcpy(buffer.pixels + y * buffer.width, surf_at(&source, clip.left, clip.top + Int32(y)), buffer.width * 4)
            }
            for case let .draw(mark) in history.prefix(index) { mark.draw(on: &target, original: &source) }
            if let live, input == nil { live.draw(on: &target, original: &source) }
        }
        return buffer
    }

    override func draw(_ dirtyRect: NSRect) {
        NSColor.underPageBackgroundColor.setFill()
        dirtyRect.fill()
        let visible = viewport
        guard let image = render(visible)?.image(space: space) else { return }
        let context = NSGraphicsContext.current!.cgContext
        let frame = viewRect(visible)
        context.saveGState()
        context.translateBy(x: frame.minX, y: frame.maxY)
        context.scaleBy(x: 1, y: -1)
        context.interpolationQuality = zoom > 1 ? .none : .low
        context.draw(image, in: CGRect(origin: .zero, size: frame.size))
        context.restoreGState()
        if let live, live.tool == .mosaic {
            let rect = rect_corners(live.a, live.b)
            NSColor.controlAccentColor.setStroke()
            NSBezierPath(rect: viewRect(CGRect(x: Int(rect.left), y: Int(rect.top), width: Int(rect.right - rect.left),
                                               height: Int(rect.bottom - rect.top)))).stroke()
        }
        guard let draft else { return }
        let region = viewRect(draft)
        let mask = NSBezierPath(rect: viewRect(crop))
        mask.appendRect(region)
        mask.windingRule = .evenOdd
        NSColor.black.withAlphaComponent(0.48).setFill()
        mask.fill()
        NSColor.controlAccentColor.setStroke()
        let border = NSBezierPath(rect: region.insetBy(dx: 0.75, dy: 0.75))
        border.lineWidth = 1.5
        border.stroke()
        NSColor.white.setFill()
        let part = region.intersection(bounds)
        guard !part.isEmpty else { return }
        for x in [region.minX, part.midX, region.maxX] {
            for y in [region.minY, part.midY, region.maxY] where x != part.midX || y != part.midY {
                let dot = NSBezierPath(ovalIn: CGRect(x: x - 4, y: y - 4, width: 8, height: 8))
                dot.lineWidth = 1.5
                dot.fill()
                dot.stroke()
            }
        }
    }

    private func push(_ edit: Edit) {
        history.removeSubrange(index...)
        history.append(edit)
        changeHistory(redo: true)
    }

    func changeHistory(redo: Bool) {
        guard redo ? canRedo : canUndo else { return }
        cancelDraft()
        let edit = history[redo ? index : index - 1]
        index += redo ? 1 : -1
        if case let .crop(before, after) = edit {
            let center = CGPoint(x: bounds.midX, y: bounds.midY)
            let anchor = position(center)
            crop = redo ? after : before
            align(anchor, at: center)
        }
        needsDisplay = true
        onUpdate?()
    }

    func select(_ tool: ScrollEditTool) {
        guard finishText(commit: true) else { return }
        self.tool = tool
        cancelDraft()
        window?.makeFirstResponder(self)
    }

    func startCrop() {
        guard finishText(commit: true) else { return }
        live = nil
        draft = crop
        window?.makeFirstResponder(self)
        refresh()
    }

    func applyCrop() {
        guard let draft else { return }
        cancelDraft()
        if draft != crop { push(.crop(before: crop, after: draft)) }
    }

    private func cancelDraft() {
        live = nil
        draft = nil
        cropDrag = nil
        refresh()
    }

    private func refresh() {
        needsDisplay = true
        window?.invalidateCursorRects(for: self)
        onUpdate?()
    }

    private func edges(at point: CGPoint) -> AnnotationEdges {
        guard let draft else { return [] }
        let rect = viewRect(draft)
        guard rect.insetBy(dx: -7, dy: -7).contains(point) else { return [] }
        var edges = AnnotationEdges()
        if abs(rect.minX - point.x) <= 7, point.x <= rect.midX { edges.insert(.left) }
        if abs(rect.maxX - point.x) <= 7, point.x > rect.midX { edges.insert(.right) }
        if abs(rect.minY - point.y) <= 7, point.y <= rect.midY { edges.insert(.top) }
        if abs(rect.maxY - point.y) <= 7, point.y > rect.midY { edges.insert(.bottom) }
        return edges
    }

    override func resetCursorRects() {
        if spaceDown || pan != nil {
            addCursorRect(bounds, cursor: pan == nil ? .openHand : .closedHand)
            return
        }
        let cursor = tool == .text && draft == nil ? NSCursor.iBeam : .crosshair
        addCursorRect(viewRect(crop).intersection(bounds), cursor: cursor)
        guard let draft else { return }
        let rect = viewRect(draft)
        for x in [rect.minX, rect.midX, rect.maxX] {
            for y in [rect.minY, rect.midY, rect.maxY] where x != rect.midX || y != rect.midY {
                let size = CGSize(width: x == rect.midX ? rect.width - 14 : 14,
                                  height: y == rect.midY ? rect.height - 14 : 14)
                let hit = CGRect(x: x - size.width / 2, y: y - size.height / 2,
                                 width: size.width, height: size.height).intersection(bounds)
                if !hit.isEmpty { addCursorRect(hit, cursor: edges(at: CGPoint(x: x, y: y)).cursor) }
            }
        }
    }

    private func resizeCrop(at point: CGPoint) {
        guard let drag = cropDrag else { return }
        let dx = ((point.x - drag.start.x) / factor).rounded()
        let dy = ((point.y - drag.start.y) / factor).rounded()
        let rect = drag.rect
        let left = drag.edges.contains(.left) ? max(crop.minX, min(rect.minX + dx, rect.maxX - 1)) : rect.minX
        let right = drag.edges.contains(.right) ? min(crop.maxX, max(rect.maxX + dx, rect.minX + 1)) : rect.maxX
        let top = drag.edges.contains(.top) ? max(crop.minY, min(rect.minY + dy, rect.maxY - 1)) : rect.minY
        let bottom = drag.edges.contains(.bottom) ? min(crop.maxY, max(rect.maxY + dy, rect.minY + 1)) : rect.maxY
        draft = CGRect(x: left, y: top, width: right - left, height: bottom - top)
        refresh()
    }

    private func align(_ pixel: CGPoint, at point: CGPoint) {
        move(to: CGPoint(x: (pixel.x - crop.minX) * factor - point.x, y: (pixel.y - crop.minY) * factor - point.y))
    }

    private func move(to target: CGPoint) {
        offset.x = max(0, min(target.x, crop.width * factor - bounds.width))
        offset.y = max(0, min(target.y, crop.height * factor - bounds.height))
        if let input, let live {
            let anchor = viewRect(CGRect(x: Int(live.a.x), y: Int(live.a.y), width: 1, height: 1)).origin
            input.font = .systemFont(ofSize: max(10, live.fontSize * factor))
            input.setFrameOrigin(CGPoint(x: min(bounds.maxX - input.frame.width, anchor.x),
                                         y: min(bounds.maxY - input.frame.height, anchor.y)))
        }
        refresh()
    }

    override func setFrameSize(_ newSize: NSSize) {
        super.setFrameSize(newSize)
        move(to: offset)
    }

    func zoom(to value: CGFloat, at point: CGPoint) {
        let pixel = position(point)
        zoom = min(4, max(0.2, value))
        align(pixel, at: point)
    }

    func resetZoom() { zoom(to: 1, at: CGPoint(x: bounds.midX, y: bounds.midY)) }

    func scroll(dx: CGFloat, dy: CGFloat) {
        let wide = crop.height * factor <= bounds.height && crop.width * factor > bounds.width
        if wide && abs(dy) > abs(dx) {
            move(to: CGPoint(x: offset.x - dy, y: 0))
            return
        }
        move(to: CGPoint(x: offset.x - dx, y: offset.y - dy))
    }

    override func scrollWheel(with event: NSEvent) {
        let step: CGFloat = event.hasPreciseScrollingDeltas ? 1 : 32
        let dy = event.scrollingDeltaY * step
        if event.modifierFlags.contains(.command) {
            zoom(to: zoom * exp(dy * 0.004), at: convert(event.locationInWindow, from: nil))
            return
        }
        scroll(dx: event.scrollingDeltaX * step, dy: dy)
    }

    override func magnify(with event: NSEvent) {
        zoom(to: zoom * (1 + event.magnification), at: convert(event.locationInWindow, from: nil))
    }

    private func pixel(at point: CGPoint) -> POINT {
        let location = position(point)
        return POINT(x: Int32(max(crop.minX, min(location.x, crop.maxX - 1))),
                     y: Int32(max(crop.minY, min(location.y, crop.maxY - 1))))
    }

    func begin(at point: CGPoint, middle: Bool = false) {
        guard finishText(commit: true) else { return }
        window?.makeFirstResponder(self)
        if spaceDown || middle {
            pan = (point, offset)
            refresh()
            return
        }
        if let draft {
            let sides = edges(at: point)
            if !sides.isEmpty { cropDrag = (sides, point, draft) }
            return
        }
        guard viewRect(crop).contains(point) else { return }
        let anchor = pixel(at: point)
        var mark = ScrollMark(tool: tool, size: sizeIndex, color: color, a: anchor, b: anchor)
        if tool == .number {
            var number = 1
            for case let .draw(item) in history.prefix(index) where item.tool == .number { number += 1 }
            mark.text = String(number)
            push(.draw(mark))
            return
        }
        if tool.freehand { mark.points.append(anchor) }
        live = mark
        if tool == .text {
            let text = ScrollEditTextView(frame: CGRect(x: 0, y: 0, width: min(320, bounds.width), height: 86))
            text.isRichText = false
            text.allowsUndo = true
            text.isAutomaticQuoteSubstitutionEnabled = false
            text.isAutomaticDashSubstitutionEnabled = false
            text.textContainerInset = CGSize(width: 4, height: 4)
            text.textColor = NSColor(srgbRed: CGFloat(color >> 16) / 255, green: CGFloat(color >> 8 & 255) / 255,
                                     blue: CGFloat(color & 255) / 255, alpha: 1)
            text.backgroundColor = .textBackgroundColor
            text.finish = { [weak self] in self?.finishText(commit: $0) }
            input = text
            addSubview(text)
            move(to: offset)
            window?.makeFirstResponder(text)
        }
        needsDisplay = true
    }

    @discardableResult func finishText(commit: Bool) -> Bool {
        guard let input, var mark = live else { return true }
        guard !input.hasMarkedText() else { return false }
        mark.text = input.string
        self.input = nil
        live = nil
        input.removeFromSuperview()
        window?.makeFirstResponder(self)
        if commit, !mark.text.trimmingCharacters(in: .whitespacesAndNewlines).isEmpty { push(.draw(mark)) }
        return true
    }

    func drag(to point: CGPoint, shift: Bool = false, end: Bool) {
        if let pan {
            if end { self.pan = nil }
            move(to: CGPoint(x: pan.offset.x + pan.start.x - point.x, y: pan.offset.y + pan.start.y - point.y))
            return
        }
        if cropDrag != nil {
            resizeCrop(at: point)
            if end { cropDrag = nil }
            return
        }
        guard input == nil, live != nil else { return }
        live?.extend(to: pixel(at: point), shift: shift, within: crop)
        needsDisplay = true
        guard end, let mark = live else { return }
        live = nil
        if mark.tool.freehand || mark.a.x != mark.b.x || mark.a.y != mark.b.y { push(.draw(mark)) }
    }

    override func mouseDown(with event: NSEvent) { begin(at: convert(event.locationInWindow, from: nil)) }
    override func mouseDragged(with event: NSEvent) {
        drag(to: convert(event.locationInWindow, from: nil), shift: event.modifierFlags.contains(.shift), end: false)
    }
    override func mouseUp(with event: NSEvent) {
        drag(to: convert(event.locationInWindow, from: nil), shift: event.modifierFlags.contains(.shift), end: true)
    }
    override func otherMouseDown(with event: NSEvent) {
        if event.buttonNumber == 2 { begin(at: convert(event.locationInWindow, from: nil), middle: true) }
    }
    override func otherMouseDragged(with event: NSEvent) { if event.buttonNumber == 2 { mouseDragged(with: event) } }
    override func otherMouseUp(with event: NSEvent) { if event.buttonNumber == 2 { mouseUp(with: event) } }

    override func performKeyEquivalent(with event: NSEvent) -> Bool {
        guard input == nil, event.modifierFlags.contains(.command) else { return super.performKeyEquivalent(with: event) }
        switch event.charactersIgnoringModifiers?.lowercased() {
        case "z": changeHistory(redo: event.modifierFlags.contains(.shift))
        case "y": changeHistory(redo: true)
        case "0": resetZoom()
        case "t": onAction?(.pin)
        case "s": onAction?(.save)
        case "c": onAction?(.copy)
        default: return super.performKeyEquivalent(with: event)
        }
        return true
    }

    override func keyDown(with event: NSEvent) {
        switch event.keyCode {
        case 49: spaceDown = true; refresh()
        case 53:
            if draft != nil || live != nil { cancelDraft(); return }
            onAction?(.close)
        case 36, 76:
            if draft != nil { applyCrop(); return }
            onAction?(.copy)
        default:
            if let key = event.charactersIgnoringModifiers, let number = Int(key),
               let tool = ScrollEditTool(rawValue: number - 1) {
                select(tool)
                return
            }
            super.keyDown(with: event)
        }
    }

    override func keyUp(with event: NSEvent) {
        if event.keyCode == 49 { spaceDown = false; refresh(); return }
        super.keyUp(with: event)
    }
}
