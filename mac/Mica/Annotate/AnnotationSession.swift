import AppKit
import Carbon
import IOSurface
import MicaCore

@MainActor final class AnnotationSession: NSObject, AnnotationSessionControlling {
    private enum PenRecognition: Equatable { case none, converted, upgraded }

    let renderer: AnnotationRenderer
    let colorSpace: CGColorSpace
    let isPictureMode: Bool
    private(set) var isBeautifyEnabled: Bool
    let toolbar: AnnotationToolbarView
    let history: AnnotationHistory
    let tester: AnnotationHitTester
    private let config = AnnotationConfig.shared
    private(set) var reedit = AnnotationConfig.shared.reedit
    private var baseImg: OwnedImg
    private var committedImg: OwnedImg
    private(set) var ioSurface: IOSurface?
    private var desktop: AnnotationDesktop?
    private var anchorOriginPx = POINT()
    private var desktopRect: RECT
    private(set) var canvasRect: RECT
    private var previews = [AnnotationPreview]()
    private var link: CADisplayLink?
    private var active: OwnedAnno?
    private var numbers = AnnotationNumberController()
    private(set) var textEditor: AnnotationTextEditor?
    var isEditingText: Bool { textEditor != nil }
    var onTextEditingChanged: ((Bool) -> Void)?
    weak var pictureCanvas: NSView?
    var onControlsLayout: ((CGRect) -> Void)? {
        get { toolbar.onLayout }
        set { toolbar.onLayout = newValue }
    }
    var displayedNumber: Int32 { selected?.number ?? numbers.next(in: history.annotations) }
    private var samples = [POINT]()
    weak var markerText: MarkerTextSnapping?
    private var markerAnchor: PinPos?
    var usesSmartMarker: Bool { tool == T_MARKER && config.marker == MARKER_SMART }
    var liveTextSource: (OwnedImg, CGColorSpace)? {
        var area = selectionRect
        if rect_eq(&area, &canvasRect) { return (baseImg, colorSpace) }
        guard let crop = desktop?.frozen(history.selection) else { return nil }
        return (crop, colorSpace)
    }
    private var holes = [RECT]()
    private var flags: NSEvent.ModifierFlags = []
    private var pending = false
    private var changed = RECT()
    private(set) var lastDirtyRect = RECT()
    private var grab: (original: OwnedAnno, start: POINT, code: Int32)?
    private var dragPoint = POINT()
    private var quick: RECT?
    private var penCursor: NSCursor?
    private(set) var picked: Int?
    var makeOcrPanel: (() -> OcrPanelControlling)?
    var ocrPanel: OcrPanelControlling?
    var onAction: ((AnnotationAction) -> Void)?
    var scale: CGFloat { renderer.scale }
    var hasMarks: Bool { !history.annotations.isEmpty }
    func historyAnnotations(origin: CGPoint, scale: CGFloat, layoutScale: CGFloat) -> [OwnedAnno]? {
        let originX = (origin.x * layoutScale).rounded()
        let originY = (origin.y * layoutScale).rounded()
        var annotations = [OwnedAnno]()
        for item in history.annotations {
            guard let copy = item.clone() else { return nil }
            for index in 0..<Int(copy.raw.npt) {
                copy.raw.pt[index].x = Int32(((originX + CGFloat(copy.raw.pt[index].x) * layoutScale / scale).rounded()))
                copy.raw.pt[index].y = Int32(((originY + CGFloat(copy.raw.pt[index].y) * layoutScale / scale).rounded()))
            }
            annotations.append(copy)
        }
        return annotations
    }
    var hasTool: Bool { toolbar.tool != T_NONE }
    var hasSelection: Bool { picked != nil || isEditingText }
    var isDrawing: Bool { active != nil || grab != nil || quick != nil }
    var selected: OwnedAnno? { textEditor?.item ?? picked.map { history.annotations[$0] } }
    private let clipped: Bool
    private var limit: RECT { clipped ? selectionRect : desktopRect }
    private var visible: RECT { clipped ? selectionRect : canvasRect }
    private var tool: Int32 { toolbar.tool == T_SPOT && config.highlight ? T_HIGHLIGHT : toolbar.tool }
    var propertyTool: Int32 { selected?.raw.tool ?? tool }
    var propertySize: Int {
        guard let a = selected?.raw else { return config[size: tool] }
        return a.tool == T_LENS ? Int(a.size) : Int((CGFloat(a.size) / scale).rounded())
    }

    init?(baseImg: OwnedImg, colorSpace: CGColorSpace, scale: CGFloat, annotations: [OwnedAnno],
          isPictureMode: Bool, toolbarSnapshot: ToolbarSnapshot? = nil) {
        guard let committed = baseImg.copy(),
              let surface = MicaSurface.makeDisplayIOSurface(width: Int(baseImg.raw.w), height: Int(baseImg.raw.h),
                                                             colorSpace: colorSpace) else { return nil }
        self.baseImg = baseImg
        self.colorSpace = colorSpace
        self.isPictureMode = isPictureMode
        let beautifyOn = isPictureMode ? false : AnnotationConfig.shared.beautifyEnabled
        self.isBeautifyEnabled = beautifyOn
        clipped = isPictureMode || AnnotationConfig.shared.clipSelection
        canvasRect = RECT(left: 0, top: 0, right: baseImg.raw.w, bottom: baseImg.raw.h)
        desktopRect = canvasRect
        committedImg = committed
        ioSurface = surface
        renderer = AnnotationRenderer(scale: scale)
        tester = AnnotationHitTester(scale: scale)
        let initial = CGRect(x: 0, y: 0, width: CGFloat(baseImg.raw.w) / scale, height: CGFloat(baseImg.raw.h) / scale)
        guard let history = AnnotationHistory(annotations, selection: initial) else { return nil }
        self.history = history
        let snapshot = toolbarSnapshot ?? ToolbarConfig(defaults: AppConfig.shared.defaults).snapshot(picture: isPictureMode)
        toolbar = AnnotationToolbarView(snapshot: snapshot, scale: scale, beautifyEnabled: beautifyOn)
        super.init()
        toolbar.session = self
        if !isPictureMode && config.rememberTool,
           (snapshot.main + snapshot.more).contains(where: { $0.tag == config.lastTool }) {
            toolbar.activate(config.lastTool)
        }
        if hasMarks { rebuild(canvasRect) }
        toolbar.refreshHistory(history)
        guard refresh(canvasRect) else { return nil }
    }

    func attach(_ desktop: AnnotationDesktop) {
        self.desktop = desktop
        anchorOriginPx = POINT(x: tester.pixels(desktop.initial.minX), y: tester.pixels(desktop.initial.minY))
        desktopRect = localPixels(desktop.bounds)
        history.setSelection(desktop.initial, final: true, recordChange: false)
    }

    private func localPixels(_ rect: CGRect) -> RECT {
        RECT(left: tester.pixels(rect.minX) - anchorOriginPx.x, top: tester.pixels(rect.minY) - anchorOriginPx.y,
             right: tester.pixels(rect.maxX) - anchorOriginPx.x, bottom: tester.pixels(rect.maxY) - anchorOriginPx.y)
    }

    var selectionRect: RECT { localPixels(history.selection) }

    func setSelection(_ rect: CGRect, final: Bool) {
        let moved = rect != history.selection
        history.setSelection(rect, final: final)
        if moved {
            pick(nil)
            if fitCanvas() == .resized { _ = refresh(canvasRect) }
        }
        if final { toolbar.refreshHistory(history) }
    }

    func updateFrozenImage() {
        if let active, !paint(active, finish: false) { return }
        if fitCanvas(force: true, including: active) == .resized {
            changed = canvasRect
            _ = refresh(canvasRect)
        }
    }

    private enum CanvasUpdate { case unchanged, resized, failed }

    private func fitCanvas(force: Bool = false, including stroke: OwnedAnno? = nil) -> CanvasUpdate {
        guard let desktop else { return .unchanged }
        var bounds = selectionRect
        for item in history.annotations {
            bounds = rect_union(bounds, AnnotationRenderer.bounds(item))
        }
        if let stroke { bounds = rect_union(bounds, AnnotationRenderer.bounds(stroke)) }
        var target = rect_isect(bounds, desktopRect)
        if !force && rect_eq(&target, &canvasRect) { return .unchanged }
        let rect = CGRect(x: CGFloat(anchorOriginPx.x + target.left) / scale,
                          y: CGFloat(anchorOriginPx.y + target.top) / scale,
                          width: CGFloat(target.right - target.left) / scale,
                          height: CGFloat(target.bottom - target.top) / scale)
        guard let base = desktop.frozen(rect), let committed = base.copy(),
              let surface = MicaSurface.makeDisplayIOSurface(width: Int(base.raw.w), height: Int(base.raw.h),
                                                             colorSpace: colorSpace) else {
            onAction?(.canvasFailed)
            return .failed
        }
        baseImg = base
        committedImg = committed
        ioSurface = surface
        canvasRect = target
        changed = RECT()
        rebuild(canvasRect, includeSpots: holes.isEmpty)
        return .resized
    }

    func mount(layer: CALayer, controlsIn host: NSView?, selection: CGRect, label: CGRect, safeTop: CGFloat) {
        let preview = previews.first { $0.layer === layer } ?? AnnotationPreview(layer: layer, scale: scale, clipped: clipped)
        if !previews.contains(where: { $0 === preview }) { previews.append(preview) }
        let canvasSelection = isPictureMode ? history.selection : selection
        preview.position(canvasSelection, pixels: selectionRect)
        preview.display(ioSurface!, canvas: canvasRect, visible: visible)
        preview.decorate(isEditingText ? nil : selected, quick: quick, visible: visible, tester: tester)
        guard let host else { return }
        toolbar.frame = host.bounds
        if toolbar.superview !== host { host.addSubview(toolbar) }
        toolbar.position(selection: selection, label: label, safeTop: safeTop)
    }

    private func updatePreviews(pixels: Bool = false) {
        CATransaction.begin()
        CATransaction.setDisableActions(true)
        for preview in previews {
            if isDrawing || hasMarks { preview.layer.isHidden = false }
            if pixels { preview.display(ioSurface!, canvas: canvasRect, visible: visible) }
            preview.decorate(isEditingText ? nil : selected, quick: quick, visible: visible, tester: tester)
        }
        CATransaction.commit()
    }

    var controlsFrame: CGRect {
        if toolbar.isHidden { return .null }
        if toolbar.superview != nil && toolbar.needsLayout { toolbar.layoutSubtreeIfNeeded() }
        return toolbar.subviews.reduce(CGRect.null) { $0.union($1.frame) }
    }

    func toggleBeautify() {
        guard !isPictureMode else { return }
        isBeautifyEnabled.toggle()
        toolbar.setBeautifySelected(isBeautifyEnabled)
    }

    func selectTool(_ id: Int32) {
        guard commitTextEdit() else { return }
        history.endNudge()
        picked = nil
        updatePreviews()
        toolbar.activate(id)
        if id != T_NONE && !isPictureMode && config.rememberTool { config.lastTool = id }
        onAction?(.toolChanged)
    }

    private func pick(_ index: Int?) {
        history.endNudge()
        if picked == index { return }
        picked = index
        toolbar.reloadProperties()
        updatePreviews()
    }

    func beginSampling() {
        toolbar.isHidden = true
        textEditor?.isHidden = true
    }

    func sampled(_ rgb: UInt32?) {
        toolbar.isHidden = false
        textEditor?.isHidden = false
        textEditor?.focus()
        guard let rgb else { return }
        setColor(rgb)
        toolbar.properties?.refreshColors()
    }

    func setColor(_ color: UInt32) {
        config[color: propertyTool] = color
        changeStyle { $0.color = color }
    }

    func setSize(_ size: Int) {
        let id = propertyTool
        config[size: id] = size
        let value = config[size: id]
        changeStyle { $0.size = id == T_LENS ? Int32(value) : tester.pixels(CGFloat(value)) }
        if id == T_PEN {
            penCursor = nil
            onAction?(.cursorChanged)
        }
    }

    func changeMode(_ mode: Int32) {
        guard let a = selected?.raw else {
            if tool == T_MARKER { onAction?(.toolChanged) }
            return
        }
        if a.tool == T_MARKER || (a.tool == T_MOSAIC && (mode == MOSAIC_BRUSH || a.isFreehand)) {
            selectTool(a.tool)
            return
        }
        if a.tool == T_SPOT || a.tool == T_HIGHLIGHT {
            selectTool(T_SPOT)
            return
        }
        changeStyle { $0.fill = mode }
    }

    func changeStyle(_ change: (inout OvAnno) -> Void) {
        changeItem { change(&$0.raw) }
    }

    private func changeItem(_ change: (OwnedAnno) -> Void) {
        if let textEditor {
            change(textEditor.item)
            textEditor.applyStyle()
            updateTextPreview()
            return
        }
        guard let picked, let selected, let original = selected.clone() else { return }
        change(selected)
        let old = original.raw, new = selected.raw
        if old.color == new.color && old.size == new.size && old.style == new.style && old.tool == new.tool &&
            old.radius == new.radius && old.npt == new.npt && original.fontName == selected.fontName { return }
        history.edit(picked, original: original)
        redrawEdit(previousBounds: AnnotationRenderer.bounds(original))
    }

    func toggleTextStyle(_ bit: Int32) {
        config.textStyle = (selected?.textStyle ?? config.textStyle) ^ bit
        changeItem { $0.textStyle = config.textStyle }
        toolbar.reloadProperties()
    }

    func setFont(_ name: String) {
        config.fontName = name
        changeItem { $0.fontName = name }
        toolbar.reloadProperties()
    }

    func setNumberTextColor(_ rgb: UInt32?) {
        config.numberTextColor = rgb
        changeItem { $0.numberTextColor = rgb }
    }

    func stepNumber(_ step: Int32) {
        let value = min(999, max(1, displayedNumber + step))
        if selected == nil { numbers.step(to: value) }
        if selected != nil {
            numbers.reset()
            changeItem { $0.number = value }
        }
        toolbar.reloadProperties()
    }

    func setNumberStyle(_ style: Int32) {
        if textEditor?.hasMarkedText() == true { return }
        config.numberStyle = style
        guard let selected else { return }
        if style == NUM_STYLE_PLAIN {
            if let textEditor {
                textEditor.string = ""
                commitTextEdit()
                return
            }
            changeItem { item in
                item.clearText()
                item.raw.npt = 1
                item.raw.radius = 0
            }
            return
        }
        if selected.raw.npt == 1 {
            guard let copy = selected.clone() else { return }
            beginTextEdit(copy, at: picked)
            return
        }
        changeStyle { $0.radius = ($0.radius & ~1) | (style == NUM_STYLE_CARD ? 1 : 0) }
    }

    private func prepareCallout(_ item: OwnedAnno, drag: POINT? = nil) -> Bool {
        item.raw.radius = config.numberStyle == NUM_STYLE_CARD ? 1 : 0
        item.textStyle = config.textStyle
        item.numberTextColor = config.numberTextColor
        item.fontName = config.fontName
        return DrawQueue.sync {
            AnnotationNumberController.place(item, drag: drag, in: drag == nil ? selectionRect : limit, scale: scale)
        }
    }

    private func beginTextEdit(_ item: OwnedAnno, at index: Int?, in canvas: NSView? = nil) {
        if item.raw.tool == T_NUMBER && item.raw.npt == 1 && !prepareCallout(item) { return }
        history.endNudge()
        picked = nil
        let view = AnnotationTextEditor(item: item, index: index, session: self)
        textEditor = view
        onTextEditingChanged?(true)
        let host = pictureCanvas ?? canvas ?? toolbar.superview!
        let anchor = isPictureMode ? .zero : previews.first { $0.layer.superlayer === host.layer }!.anchor
        let origin = item.raw.pt[Int(item.raw.npt) - 1]
        view.setFrameOrigin(CGPoint(x: anchor.x + CGFloat(origin.x) / scale, y: anchor.y + CGFloat(origin.y) / scale))
        host.addSubview(view, positioned: .below, relativeTo: host === toolbar.superview ? toolbar : nil)
        toolbar.reloadProperties()
        if index != nil { redraw() }
        updateTextPreview()
        view.focus()
    }

    func updateTextPreview() {
        guard let item = textEditor?.item, item.raw.tool == T_NUMBER else { return }
        if !clipped {
            let result = fitCanvas(including: item)
            if result == .failed { return }
            if result == .resized { changed = canvasRect }
        }
        let bounds = AnnotationRenderer.bounds(item)
        let dirty = rect_isect(rect_union(changed, bounds), canvasRect)
        changed = bounds
        _ = refresh(dirty)
    }

    @discardableResult
    func commitTextEdit() -> Bool {
        guard let view = textEditor else { return true }
        guard !view.hasMarkedText() else { return false }
        let item = view.item
        guard item.setText(view.string) else { return false }
        textEditor = nil
        view.removeFromSuperview()
        onTextEditingChanged?(false)
        changed = RECT()
        if item.raw.tool == T_NUMBER && view.isBlank {
            item.raw.npt = 1
            item.raw.radius = 0
            item.clearText()
        }
        switch view.index {
        case _ where item.raw.tool == T_TEXT && view.string.isEmpty:
            if let index = view.index { history.delete(index) }
        case let index?:
            let original = history.annotations[index]
            let old = original.raw, new = item.raw
            if old.size != new.size || old.color != new.color || old.style != new.style || old.radius != new.radius ||
                original.fontName != item.fontName || original.text != item.text || old.npt != new.npt {
                history.replace(index, with: item)
            }
        case nil:
            history.add(item)
            if item.raw.tool == T_NUMBER { numbers.placed(item.number) }
        }
        toolbar.reloadProperties()
        redraw()
        return true
    }

    private var freehandTool: Bool {
        tool == T_PEN || (tool == T_MARKER && config.marker == MARKER_SMART) ||
            (tool == T_MOSAIC && config.mosaic == MOSAIC_BRUSH)
    }

    private func target(at p: POINT, flags: NSEvent.ModifierFlags) -> Int? {
        guard limit.contains(p), !flags.contains(.option), !freehandTool, reedit != .never else { return nil }
        if let index = tester.hit(history.annotations, at: p, outlinesOnly: hasTool),
           reedit.allows(history.annotations[index].raw.tool) { return index }
        if let picked, let selected {
            if tester.hit([selected], at: p, outlinesOnly: hasTool) != nil { return picked }
            if !hasTool && selected.raw.tool != T_NUMBER && !selected.raw.isSegment && !selected.raw.isTextMarker &&
                AnnotationRenderer.pointBounds(selected.raw).contains(p) {
                return picked
            }
        }
        return nil
    }

    private func pixel(_ point: CGPoint) -> POINT {
        POINT(x: Int32(floor(point.x * scale)), y: Int32(floor(point.y * scale)))
    }

    private func handle(at p: POINT, flags: NSEvent.ModifierFlags) -> AnnotationHitTester.Handle? {
        guard !flags.contains(.option), let selected else { return nil }
        return tester.handle(selected.raw, at: p, clip: clipped ? visible : nil)
    }

    private func markerPosition(_ p: POINT, flags: NSEvent.ModifierFlags) -> PinPos? {
        guard usesSmartMarker, !flags.contains(.option), !hasSelection, ocrPanel == nil,
              selectionRect.contains(p) else { return nil }
        let local = CGPoint(x: Int(p.x - selectionRect.left), y: Int(p.y - selectionRect.top))
        return markerText?.locatePad(local, padX: 6 * Float(scale), padY: 4 * Float(scale), snap: false)
    }

    func cursor(at point: CGPoint, flags: NSEvent.ModifierFlags, edges: AnnotationEdges) -> NSCursor {
        let p = pixel(point)
        if let textEditor, let host = textEditor.superview,
           let preview = previews.first(where: { isPictureMode || $0.layer.superlayer === host.layer }),
           textEditor.frame.contains(CGPoint(x: point.x + preview.anchor.x, y: point.y + preview.anchor.y)) {
            return .iBeam
        }
        if let handle = handle(at: p, flags: flags) {
            return handle.cursor
        }
        if !edges.isEmpty && !flags.contains(.option) { return edges.cursor }
        if markerPosition(p, flags: flags) != nil { return .iBeam }
        if target(at: p, flags: flags) != nil { return .openHand }
        guard tool == T_PEN && limit.contains(p) else { return hasTool ? .crosshair : edges.cursor }
        if let penCursor { return penCursor }
        let mode = config.penCursor
        if mode == .cross { return .crosshair }
        let diameter = CGFloat(config[size: T_PEN])
        let side = max(mode == .dot ? 4 : 24, diameter + 4)
        let center = CGPoint(x: side / 2, y: side / 2)
        let image = NSImage(size: CGSize(width: side, height: side), flipped: false) { _ in
            let inset = (side - diameter) / 2
            let circle = NSBezierPath(ovalIn: CGRect(x: inset, y: inset, width: diameter, height: diameter))
            if mode == .crossDot {
                circle.move(to: CGPoint(x: 1, y: center.y))
                circle.line(to: CGPoint(x: side - 1, y: center.y))
                circle.move(to: CGPoint(x: center.x, y: 1))
                circle.line(to: CGPoint(x: center.x, y: side - 1))
            }
            NSColor.white.setStroke()
            circle.lineWidth = 2.5
            circle.stroke()
            NSColor.black.setStroke()
            circle.lineWidth = 1
            circle.stroke()
            return true
        }
        let cursor = NSCursor(image: image, hotSpot: center)
        penCursor = cursor
        return cursor
    }

    private func quickMark(_ event: NSEvent, at point: CGPoint) -> Bool {
        guard let desktop, !isPictureMode, config.quickMark, !hasSelection, toolbar.popup == nil,
              [T_RECT, T_ELLIPSE, T_SPOT, T_HIGHLIGHT, T_LENS].contains(tool) ||
              (tool == T_MOSAIC && config.mosaic != MOSAIC_BRUSH) ||
              (tool == T_MARKER && config.marker == MARKER_AREA) else { return false }
        let location = CGPoint(x: point.x + desktop.initial.minX, y: point.y + desktop.initial.minY)
        guard history.selection.contains(location), let window = desktop.windowAt(location) else {
            let wasActive = quick != nil
            quick = nil
            updatePreviews()
            return wasActive
        }
        let area = localPixels(window.intersection(history.selection))
        if event.type == .rightMouseDown || event.type == .rightMouseDragged {
            quick = area
            updatePreviews()
            return true
        }
        quick = nil
        updatePreviews()
        if area.right - area.left >= 2 && area.bottom - area.top >= 2 {
            flags = []
            guard begin(at: POINT(x: area.left, y: area.top)) else { return true }
            samples[1] = POINT(x: area.right - 1, y: area.bottom - 1)
            finishStroke()
        }
        return true
    }

    @discardableResult
    func handle(_ event: NSEvent, at point: CGPoint, edges: AnnotationEdges = []) -> Bool {
        let p = pixel(point)
        if event.type == .scrollWheel {
            if !isDrawing && !isEditingText && limit.contains(p), let index = tester.hit(history.annotations, at: p),
               history.annotations[index].raw.isBlur, picked == index || reedit.allows(T_MOSAIC) {
                pick(index)
                onAction?(.toolChanged)
            }
            toolbar.properties?.scrollWheel(with: event)
            return true
        }
        if event.type == .rightMouseDown || event.type == .rightMouseDragged || event.type == .rightMouseUp {
            if isEditingText {
                commitTextEdit()
                return true
            }
            return quickMark(event, at: point)
        }
        if quick != nil { return true }
        flags = event.modifierFlags
        if event.type == .leftMouseDown {
            toolbar.closePopovers()
            if let view = textEditor {
                if view.item.raw.tool == T_NUMBER && DrawQueue.sync({
                    AnnotationNumberController.box(view.item, layout: AnnotationTextRenderer(view.item)).contains(p)
                }) { return true }
                let passClick = view.index == nil && view.item.raw.tool == T_NUMBER && view.isBlank
                guard commitTextEdit(), passClick else { return true }
            }
            let handle = handle(at: p, flags: flags)
            if handle == nil && !edges.isEmpty && !flags.contains(.option) { return false }
            let index = handle == nil ? target(at: p, flags: flags) : picked
            if let index {
                let current = history.annotations[index]
                guard let original = current.clone() else { return true }
                let straighten = index == picked && event.clickCount == 2 && current.raw.tool == T_ARROW &&
                    current.raw.npt == 4
                if event.clickCount == 2 && (current.raw.tool == T_TEXT || current.raw.tool == T_NUMBER) {
                    beginTextEdit(original, at: index, in: event.window?.contentView)
                    return true
                }
                pick(index)
                if straighten {
                    current.raw.pt[1] = current.raw.pt[3]
                    current.raw.npt = 2
                    history.edit(index, original: original)
                    redrawEdit(previousBounds: AnnotationRenderer.bounds(original))
                    return true
                }
                let part = current.raw.tool == T_NUMBER ? DrawQueue.sync {
                    AnnotationNumberController.hit(current, at: p, margin: tester.pixels(3))
                } : handle?.code
                grab = (original, p, part ?? 0)
                dragPoint = p
                (handle?.cursor ?? .closedHand).set()
            }
            if index == nil {
                pick(nil)
                guard hasTool, limit.contains(p) else { return false }
                guard begin(at: p) else { return true }
                if tool == T_TEXT {
                    let item = active!
                    active = nil
                    samples.removeAll()
                    item.fontName = config.fontName
                    item.textStyle = config.textStyle
                    beginTextEdit(item, at: nil, in: event.window?.contentView)
                    return true
                }
            }
            let clock = toolbar.displayLink(target: self, selector: #selector(tick))
            clock.add(to: .main, forMode: .common)
            link = clock
            return true
        }
        let finish = event.type == .leftMouseUp
        if finish { stopClock() }
        if grab != nil {
            dragPoint = p
            pending = true
            if finish { editGrab(finish: true) }
            return true
        }
        guard let active else { return false }
        let last = samples.last!
        let next = limit.clamp(p)
        if last.x != next.x || last.y != next.y {
            if !active.raw.isFreehand { samples.removeLast() }
            samples.append(next)
        }
        pending = true
        if active.raw.tool == T_NUMBER {
            let center = active.raw.pt[0]
            let distance = hypotf(Float(next.x - center.x), Float(next.y - center.y))
            if active.raw.npt == 2 || distance > Float(max(active.raw.size, tester.pixels(8))) {
                guard prepareCallout(active, drag: next) else {
                    cancelStroke()
                    return true
                }
            }
            if finish {
                self.active = nil
                samples.removeAll()
                if active.raw.npt == 2 || config.numberStyle != NUM_STYLE_PLAIN {
                    beginTextEdit(active, at: nil, in: event.window?.contentView)
                    return true
                }
                history.add(active)
                numbers.placed(active.number)
                toolbar.reloadProperties()
                redraw()
            }
            return true
        }
        if finish { finishStroke() }
        return true
    }

    private func editGrab(finish: Bool) {
        pending = false
        let grab = grab!, current = selected!
        let delta = POINT(x: dragPoint.x - grab.start.x, y: dragPoint.y - grab.start.y)
        let previous = AnnotationRenderer.bounds(current)
        let moved = delta.x != 0 || delta.y != 0
        DrawQueue.sync {
            if moved {
                tester.drag(current, from: grab.original, code: grab.code, delta: delta,
                            shift: flags.contains(.shift), in: limit)
                return
            }
            current.raw.radius = grab.original.raw.radius
            current.raw.npt = grab.original.raw.npt
            current.raw.pt.update(from: grab.original.raw.pt, count: Int(current.raw.npt))
        }
        let original = grab.original.raw
        let same = current.raw.radius == original.radius && current.raw.npt == original.npt &&
            memcmp(current.raw.pt, original.pt, Int(original.npt) * MemoryLayout<POINT>.stride) == 0
        if finish {
            self.grab = nil
            if !same { history.edit(picked!, original: grab.original) }
        }
        redrawEdit(previousBounds: previous)
    }

    private func stopClock() {
        link?.invalidate()
        link = nil
        pending = false
    }

    func prepareToHide() {
        ocrPanel?.close()
        if isDrawing { cancelStroke() }
        toolbar.closePopovers()
    }

    func suspendForHistory() {
        prepareToHide()
        toolbar.removeFromSuperview()
        previews.removeAll()
    }

    func cancelStroke() {
        stopClock()
        if let grab, let selected { swap(&selected.raw, &grab.original.raw) }
        grab = nil
        quick = nil
        active = nil
        samples.removeAll()
        holes.removeAll()
        redraw()
    }

    private func finishStroke() {
        let item = active!
        let start = samples.first!, end = samples.last!
        let dx = abs(end.x - start.x), dy = abs(end.y - start.y)
        if !item.raw.isFreehand && !item.raw.isTextMarker && (item.raw.isSegment ? dx + dy < 3 : dx == 0 || dy == 0) {
            cancelStroke()
            return
        }
        var reformat = false
        if paint(item, finish: true), item.raw.npt > 0 {
            let recognition = item.raw.tool == T_PEN && config.recognizePenShapes && !flags.contains(.option)
                ? recognizePenStroke(item) : .none
            switch recognition {
            case .upgraded:
                pick(nil)
            case .none, .converted:
                history.add(item)
                if !item.raw.isFreehand && !item.raw.isTextMarker && reedit != .never {
                    pick(history.annotations.count - 1)
                }
            }
            toolbar.refreshHistory(history)
            reformat = recognition != .none
        }
        active = nil
        samples.removeAll()
        holes.removeAll()
        if reformat { redraw() }
    }

    private func recognizePenStroke(_ stroke: OwnedAnno) -> PenRecognition {
        if let previous = history.annotations.last, previous.raw.tool == T_LINE,
           let linePoints = previous.raw.pt, let strokePoints = stroke.raw.pt,
           anno_matches_arrow_head(UnsafePointer(linePoints), previous.raw.npt,
                                   UnsafePointer(strokePoints), stroke.raw.npt, Float(renderer.scale)),
           let original = previous.clone() {
            history.edit(history.annotations.count - 1, original: original)
            previous.raw.tool = T_ARROW
            return .upgraded
        }

        guard let strokePoints = stroke.raw.pt else { return .none }
        var shape = AnnoShape()
        guard anno_recognize_stroke(UnsafePointer(strokePoints), stroke.raw.npt,
                                    Float(renderer.scale), &shape) else { return .none }
        let points = withUnsafePointer(to: &shape.pt) {
            $0.withMemoryRebound(to: POINT.self, capacity: Int(shape.npt)) {
                Array(UnsafeBufferPointer(start: $0, count: Int(shape.npt)))
            }
        }
        guard stroke.setPoints(points) else { return .none }
        stroke.raw.tool = shape.tool
        if shape.tool == T_RECT || shape.tool == T_ELLIPSE { stroke.raw.fill = config.fill }
        if shape.tool == T_LINE { stroke.raw.stroke = config.stroke & STROKE_GRADIENT }
        if shape.tool == T_ARROW { stroke.raw.stroke = config.stroke }
        return .converted
    }

    private func begin(at point: POINT) -> Bool {
        let item = OwnedAnno()
        item.raw.tool = tool
        item.raw.color = config[color: tool]
        let size = config[size: tool]
        item.raw.size = tool == T_LENS ? Int32(size) : tester.pixels(CGFloat(size))
        switch tool {
        case T_RECT, T_ELLIPSE: item.raw.fill = config.fill
        case T_LINE: item.raw.stroke = config.stroke & STROKE_GRADIENT
        case T_ARROW: item.raw.stroke = config.stroke
        case T_MARKER:
            markerAnchor = markerPosition(point, flags: flags)
            item.raw.fill = markerAnchor == nil ? config.marker : MARKER_TEXT
            if item.raw.isTextMarker { item.raw.radius = max(1, tester.pixels(3)) }
        case T_MOSAIC: item.raw.fill = config.mosaic
        case T_TEXT, T_NUMBER:
            guard item.appendPoint(point) else { return false }
            if tool == T_TEXT { break }
            item.number = numbers.next(in: history.annotations)
            pending = true
        case T_SPOT:
            holes = history.annotations.filter { $0.raw.tool == T_SPOT }.map { AnnotationRenderer.box($0.raw) }
            if !holes.isEmpty { rebuild(canvasRect, includeSpots: false) }
        default: break
        }
        if item.raw.hasRadius && tool != T_RECT { item.raw.radius = tester.pixels(4) }
        samples = item.raw.isFreehand ? [point] : [point, point]
        active = item
        changed = RECT()
        return true
    }

    private func points(for a: OvAnno, finish: Bool) -> [POINT] {
        if a.isTextMarker {
            let rect = selectionRect
            let end = samples.last!
            let local = CGPoint(x: Int(end.x - rect.left), y: Int(end.y - rect.top))
            guard let markerText, let focus = markerText.locatePad(local, padX: 0, padY: 0, snap: true) else { return [] }
            var points = markerText.rangeQuads(markerAnchor!, focus, padX: Float(scale) * 2, padY: Float(scale) * 1.5)
            for i in points.indices {
                points[i].x = min(rect.right, max(rect.left, points[i].x + rect.left))
                points[i].y = min(rect.bottom, max(rect.top, points[i].y + rect.top))
            }
            return points
        }
        if flags.contains(.shift) && (!a.isFreehand || a.tool == T_MARKER) {
            let end = tester.constrained(from: samples[0], to: samples.last!,
                                         segment: a.isSegment || a.isFreehand, in: limit)
            return [samples[0], end]
        }
        guard a.tool == T_MARKER && a.isFreehand else { return samples }
        let scale = Float(renderer.scale)
        var smoothed = [POINT](repeating: POINT(), count: samples.count)
        let count = ov_marker_smooth_points(samples, Int32(samples.count), scale, &smoothed)
        smoothed.removeLast(smoothed.count - Int(count))
        var start = POINT(), end = POINT()
        if finish && !flags.contains(.option) &&
            ov_marker_try_straighten(smoothed, count, a.size, scale, &start, &end) { return [start, end] }
        return smoothed
    }

    @objc func tick() {
        guard pending else { return }
        if grab != nil { editGrab(finish: false) }
        if let active { _ = paint(active, finish: false) }
    }

    private func paint(_ item: OwnedAnno, finish: Bool) -> Bool {
        pending = false
        let damage: RECT? = DrawQueue.sync {
            if item.raw.tool == T_NUMBER { return AnnotationRenderer.bounds(item) }
            let next = points(for: item.raw, finish: finish)
            let oldCount = Int(item.raw.npt)
            var common = 0
            while common < min(oldCount, next.count) {
                let old = item.raw.pt[common]
                if old.x != next[common].x || old.y != next[common].y { break }
                common += 1
            }
            let start = max(0, common - 1)
            let previous = oldCount > 0 ? AnnotationRenderer.bounds(item, from: start) : RECT()
            guard item.setPoints(next) else { return nil }
            if item.raw.tool == T_SPOT && oldCount == 0 { return canvasRect }
            return rect_union(previous, AnnotationRenderer.bounds(item, from: start))
        }
        guard let damage else {
            cancelStroke()
            return false
        }
        let result = clipped ? CanvasUpdate.unchanged : fitCanvas(including: item)
        if result == .failed { return false }
        let area = item.raw.tool == T_NUMBER ? rect_union(changed, damage) : damage
        let dirty = result == .resized ? canvasRect : rect_isect(area, canvasRect)
        changed = rect_union(changed, dirty)
        if !refresh(dirty, commit: finish) {
            if finish {
                active = nil
                redraw()
                NSSound.beep()
            }
            return false
        }
        return true
    }

    private func refresh(_ rect: RECT, commit: Bool = false) -> Bool {
        let updated = DrawQueue.sync {
            committedImg.withSurf(ox: canvasRect.left, oy: canvasRect.top) { source in
                MicaSurface.withLockedSurf(surface: ioSurface!, ox: canvasRect.left, oy: canvasRect.top, clip: rect) { dst in
                    MicaSurface.copy(rect, from: source, to: dst)
                    if let active, active.raw.npt > 0 {
                        if active.raw.tool == T_SPOT {
                            renderer.spot(holes + [AnnotationRenderer.box(active.raw)], on: dst)
                        }
                        if active.raw.tool != T_SPOT { renderer.draw(active, on: dst, source: source) }
                    }
                    if let item = textEditor?.item, item.raw.tool == T_NUMBER {
                        AnnotationNumberController.draw(item, on: dst, editing: true)
                    }
                    if commit { MicaSurface.copy(changed, from: dst, to: source) }
                }
            }
        }
        guard updated else { return false }
        lastDirtyRect = rect
        updatePreviews(pixels: true)
        return true
    }

    private func rebuild(_ rect: RECT, includeSpots: Bool = true) {
        DrawQueue.sync {
            committedImg.withSurf(ox: canvasRect.left, oy: canvasRect.top) { dst in
                baseImg.withSurf(ox: canvasRect.left, oy: canvasRect.top) { MicaSurface.copy(rect, from: $0, to: dst) }
                dst.clip = rect
                renderer.replay(history.annotations, on: dst, includeSpots: includeSpots, hiding: textEditor?.index)
            }
        }
    }

    private func redrawEdit(previousBounds: RECT) {
        let dirty = rect_union(previousBounds, AnnotationRenderer.bounds(selected!))
        let region = AnnotationRenderer.editRegion(dirty, index: picked!, in: history.annotations, canvas: canvasRect)
        redraw(region)
    }

    private func redraw(_ region: RECT? = nil) {
        let result = fitCanvas()
        if result == .failed { return }
        let damage = result == .resized ? canvasRect : (region ?? canvasRect)
        if result == .unchanged { rebuild(damage) }
        _ = refresh(damage)
        toolbar.refreshHistory(history)
    }

    func keyDown(_ event: NSEvent) -> Bool {
        let code = Int(event.keyCode)
        let flags = event.modifierFlags
        let modified = !flags.intersection([.command, .control]).isEmpty && !flags.contains(.option)
        if textEditor?.hasMarkedText() == true { return false }
        if modified && !flags.contains(.shift) && (propertyTool == T_TEXT || propertyTool == T_NUMBER) {
            let styles = [kVK_ANSI_B: OwnedAnno.bold, kVK_ANSI_I: OwnedAnno.italic, kVK_ANSI_U: OwnedAnno.underline]
            if let bit = styles[code] {
                if !event.isARepeat { toggleTextStyle(bit) }
                return true
            }
        }
        if isEditingText {
            if flags.contains(.command) && (code == kVK_Return || code == kVK_ANSI_KeypadEnter) {
                return commitTextEdit()
            }
            return false
        }
        if propertyTool == T_NUMBER && flags.intersection([.command, .control, .option]).isEmpty {
            switch code {
            case kVK_ANSI_Equal, kVK_ANSI_KeypadPlus, kVK_ANSI_RightBracket:
                stepNumber(1)
                return true
            case kVK_ANSI_Minus, kVK_ANSI_KeypadMinus, kVK_ANSI_LeftBracket:
                stepNumber(-1)
                return true
            default: break
            }
        }
        if let item = toolbar.snapshot.match(event) {
            if !event.isARepeat {
                if item.tag > 0 { selectTool(Int32(item.tag)) }
                if item.tag < 0 { toolbar.perform(item) }
            }
            return true
        }
        if modified {
            if code == kVK_ANSI_Z {
                flags.contains(.shift) ? redo() : undo()
                return true
            }
            if code == kVK_ANSI_Y && !flags.contains(.shift) {
                redo()
                return true
            }
            if code == kVK_ANSI_E && !flags.contains(.shift) {
                if !event.isARepeat {
                    reedit = reedit.toggled
                    if reedit == .never { pick(nil) }
                    onAction?(.toolChanged)
                }
                return true
            }
        }
        guard let picked, let selected else { return false }
        let step: Int32 = flags.contains(.shift) ? 10 : 1
        let delta: POINT
        switch code {
        case kVK_Delete, kVK_ForwardDelete:
            pick(nil)
            history.delete(picked)
            if selected.raw.tool == T_NUMBER {
                numbers.reset()
                toolbar.reloadProperties()
            }
            redraw()
            onAction?(.toolChanged)
            return true
        case kVK_LeftArrow: delta = POINT(x: -step, y: 0)
        case kVK_RightArrow: delta = POINT(x: step, y: 0)
        case kVK_UpArrow: delta = POINT(x: 0, y: -step)
        case kVK_DownArrow: delta = POINT(x: 0, y: step)
        default: return false
        }
        let offset = tester.translation(delta, for: selected, in: limit)
        if offset.x == 0 && offset.y == 0 { return true }
        guard history.beginNudge(picked) else { return true }
        let bounds = AnnotationRenderer.bounds(selected)
        for i in 0..<Int(selected.raw.npt) {
            selected.raw.pt[i].x += offset.x
            selected.raw.pt[i].y += offset.y
        }
        redrawEdit(previousBounds: bounds)
        return true
    }

    func addPrivacyMasks(_ masks: [PrivacyMask]) -> Bool {
        let area = selectionRect
        var items = [OwnedAnno]()
        items.reserveCapacity(masks.count)
        for mask in masks {
            let item = OwnedAnno()
            item.raw.tool = T_MOSAIC
            item.raw.fill = 0
            item.raw.size = mask.block
            let box = mask.rect
            guard item.setPoints([
                POINT(x: area.left + box.left, y: area.top + box.top),
                POINT(x: area.left + box.right - 1, y: area.top + box.bottom - 1)
            ]) else { return false }
            items.append(item)
        }
        pick(nil)
        toolbar.activate(T_NONE)
        history.addBatch(items)
        historyChanged(history.selection)
        return true
    }

    func undo() {
        let previous = history.selection
        pick(nil)
        history.undo()
        historyChanged(previous)
    }

    func redo() {
        let previous = history.selection
        pick(nil)
        history.redo()
        historyChanged(previous)
    }

    private func historyChanged(_ previous: CGRect) {
        numbers.reset()
        if tool == T_NUMBER { toolbar.reloadProperties() }
        redraw()
        onAction?(previous == history.selection ? .toolChanged : .selection(history.selection))
    }

    func exportOwnedImage() -> OwnedImg? {
        guard commitTextEdit() else { return nil }
        return pictureOutput()
    }

    func exportEditsOnClose() -> OwnedImg? {
        if let textEditor, textEditor.hasMarkedText() { textEditor.cancelOperation(nil) }
        guard commitTextEdit(), hasMarks else { return nil }
        return pictureOutput()
    }

    private func pictureOutput() -> OwnedImg? {
        guard let output = committedImg.copy() else { return nil }
        if isPictureMode, let hdr = baseImg.hdrCGImage {
            guard let composed = compositeHDR(crop: hdr) else { return nil }
            if MicaSurface.hasHighlights(composed) { output.hdrCGImage = composed }
        }
        return output
    }

    func compositeHDR(crop: CGImage) -> CGImage? {
        guard #available(macOS 15, *) else { return nil }
        let rect = selectionRect
        let width = Int(rect.right - rect.left), height = Int(rect.bottom - rect.top)
        let bounds = CGRect(x: 0, y: 0, width: width, height: height)
        guard let canvas = MicaSurface.linearCanvas(width, height) else { return nil }
        canvas.draw(crop, in: bounds)
        if hasMarks {
            guard annotationOverlay(rect, width: width, height: height, canvas: canvas) else { return nil }
        }
        guard isBeautifyEnabled else { return canvas.makeImage() }
        guard let image = canvas.makeImage() else { return nil }
        return MicaSurface.beautifyHDR(image, prefs: config.beautifyPrefs, space: colorSpace)
    }

    // Recover the linear RGB operation from the opaque shared rasterizer.
    // Sampling tools replace every covered pixel, including flat or clipped highlights.
    @available(macOS 15, *)
    private func annotationOverlay(_ rect: RECT, width: Int, height: Int, canvas: CGContext) -> Bool {
        guard let black = OwnedImg(width: width, height: height),
              let white = OwnedImg(width: width, height: height) else { return false }
        let count = width * height
        memset(black.raw.px, 0, count * 4)
        memset(white.raw.px, 255, count * 4)
        DrawQueue.sync {
            black.withSurf(ox: rect.left, oy: rect.top) { dark in
                white.withSurf(ox: rect.left, oy: rect.top) { light in
                    renderer.replay(history.annotations, on: dark)
                    renderer.replay(history.annotations, on: light)
                }
            }
        }
        let samplers = history.annotations.filter { $0.raw.tool == T_MOSAIC || $0.raw.tool == T_LENS }
        if !samplers.isEmpty {
            guard let mask = OwnedImg(width: width, height: height) else { return false }
            memset(mask.raw.px, 0, count * 4)
            DrawQueue.sync {
                mask.withSurf(ox: rect.left, oy: rect.top) { mask in
                    for item in samplers {
                        let a = item.raw
                        if a.tool == T_MOSAIC && a.fill == MOSAIC_BRUSH {
                            guard let solid = OwnedImg(width: width, height: height) else {
                                d_fill(&mask, AnnotationRenderer.bounds(item), 0xffffff)
                                continue
                            }
                            memset(solid.raw.px, 255, count * 4)
                            solid.withSurf(ox: rect.left, oy: rect.top) {
                                d_mosaic_brush(&mask, &$0, a.pt, a.npt, a.size)
                            }
                            continue
                        }
                        d_fill(&mask, AnnotationRenderer.box(a), 0xffffff)
                    }
                }
            }
            for y in 0..<height {
                let offset = (Int(rect.top - canvasRect.top) + y) * Int(canvasRect.right - canvasRect.left)
                    + Int(rect.left - canvasRect.left)
                for x in 0..<width where mask.raw.px[y * width + x] != 0 {
                    let index = y * width + x
                    let pixel = committedImg.raw.px[offset + x] | 0xff000000
                    black.raw.px[index] = pixel
                    white.raw.px[index] = pixel
                }
            }
        }
        let linearSpace = CGColorSpace(name: CGColorSpace.extendedLinearSRGB)!
        guard let conversion = CGColorConversionInfo(src: colorSpace, dst: linearSpace) else { return false }
        let sourceInfo = CGBitmapInfo.byteOrder32Little.union(
            CGBitmapInfo(rawValue: CGImageAlphaInfo.premultipliedFirst.rawValue))
        let linearInfo = CGBitmapInfo.byteOrder16Little.union(.floatComponents).union(
            CGBitmapInfo(rawValue: CGImageAlphaInfo.premultipliedLast.rawValue))
        let sourceFormat = CGColorBufferFormat(version: 0, bitmapInfo: sourceInfo, bitsPerComponent: 8,
                                               bitsPerPixel: 32, bytesPerRow: width * 4)
        let linearFormat = CGColorBufferFormat(version: 0, bitmapInfo: linearInfo, bitsPerComponent: 16,
                                               bitsPerPixel: 64, bytesPerRow: width * 8)
        let stripHeight = min(16, height)
        var blackLinear = [SIMD4<Float16>](repeating: .zero, count: width * stripHeight)
        var whiteLinear = [SIMD4<Float16>](repeating: .zero, count: width * stripHeight)
        canvas.flush()
        let pixels = canvas.data!.assumingMemoryBound(to: SIMD4<Float16>.self)
        for row in stride(from: 0, to: height, by: stripHeight) {
            let rows = min(stripHeight, height - row)
            let blackConverted = blackLinear.withUnsafeMutableBytes { destination in
                conversion.convert(width: width, height: rows, to: destination.baseAddress!, format: linearFormat,
                                   from: UnsafeRawPointer(black.raw.px.advanced(by: row * width)),
                                   format: sourceFormat, options: nil)
            }
            guard blackConverted else { return false }
            let whiteConverted = whiteLinear.withUnsafeMutableBytes { destination in
                conversion.convert(width: width, height: rows, to: destination.baseAddress!, format: linearFormat,
                                   from: UnsafeRawPointer(white.raw.px.advanced(by: row * width)),
                                   format: sourceFormat, options: nil)
            }
            guard whiteConverted else { return false }
            for index in 0..<(width * rows) {
                let dark = blackLinear[index]
                let light = whiteLinear[index]
                let source = pixels[row * width + index]
                let redGain = max(0, Float(light.x) - Float(dark.x))
                let greenGain = max(0, Float(light.y) - Float(dark.y))
                let blueGain = max(0, Float(light.z) - Float(dark.z))
                pixels[row * width + index] = SIMD4(
                    Float16(Float(source.x) * redGain + Float(dark.x)),
                    Float16(Float(source.y) * greenGain + Float(dark.y)),
                    Float16(Float(source.z) * blueGain + Float(dark.z)),
                    source.w)
            }
        }
        canvas.flush()
        return true
    }

    func exportImage() -> CGImage? {
        let rect = selectionRect
        let cropped: OwnedImg
        if rect.left == canvasRect.left && rect.top == canvasRect.top &&
            rect.right == canvasRect.right && rect.bottom == canvasRect.bottom {
            cropped = committedImg
        } else {
            guard let output = OwnedImg(width: Int(rect.right - rect.left), height: Int(rect.bottom - rect.top))
            else { return nil }
            DrawQueue.sync {
                committedImg.withSurf(ox: canvasRect.left, oy: canvasRect.top) { source in
                    output.withSurf(ox: rect.left, oy: rect.top) { MicaSurface.copy(rect, from: source, to: $0) }
                }
            }
            cropped = output
        }
        if isBeautifyEnabled {
            var prefs = config.beautifyPrefs
            prefs.enabled = true
            return MicaSurface.applyBeautify(to: cropped, prefs: prefs, colorSpace: colorSpace)
        }
        return MicaSurface.makeCGImage(from: cropped, colorSpace: colorSpace)
    }

    func teardown() {
        ocrPanel?.onClose = nil
        ocrPanel?.close()
        ocrPanel = nil
        stopClock()
        if let view = textEditor {
            textEditor = nil
            view.removeFromSuperview()
            onTextEditingChanged?(false)
        }
        active = nil
        picked = nil
        grab = nil
        quick = nil
        penCursor = nil
        desktop = nil
        onAction = nil
        onTextEditingChanged = nil
        onControlsLayout = nil
        samples.removeAll(keepingCapacity: false)
        holes.removeAll(keepingCapacity: false)
        toolbar.reloadForRemoval()
        toolbar.removeFromSuperview()
        CATransaction.begin()
        CATransaction.setDisableActions(true)
        for preview in previews {
            preview.layer.contents = nil
            preview.layer.removeFromSuperlayer()
        }
        CATransaction.commit()
        previews.removeAll()
        ioSurface?.setPurgeable(.purgeableVolatile, oldState: nil)
        ioSurface = nil
        DrawQueue.sync { DrawQueue.releaseScratch() }
    }
}
