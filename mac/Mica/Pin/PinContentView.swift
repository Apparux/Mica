import AppKit
import Carbon
import QuartzCore

private final class PinHUDContainerView: NSView {
    override var isFlipped: Bool { true }
    override func hitTest(_ point: NSPoint) -> NSView? { nil }
}

@MainActor final class PinContentView: NSView {
    weak var controller: PinWindowController?
    let imageLayer = CALayer()
    let borderLayer = CALayer()
    private(set) var textHighlight: CAShapeLayer?
    private var selectingText = false
    var isSelectingText: Bool { selectingText || controller?.liveText.hasSelection == true }
    private let hudContainer = PinHUDContainerView()
    private let hudField = NSTextField(labelWithString: "")
    private var hudWorkItem: DispatchWorkItem?
    private var tracking: NSTrackingArea?

    private(set) var isHovered = false
    private(set) var isDragging = false
    private var didMovePin = false
    private var resizeEdges: AnnotationEdges = []
    private var dragStartScreenPt = CGPoint.zero
    private var dragStartFrame = CGRect.zero
    private var opacityWheelRemainder: CGFloat = 0

    override var isFlipped: Bool { true }
    override var acceptsFirstResponder: Bool { true }
    override func acceptsFirstMouse(for event: NSEvent?) -> Bool { true }

    var currentHUDText: String? {
        hudContainer.isHidden ? nil : hudField.stringValue
    }

    var hudOverlayView: NSView { hudContainer }

    override init(frame frameRect: NSRect) {
        super.init(frame: frameRect)
        wantsLayer = true
        guard let root = layer else { return }
        root.masksToBounds = true

        imageLayer.frame = bounds
        imageLayer.contentsGravity = .resize
        imageLayer.magnificationFilter = .nearest
        imageLayer.minificationFilter = .nearest
        root.addSublayer(imageLayer)

        borderLayer.frame = bounds
        borderLayer.zPosition = 10
        root.addSublayer(borderLayer)

        hudContainer.wantsLayer = true
        hudContainer.isHidden = true
        hudContainer.layer?.zPosition = 20
        hudContainer.layer?.backgroundColor = CGColor(srgbRed: 0x0F / 255.0, green: 0x17 / 255.0,
                                                      blue: 0x2A / 255.0, alpha: 244.0 / 255.0)
        hudContainer.layer?.borderColor = CGColor(srgbRed: 0x33 / 255.0, green: 0x41 / 255.0,
                                                  blue: 0x55 / 255.0, alpha: 220.0 / 255.0)
        hudContainer.layer?.borderWidth = 1.0
        AccessibilityStyle.applyChromeContrast(to: hudContainer, cornerRadius: 6, dark: true)
        setAccessibilityElement(true)
        setAccessibilityRole(.image)

        hudField.textColor = NSColor(srgbRed: 0xF8 / 255.0, green: 0xFA / 255.0, blue: 0xFC / 255.0, alpha: 1.0)
        hudField.alignment = .center
        hudField.lineBreakMode = .byTruncatingTail
        hudContainer.addSubview(hudField)
        addSubview(hudContainer)
    }

    required init?(coder: NSCoder) { fatalError() }

    override func updateTrackingAreas() {
        super.updateTrackingAreas()
        if let tracking {
            removeTrackingArea(tracking)
            self.tracking = nil
        }
        guard window?.ignoresMouseEvents != true else { return }
        let area = NSTrackingArea(
            rect: .zero,
            options: [.mouseEnteredAndExited, .mouseMoved, .cursorUpdate, .activeAlways, .inVisibleRect],
            owner: self,
            userInfo: nil
        )
        addTrackingArea(area)
        tracking = area
    }

    override func layout() {
        super.layout()
        CATransaction.begin()
        CATransaction.setDisableActions(true)
        imageLayer.frame = bounds
        borderLayer.frame = bounds
        refreshHighlight()
        controller?.editorController?.syncCanvasTransform()
        if !hudContainer.isHidden { layoutHUD() }
        CATransaction.commit()
    }

    override func viewDidChangeEffectiveAppearance() {
        super.viewDidChangeEffectiveAppearance()
        controller?.syncChrome()
    }

    func flashHUD(_ text: String) {
        hudWorkItem?.cancel()
        let ascii = text.allSatisfy(\.isASCII)
        hudField.font = ascii
            ? .monospacedDigitSystemFont(ofSize: 11.5, weight: .semibold)
            : .systemFont(ofSize: 11.5, weight: .semibold)
        hudField.stringValue = text
        CATransaction.begin()
        CATransaction.setDisableActions(true)
        layoutHUD()
        hudContainer.isHidden = false
        CATransaction.commit()
        let work = DispatchWorkItem { [weak self] in
            self?.hudContainer.isHidden = true
        }
        hudWorkItem = work
        DispatchQueue.main.asyncAfter(deadline: .now() + .milliseconds(900), execute: work)
    }

    func hideHUD() {
        hudWorkItem?.cancel()
        hudWorkItem = nil
        hudContainer.isHidden = true
    }

    func clearHUDAndTearDown() {
        hideHUD()
        resetPointerState()
        CATransaction.begin()
        CATransaction.setDisableActions(true)
        imageLayer.setEDR(false)
        imageLayer.contents = nil
        CATransaction.commit()
    }

    func resetPointerState() {
        selectingText = false
        guard isHovered || isDragging else { return }
        isHovered = false
        isDragging = false
        resizeEdges = []
        controller?.syncChrome()
    }

    override func accessibilityLabel() -> String? {
        guard let controller else { return nil }
        let size = "\(controller.img.raw.w) × \(controller.img.raw.h)"
        let zoom = "\(Int((controller.zoom * 100).rounded()))%"
        let through = L10n.tr(controller.isClickThrough ? "PIN_THROUGH_ON" : "PIN_THROUGH_OFF")
        return [L10n.tr("SC_G_PIN"), size, zoom, through].joined(separator: ", ")
    }

    func updateBorder(color: CGColor?, scale: CGFloat, clickThrough: Bool) {
        if clickThrough {
            borderLayer.borderWidth = AccessibilityStyle.increaseContrast ? 2.5 : 1.5
            borderLayer.borderColor = CGColor(srgbRed: 245 / 255.0, green: 158 / 255.0,
                                              blue: 11 / 255.0, alpha: 1)
            return
        }
        borderLayer.borderWidth = color == nil ? 0 : (AccessibilityStyle.increaseContrast ? 1.5 : 1 / scale)
        borderLayer.borderColor = color
    }

    private func layoutHUD() {
        let size = hudField.intrinsicContentSize
        let textW = ceil(size.width), textH = ceil(size.height)
        let padX: CGFloat = 10, padY: CGFloat = 4
        let cw = max(1, bounds.width), ch = max(1, bounds.height)
        let pw = min(cw, textW + padX * 2)
        let ph = min(ch, textH + padY * 2)
        let x0 = (pw + 16 <= cw) ? 8 : max(0, floor((cw - pw) / 2))
        let y0 = (ph + 16 <= ch) ? 8 : max(0, floor((ch - ph) / 2))
        hudContainer.frame = CGRect(x: x0, y: y0, width: pw, height: ph)
        hudContainer.layer?.cornerRadius = min(6, min(pw, ph) * 0.5)
        let fieldW = min(textW, max(0, pw - 4))
        hudField.frame = CGRect(x: floor((pw - fieldW) / 2), y: floor((ph - textH) / 2),
                                width: fieldW, height: textH)
    }

    func edges(at point: CGPoint) -> AnnotationEdges {
        if controller?.isCollapsed == true { return [] }
        let w = bounds.width, h = bounds.height
        let bx = min(6.0, max(0, (w - 8.0) / 2.0))
        let by = min(6.0, max(0, (h - 8.0) / 2.0))
        let cx = min(12.0, max(0, (w - 8.0) / 2.0))
        let cy = min(12.0, max(0, (h - 8.0) / 2.0))
        var result: AnnotationEdges = []
        if bx > 0 {
            if point.x < bx { result.insert(.left) }
            else if point.x >= w - bx { result.insert(.right) }
        }
        if by > 0 {
            if point.y < by { result.insert(.top) }
            else if point.y >= h - by { result.insert(.bottom) }
        }
        if !result.intersection([.left, .right]).isEmpty && result.intersection([.top, .bottom]).isEmpty && cy > 0 {
            if point.y < cy { result.insert(.top) }
            else if point.y >= h - cy { result.insert(.bottom) }
        } else if !result.intersection([.top, .bottom]).isEmpty && result.intersection([.left, .right]).isEmpty && cx > 0 {
            if point.x < cx { result.insert(.left) }
            else if point.x >= w - cx { result.insert(.right) }
        }
        return result
    }

    private func imagePoint(_ local: CGPoint) -> CGPoint {
        let img = controller!.img.raw
        return CGPoint(x: local.x * CGFloat(img.w) / bounds.width, y: local.y * CGFloat(img.h) / bounds.height)
    }

    func refreshHighlight() {
        guard let liveText = controller?.liveText, liveText.hasSelection else {
            textHighlight?.removeFromSuperlayer()
            textHighlight = nil
            return
        }
        let highlight = liveText.highlight(textHighlight, frame: bounds, scale: imageLayer.contentsScale)
        if textHighlight == nil { layer?.insertSublayer(highlight, above: imageLayer) }
        textHighlight = highlight
    }

    @discardableResult
    func clearTextSelection() -> Bool {
        guard selectingText || controller?.liveText.hasSelection == true else { return false }
        selectingText = false
        controller?.liveText.clearSelection()
        refreshHighlight()
        return true
    }

    override func selectAll(_ sender: Any?) {
        guard controller?.isCollapsed == false, OcrConfig.shared.pinLiveText else { return }
        selectingText = false
        controller?.liveText.selectAll()
        refreshHighlight()
    }

    func refreshCursor() {
        if let editor = controller?.editorController {
            editor.refreshCursorAtCurrentMouse()
            return
        }
        guard isHovered, let window else { return }
        updateCursor(for: convert(window.mouseLocationOutsideOfEventStream, from: nil))
    }

    override func flagsChanged(with event: NSEvent) { refreshCursor() }

    private func updateCursor(for point: CGPoint, flags: NSEvent.ModifierFlags = NSEvent.modifierFlags) {
        if isDragging {
            (resizeEdges.isEmpty ? NSCursor.closedHand : resizeEdges.cursor).set()
            return
        }
        let edges = edges(at: point)
        if edges.isEmpty, controller?.isCollapsed == false, !flags.contains(.option), OcrConfig.shared.pinLiveText,
           controller?.liveText.hit(imagePoint(point)) == true {
            NSCursor.iBeam.set()
            return
        }
        edges.cursor.set()
    }

    override func cursorUpdate(with event: NSEvent) {
        if let editor = controller?.editorController {
            editor.updateCursor(with: event)
            return
        }
        updateCursor(for: convert(event.locationInWindow, from: nil), flags: event.modifierFlags)
    }

    override func mouseEntered(with event: NSEvent) {
        isHovered = true
        controller?.syncChrome()
        if let editor = controller?.editorController {
            editor.updateCursor(with: event)
            return
        }
        updateCursor(for: convert(event.locationInWindow, from: nil), flags: event.modifierFlags)
    }

    override func mouseMoved(with event: NSEvent) {
        if !isHovered {
            isHovered = true
            controller?.syncChrome()
        }
        if let editor = controller?.editorController {
            editor.updateCursor(with: event)
            return
        }
        updateCursor(for: convert(event.locationInWindow, from: nil), flags: event.modifierFlags)
    }

    override func mouseExited(with event: NSEvent) {
        isHovered = false
        if !isDragging {
            controller?.syncChrome()
            NSCursor.arrow.set()
        }
    }

    override func mouseDown(with event: NSEvent) {
        if let editor = controller?.editorController {
            editor.handleMouse(event)
            return
        }
        guard let controller, let window else { return }
        window.makeKey()
        controller.stopWheelAnimation()
        if event.clickCount == 2, event.modifierFlags.contains(.shift) {
            controller.toggleThumbnail()
            return
        }
        let local = convert(event.locationInWindow, from: nil)
        resizeEdges = edges(at: local)
        if !controller.isCollapsed, resizeEdges.isEmpty, !event.modifierFlags.contains(.option), OcrConfig.shared.pinLiveText,
           controller.liveText.beginSelection(at: imagePoint(local), word: event.clickCount == 2) {
            selectingText = event.clickCount != 2
            refreshHighlight()
            NSCursor.iBeam.set()
            return
        }
        if event.clickCount == 2 {
            controller.closePin()
            return
        }
        if resizeEdges.isEmpty { clearTextSelection() }
        isDragging = true
        didMovePin = false
        dragStartScreenPt = window.convertPoint(toScreen: event.locationInWindow)
        dragStartFrame = controller.imageFrame
        controller.syncChrome()
        updateCursor(for: local)
    }

    override func mouseDragged(with event: NSEvent) {
        if let editor = controller?.editorController {
            editor.handleMouse(event)
            return
        }
        if selectingText {
            let local = convert(event.locationInWindow, from: nil)
            controller?.liveText.extendSelection(to: imagePoint(local))
            refreshHighlight()
            return
        }
        guard isDragging, let controller, let window else { return }
        let current = window.convertPoint(toScreen: event.locationInWindow)
        let dx = current.x - dragStartScreenPt.x
        let dy = current.y - dragStartScreenPt.y
        didMovePin = didMovePin || hypot(dx, dy) >= 4
        if resizeEdges.isEmpty {
            controller.setImageFrame(dragStartFrame.offsetBy(dx: dx, dy: dy), display: false)
        } else {
            controller.dragEdgeResize(edges: resizeEdges, startFrame: dragStartFrame, dx: dx, dy: dy)
        }
    }

    override func mouseUp(with event: NSEvent) {
        if let editor = controller?.editorController {
            editor.handleMouse(event)
            return
        }
        if selectingText {
            mouseDragged(with: event)
            selectingText = false
            return
        }
        guard isDragging, let controller else { return }
        let wasResizing = !resizeEdges.isEmpty
        isDragging = false
        resizeEdges = []
        if wasResizing {
            controller.settleZoomNow()
        }
        if let window {
            if !wasResizing && didMovePin {
                controller.manager?.didDragPin(controller, to: window.convertPoint(toScreen: event.locationInWindow))
                if controller.isClosed { return }
            }
            let local = convert(event.locationInWindow, from: nil)
            isHovered = bounds.contains(local)
            if isHovered { updateCursor(for: local) } else { NSCursor.arrow.set() }
        }
        controller.syncChrome()
    }

    override func rightMouseDown(with event: NSEvent) {
        if let editor = controller?.editorController {
            editor.handleMouse(event)
            return
        }
        guard let controller, let window else { return }
        window.makeKey()
        controller.stopWheelAndSettle()
        let menu = controller.buildContextMenu()
        NSMenu.popUpContextMenu(menu, with: event, for: self)
    }

    override func scrollWheel(with event: NSEvent) {
        if let editor = controller?.editorController {
            editor.handleMouse(event)
            return
        }
        guard let controller, let window else { return }
        let delta = event.scrollingDeltaY
        guard delta != 0 else { return }

        let modifiers = event.modifierFlags.intersection([.command, .control, .option])
        if !modifiers.intersection([.command, .control]).isEmpty && !modifiers.contains(.option) {
            guard event.momentumPhase.isEmpty else { return }
            if event.hasPreciseScrollingDeltas {
                opacityWheelRemainder += delta / 12.0
                let steps = Int(opacityWheelRemainder)
                guard steps != 0 else { return }
                opacityWheelRemainder -= CGFloat(steps)
                controller.stepOpacity(by: steps * 10)
            } else {
                opacityWheelRemainder = 0
                controller.stepOpacity(by: delta > 0 ? 10 : -10)
            }
            return
        }

        opacityWheelRemainder = 0
        let anchor = window.convertPoint(toScreen: event.locationInWindow)
        if event.hasPreciseScrollingDeltas {
            let units = Int32((delta * 8.0).rounded())
            guard units != 0 else { return }
            controller.wheelZoom(deltaUnits: units, anchorScreenPt: anchor, precise: true)
        } else {
            let raw = Int32((delta * 120.0).rounded())
            let units = raw != 0 ? raw : (delta > 0 ? 120 : -120)
            controller.wheelZoom(deltaUnits: units, anchorScreenPt: anchor, precise: false)
        }
    }

    override func magnify(with event: NSEvent) {
        if controller?.isEditing == true { return }
        guard let controller, let window else { return }
        let anchor = window.convertPoint(toScreen: event.locationInWindow)
        switch event.phase {
        case .began:
            controller.beginPinch(anchorScreenPt: anchor)
        case .changed:
            if !controller.isPinching {
                controller.beginPinch(anchorScreenPt: anchor)
            }
            controller.updatePinch(magnification: event.magnification)
        case .ended, .cancelled:
            controller.endPinch()
        default:
            if event.magnification != 0 {
                if !controller.isPinching { controller.beginPinch(anchorScreenPt: anchor) }
                controller.updatePinch(magnification: event.magnification)
                controller.endPinch()
            }
        }
    }

    @objc func copy(_ sender: Any?) {
        if let editor = controller?.editorController {
            editor.copyAndWriteBack()
            return
        }
        controller?.copyCurrentSelection()
    }

    override func cancelOperation(_ sender: Any?) {
        if let editor = controller?.editorController {
            editor.requestExit()
            return
        }
        controller?.escape()
    }

    override func keyDown(with event: NSEvent) {
        if controller?.handleKeyDown(event) == true { return }
        super.keyDown(with: event)
    }
}
