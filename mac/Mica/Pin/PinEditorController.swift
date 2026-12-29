import AppKit
import Carbon
import MicaCore
import QuartzCore

final class PinToolbarPanel: NSPanel {
    override var canBecomeKey: Bool { false }
    override var canBecomeMain: Bool { false }

    override func constrainFrameRect(_ frameRect: NSRect, to screen: NSScreen?) -> NSRect {
        frameRect
    }
}

@MainActor final class PinEditorController: NSObject {
    final class EditorCanvasView: NSView {
        weak var owner: PinEditorController?

        override var isFlipped: Bool { true }
        override var acceptsFirstResponder: Bool { true }
        override func acceptsFirstMouse(for event: NSEvent?) -> Bool { true }

        override func flagsChanged(with event: NSEvent) { owner?.refreshCursorAtCurrentMouse() }
        override func cursorUpdate(with event: NSEvent) { owner?.updateCursor(with: event) }
        override func mouseEntered(with event: NSEvent) { owner?.updateCursor(with: event) }
        override func mouseMoved(with event: NSEvent) { owner?.updateCursor(with: event) }
        override func mouseDown(with event: NSEvent) { owner?.handleMouse(event) }
        override func mouseDragged(with event: NSEvent) { owner?.handleMouse(event) }
        override func mouseUp(with event: NSEvent) { owner?.handleMouse(event) }
        override func rightMouseDown(with event: NSEvent) { owner?.handleMouse(event) }
        override func rightMouseDragged(with event: NSEvent) { owner?.handleMouse(event) }
        override func rightMouseUp(with event: NSEvent) { owner?.handleMouse(event) }
        override func scrollWheel(with event: NSEvent) { owner?.handleMouse(event) }

        override func cancelOperation(_ sender: Any?) {
            owner?.requestExit()
        }

        override func keyDown(with event: NSEvent) {
            if owner?.handleKeyDown(event) == true { return }
            super.keyDown(with: event)
        }
    }

    final class ToolbarHostView: NSView {
        override var isFlipped: Bool { true }
        override func acceptsFirstMouse(for event: NSEvent?) -> Bool { true }

        override func hitTest(_ point: NSPoint) -> NSView? {
            let hit = super.hitTest(point)
            return hit === self ? nil : hit
        }
    }

    weak var pin: PinWindowController?
    private weak var manager: PinManager?
    let editor: AnnotationSessionControlling
    let toolbarPanel: PinToolbarPanel
    let toolbarHostView: ToolbarHostView
    let canvasView: EditorCanvasView
    let previewContainerLayer = CALayer()
    let previewLayer = CALayer()

    private let colorSpace: CGColorSpace
    private let originScale: CGFloat
    private let unscaledPtSize: CGSize
    private var savedFrame: CGRect
    private let savedZoom: Float
    private var currentScreenFrame = CGRect.zero
    private var isModalActive = false
    private var isTornDown = false
    private(set) var privacyTask: Task<Void, Never>?

    init(pin: PinWindowController, editor: AnnotationSessionControlling) {
        self.pin = pin
        self.manager = pin.manager
        self.editor = editor
        self.colorSpace = pin.colorSpace
        self.originScale = pin.originScale
        self.savedFrame = pin.panel.frame
        self.savedZoom = pin.zoom
        let ptW = CGFloat(pin.img.raw.w) / pin.originScale
        let ptH = CGFloat(pin.img.raw.h) / pin.originScale
        self.unscaledPtSize = CGSize(width: max(1, ptW), height: max(1, ptH))

        self.canvasView = EditorCanvasView(frame: pin.contentView.bounds)
        self.toolbarHostView = ToolbarHostView(frame: .zero)
        let panel = PinToolbarPanel(contentRect: CGRect(x: 0, y: 0, width: 1, height: 1),
                                    styleMask: [.borderless, .nonactivatingPanel],
                                    backing: .buffered, defer: false)
        panel.becomesKeyOnlyIfNeeded = true
        panel.collectionBehavior = [.canJoinAllSpaces, .fullScreenAuxiliary]
        panel.hidesOnDeactivate = false
        panel.isOpaque = false
        panel.backgroundColor = .clear
        panel.hasShadow = true
        panel.animationBehavior = .none
        panel.isReleasedWhenClosed = false
        panel.level = pin.panel.level
        if let nsSpace = NSColorSpace(cgColorSpace: pin.colorSpace) {
            panel.colorSpace = nsSpace
        }
        panel.contentView = toolbarHostView
        self.toolbarPanel = panel

        super.init()
        canvasView.owner = self
        editor.pictureCanvas = canvasView
        editor.markerText = pin.liveText
        canvasView.wantsLayer = true
        canvasView.layer?.backgroundColor = nil

        editor.onControlsLayout = { [weak self] controls in
            self?.applyControlsLayout(controls)
        }
        editor.onTextEditingChanged = { [weak self] editing in
            if editing {
                self?.cancelPrivacy()
                return
            }
            guard let self, let pin = self.pin, !pin.isClosed else { return }
            if pin.panel.isKeyWindow {
                pin.panel.makeFirstResponder(self.canvasView)
            }
        }
        editor.onAction = { [weak self] action in
            guard let self else { return }
            switch action {
            case .copy:
                self.commitAndWriteBack()
            case .save:
                self.saveAndWriteBack()
            case .exit:
                self.requestExit()
            case .toolChanged:
                self.pin?.syncLiveText()
                self.refreshCursorAtCurrentMouse()
            case .cursorChanged:
                self.refreshCursorAtCurrentMouse()
            case .privacy:
                self.redact()
            case .ocrPanel:
                self.toggleOcr()
            case .ocrCopy, .pin, .sample, .canvasFailed, .selection:
                break
            }
        }
    }

    private var canRedact: Bool { !isTornDown && !isModalActive && !editor.isDrawing }

    private func cancelPrivacy() {
        privacyTask?.cancel()
        privacyTask = nil
    }

    private func redact() {
        guard canRedact, let detect = manager?.detectPrivacy, let pin, editor.commitTextEdit() else { return }
        editor.ocrPanel?.close()
        cancelPrivacy()
        privacyTask = Task { [weak self, image = pin.img, colorSpace] in
            let masks = try? await detect(image, colorSpace)
            guard !Task.isCancelled, let self, let pin = self.pin else { return }
            self.privacyTask = nil
            guard self.canRedact, !self.editor.isEditingText else { return }
            let key = self.editor.applyPrivacy(masks)
            self.manager?.showToast?(key, pin.panel.frame)
        }
    }

    private func toggleOcr() {
        if let panel = editor.ocrPanel {
            panel.close()
            return
        }
        guard let pin, let panel = editor.makeOcrPanel?() else { return }
        editor.ocrPanel = panel
        pin.syncLiveText()
        panel.onClose = { [weak self] _ in
            self?.editor.ocrPanel = nil
            self?.pin?.syncLiveText()
            self?.restoreFocus()
        }
        panel.show(editor.exportOwnedImage(), space: colorSpace, beside: pin.panel.frame,
                   pasteboard: manager?.pasteboard ?? .general, direct: false)
    }

    func mount() {
        guard let pin else { return }
        CATransaction.begin()
        CATransaction.setDisableActions(true)
        syncCanvasTransform()
        previewContainerLayer.addSublayer(previewLayer)
        pin.contentView.layer?.insertSublayer(previewContainerLayer, above: pin.contentView.imageLayer)
        pin.contentView.imageLayer.isHidden = true
        pin.contentView.addSubview(canvasView, positioned: .below, relativeTo: pin.contentView.hudOverlayView)
        repositionToolbar()
        CATransaction.commit()

        attachChildToolbarIfNeeded()
        NotificationCenter.default.addObserver(self, selector: #selector(pinDidMoveOrChangeScreen),
                                               name: NSWindow.didMoveNotification, object: pin.panel)
        NotificationCenter.default.addObserver(self, selector: #selector(pinDidMoveOrChangeScreen),
                                               name: NSApplication.didChangeScreenParametersNotification, object: nil)
    }

    func syncCanvasTransform() {
        guard let pin, !pin.isClosed else { return }
        let bounds = pin.contentView.bounds
        canvasView.frame = bounds
        canvasView.setBoundsSize(unscaledPtSize)

        let sx = bounds.width / unscaledPtSize.width
        let sy = bounds.height / unscaledPtSize.height
        previewContainerLayer.anchorPoint = .zero
        previewContainerLayer.position = .zero
        previewContainerLayer.bounds = CGRect(origin: .zero, size: unscaledPtSize)
        previewContainerLayer.sublayerTransform = CATransform3DMakeScale(sx, sy, 1)
    }

    func syncToolbarLevel() {
        guard !isTornDown, let pin, !pin.isClosed else { return }
        toolbarPanel.level = pin.panel.level
        attachChildToolbarIfNeeded()
    }

    func attachChildToolbarIfNeeded() {
        guard !isTornDown, let pin, !pin.isClosed, pin.panel.isVisible else { return }
        if toolbarPanel.parent !== pin.panel {
            pin.panel.addChildWindow(toolbarPanel, ordered: .above)
        }
        toolbarPanel.orderFrontRegardless()
    }

    @objc private func pinDidMoveOrChangeScreen(_ note: Notification) {
        guard !isTornDown, let pin, !pin.isClosed else { return }
        savedFrame = pin.panel.frame
        repositionToolbar()
    }

    func repositionToolbar(safeTopOverride: CGFloat? = nil) {
        guard !isTornDown else { return }
        let pinFrame = pin?.panel.frame ?? savedFrame
        let screens = NSScreen.screens
        let center = CGPoint(x: pinFrame.midX, y: pinFrame.midY)
        guard let screen = DisplayGeometry.screenUnderPoint(center, in: screens) else { return }
        let visible = screen.visibleFrame
        let top = screen.frame.maxY - (safeTopOverride ?? screen.safeAreaInsets.top)
        currentScreenFrame = CGRect(x: visible.minX, y: visible.minY, width: visible.width,
                                    height: min(visible.maxY, top) - visible.minY)
        let pinRectInScreenTopLeft = CGRect(
            x: pinFrame.minX - currentScreenFrame.minX,
            y: currentScreenFrame.maxY - pinFrame.maxY,
            width: pinFrame.width,
            height: pinFrame.height
        )

        toolbarHostView.frame = CGRect(origin: .zero, size: currentScreenFrame.size)
        editor.mount(layer: previewLayer, controlsIn: toolbarHostView,
                     selection: pinRectInScreenTopLeft, label: .null, safeTop: 0)
    }

    private func applyControlsLayout(_ controls: CGRect) {
        guard !isTornDown, !controls.isNull, !controls.isEmpty, currentScreenFrame.width > 0 else { return }
        guard let toolbarView = toolbarHostView.subviews.first else { return }
        let panelFrame = CGRect(
            x: currentScreenFrame.minX + controls.minX,
            y: currentScreenFrame.maxY - controls.maxY,
            width: controls.width,
            height: controls.height
        )
        toolbarView.frame = CGRect(
            x: -controls.minX,
            y: -controls.minY,
            width: currentScreenFrame.width,
            height: currentScreenFrame.height
        )
        toolbarHostView.setFrameSize(controls.size)
        if toolbarPanel.frame != panelFrame {
            toolbarPanel.setFrame(panelFrame, display: false)
            toolbarPanel.invalidateShadow()
        }
    }

    // MARK: - Input Routing (Zoom-Independent Image Pixel Space)

    private func canvasPoint(for event: NSEvent) -> CGPoint {
        canvasView.convert(event.locationInWindow, from: nil)
    }

    func updateCursor(with event: NSEvent) {
        guard !isTornDown, !isModalActive else { return }
        let pt = canvasPoint(for: event)
        editor.cursor(at: pt, flags: event.modifierFlags, edges: []).set()
    }

    func refreshCursorAtCurrentMouse() {
        guard !isTornDown, !isModalActive, let pin, !pin.isClosed, pin.panel.isVisible else { return }
        let inWindow = pin.panel.convertPoint(fromScreen: NSEvent.mouseLocation)
        let pt = canvasView.convert(inWindow, from: nil)
        guard canvasView.bounds.contains(pt) else { return }
        editor.cursor(at: pt, flags: NSEvent.modifierFlags, edges: []).set()
    }

    func handleMouse(_ event: NSEvent) {
        guard !isTornDown, !isModalActive else { return }
        if event.type == .leftMouseDown || event.type == .rightMouseDown {
            pin?.panel.makeKey()
        }
        let pt = canvasPoint(for: event)
        switch event.type {
        case .leftMouseDown:
            if editor.handle(event, at: pt, edges: []) {
                if editor.isDrawing { cancelPrivacy() }
                return
            }
            if !editor.hasTool && !editor.hasSelection && canvasView.bounds.contains(pt) && event.clickCount == 2 {
                commitAndWriteBack()
            }
        case .leftMouseDragged:
            if editor.isDrawing {
                editor.handle(event, at: pt, edges: [])
            }
        case .leftMouseUp:
            if editor.isDrawing {
                editor.handle(event, at: pt, edges: [])
                editor.cursor(at: pt, flags: event.modifierFlags, edges: []).set()
            }
        case .rightMouseDown, .rightMouseDragged, .rightMouseUp, .scrollWheel:
            editor.handle(event, at: pt, edges: [])
        default:
            break
        }
    }

    func handleKeyDown(_ event: NSEvent) -> Bool {
        guard !isTornDown, !isModalActive, event.type == .keyDown else { return false }
        if editor.isEditingText {
            if Int(event.keyCode) == kVK_Escape {
                requestExit()
                return true
            }
            return editor.keyDown(event)
        }

        let code = Int(event.keyCode)
        let flags = event.modifierFlags.intersection([.command, .control, .option, .shift])

        if code == kVK_Escape && flags.isEmpty {
            requestExit()
            return true
        }
        if editor.isDrawing {
            return true
        }
        if editor.keyDown(event) {
            return true
        }

        if (code == kVK_Return || code == kVK_ANSI_KeypadEnter) && flags.isEmpty {
            commitAndWriteBack()
            return true
        }
        if code == kVK_Space && flags.isEmpty {
            return true
        }

        if flags == .command || flags == .control {
            let toolKeys = [kVK_ANSI_1, kVK_ANSI_2, kVK_ANSI_3, kVK_ANSI_4, kVK_ANSI_5,
                            kVK_ANSI_6, kVK_ANSI_7, kVK_ANSI_8, kVK_ANSI_9]
            if let index = toolKeys.firstIndex(of: code) {
                if !event.isARepeat { editor.chooseTool(at: index) }
                return true
            }
            switch code {
            case kVK_ANSI_C:
                copyAndWriteBack()
                return true
            case kVK_ANSI_S:
                saveAndWriteBack()
                return true
            default:
                break
            }
        }
        return false
    }

    // MARK: - Commit, Copy+WriteBack, Save+WriteBack, Discard & Orphaned-Pin Fallback

    func commitAndWriteBack() {
        guard !isTornDown, !isModalActive, !editor.isDrawing else { return }
        guard let outImg = editor.exportOwnedImage() else {
            NSSound.beep()
            return
        }
        finishWriteBack(outImg, hudKey: nil)
    }

    func copyAndWriteBack() {
        guard !isTornDown, !isModalActive, !editor.isDrawing, !editor.isEditingText else { return }
        guard let outImg = editor.exportOwnedImage(),
              let cgImage = MicaSurface.makeCGImage(from: outImg, colorSpace: colorSpace) else {
            NSSound.beep()
            return
        }
        let pointSize = CGSize(width: CGFloat(outImg.raw.w) / originScale,
                               height: CGFloat(outImg.raw.h) / originScale)
        let board = manager?.pasteboard ?? .general
        do {
            try MicaSurface.copyToPasteboard(cgImage, pointSize: pointSize, to: board)
            finishWriteBack(outImg, hudKey: "PIN_COPIED")
        } catch {
            NSSound.beep()
        }
    }

    func saveAndWriteBack() {
        guard !isTornDown, !isModalActive, !editor.isDrawing, !editor.isEditingText,
              let saveHandler = manager?.onSave else { return }
        guard let outImg = editor.exportOwnedImage(),
              let cgImage = MicaSurface.makeCGImage(from: outImg, colorSpace: colorSpace) else {
            NSSound.beep()
            return
        }
        editor.ocrPanel?.close()
        let mid = CGPoint(x: savedFrame.midX, y: savedFrame.midY)
        let center = DisplayGeometry(screens: NSScreen.screens).toQuartz(AppKitPt(point: mid))
        cancelPrivacy()
        isModalActive = true
        defer { isModalActive = false }
        do {
            if try saveHandler(cgImage, center.point) {
                finishWriteBack(outImg, hudKey: "PIN_SAVED")
                return
            }
        } catch {
            pin?.contentView.flashHUD(L10n.tr("PIN_SAVE_FAILED"))
        }
        if pin == nil && editor.hasMarks {
            finishWriteBack(outImg, hudKey: nil)
            return
        }
        restoreFocus()
    }

    private func restoreFocus() {
        guard let pin, pin.panel.isVisible else { return }
        pin.panel.makeKeyAndOrderFront(nil)
        pin.panel.makeFirstResponder(canvasView)
    }

    func requestExit() {
        guard !isTornDown, !isModalActive else { return }
        if let panel = editor.ocrPanel {
            panel.close()
            return
        }
        if editor.isDrawing {
            editor.cancelStroke()
            return
        }
        if editor.isEditingText {
            (pin?.panel.firstResponder as? NSTextView)?.cancelOperation(nil)
            return
        }
        if editor.hasMarks && AppConfig.shared.defaults.bool(forKey: "exit_ask"),
           let confirmDiscard = manager?.onConfirmDiscard {
            cancelPrivacy()
            isModalActive = true
            let confirmed = confirmDiscard()
            isModalActive = false
            if !confirmed {
                if pin == nil, let image = editor.exportOwnedImage() {
                    finishWriteBack(image, hudKey: nil)
                }
                restoreFocus()
                return
            }
        }
        pin?.finishEditing()
    }

    private func finishWriteBack(_ image: OwnedImg, hudKey: String?) {
        if let pin, !pin.isClosed {
            pin.finishEditing(image: image, hudKey: hudKey)
            return
        }
        let replacement = manager?.addCapturePin(img: image, colorSpace: colorSpace, originScale: originScale,
                                                 frame: savedFrame, initialZoom: savedZoom)
        if let hudKey { replacement?.contentView.flashHUD(L10n.tr(hudKey)) }
    }

    func pinWillClose(preservingEdits: Bool) {
        if let pin { savedFrame = pin.panel.frame }
        if preservingEdits, !isModalActive, let image = editor.exportEditsOnClose() {
            finishWriteBack(image, hudKey: nil)
        }
        teardown()
    }

    func teardown() {
        guard !isTornDown else { return }
        isTornDown = true
        cancelPrivacy()
        NotificationCenter.default.removeObserver(self)
        if let pin {
            if toolbarPanel.parent === pin.panel {
                pin.panel.removeChildWindow(toolbarPanel)
            }
            pin.contentView.imageLayer.isHidden = false
        }
        canvasView.owner = nil
        canvasView.removeFromSuperview()
        editor.teardown()
        CATransaction.begin()
        CATransaction.setDisableActions(true)
        previewLayer.contents = nil
        previewLayer.removeFromSuperlayer()
        previewContainerLayer.removeFromSuperlayer()
        CATransaction.commit()
        toolbarPanel.orderOut(nil)
        toolbarPanel.close()
        toolbarPanel.contentView = nil
        pin = nil
    }
}
