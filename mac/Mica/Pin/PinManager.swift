import AppKit
import MicaCore

@MainActor final class PinManager: NSObject {
    private(set) var pins = [PinWindowController]()
    private var nextID = 0
    var pasteboard: NSPasteboard?
    var scanQr: QrScan?
    var detectPrivacy: PrivacyDetection?
    var showToast: ((String, CGRect) -> Void)?
    let makeLiveText: () -> LiveTextControlling
    var makeEditor: ((OwnedImg, CGColorSpace, CGFloat) -> AnnotationSessionControlling?)?
    var onSave: ((CGImage, CGPoint) throws -> Bool)?
    var onConfirmDiscard: (() -> Bool)?
    var onOpenPreferences: (() -> Void)?
    var onStateChanged: (() -> Void)?
    var onManualClose: ((CGImage) -> Void)?
    var onSendToShelf: ((CGImage) -> Bool)?
    var onDragEnded: ((PinWindowController, CGPoint) -> Void)?
    var throughHotkey: (() -> String?)?
    private(set) var throughHint: NSPanel?
    private var hintTimeout: DispatchWorkItem?
    private var recallMonitor: Any?

    var count: Int { pins.count }
    var hasClickThroughPins: Bool { pins.contains(where: \.isClickThrough) }

    var anyVisible: Bool {
        pins.contains { !$0.isClosed && $0.panel.isVisible }
    }

    var visibleWindowIDs: Set<CGWindowID> {
        Set(pins.compactMap { pin in
            guard !pin.isClosed, pin.panel.isVisible, pin.panel.windowNumber > 0 else { return nil }
            return CGWindowID(pin.panel.windowNumber)
        })
    }

    init(makeLiveText: @escaping () -> LiveTextControlling) {
        self.makeLiveText = makeLiveText
        super.init()
        _ = PinConfig.shared
        NotificationCenter.default.addObserver(self, selector: #selector(configDidChange(_:)),
                                               name: .micaConfigDidChange, object: nil)
        installRecallMonitor(enabled: PinConfig.shared.pinRecall)
    }

    deinit {
        if let recallMonitor { NSEvent.removeMonitor(recallMonitor) }
        NotificationCenter.default.removeObserver(self)
    }

    @objc private func configDidChange(_ note: Notification) {
        let key = note.userInfo?["key"] as? String
        if key == "qr_detect" {
            for pin in pins { pin.scanCodes() }
        }
        if key == "pin_live_text" {
            for pin in pins {
                pin.syncLiveText()
                pin.contentView.refreshCursor()
            }
        }
        if key == "pin_recall" { installRecallMonitor(enabled: PinConfig.shared.pinRecall) }
        if key == "pin_top" || key == "pin_frame" || key == "pin_border" || key == "pin_shadow" ||
            key == "pin_defaults" || key == "theme" {
            syncAllChrome()
        }
    }

    private func installRecallMonitor(enabled: Bool) {
        if let recallMonitor { NSEvent.removeMonitor(recallMonitor) }
        recallMonitor = nil
        guard enabled else { return }
        recallMonitor = NSEvent.addLocalMonitorForEvents(matching: .keyDown) { [weak self] event in
            guard let self,
                  let pin = self.pins.first(where: { $0.contentView.isHovered && !$0.panel.isKeyWindow }),
                  pin.handleRecallShortcut(event) else { return event }
            return nil
        }
    }

    @discardableResult
    func addCapturePin(img: OwnedImg, colorSpace: CGColorSpace, originScale: CGFloat,
                       frame: CGRect, initialZoom: Float = 1.0, makeKey: Bool = true,
                       text: PinTextHandoff? = nil, codes: [QrDecodedItem]? = nil,
                       sourceText: String? = nil, recordRecall: Bool = true) -> PinWindowController? {
        nextID += 1
        guard let controller = PinWindowController(id: nextID, img: img, colorSpace: colorSpace,
                                                   originScale: originScale, initialFrame: frame,
                                                   initialZoom: initialZoom, manager: self,
                                                   sourceText: sourceText) else {
            NSSound.beep()
            return nil
        }
        pins.append(controller)
        if recordRecall { PinRecallStore.shared.rememberCapturePin(controller) }
        if OcrConfig.shared.pinLiveText, let text, text.pixelSize == CGSize(width: Int(img.raw.w), height: Int(img.raw.h)) {
            controller.liveText.text = text
        }
        controller.scanCodes(seed: codes)
        controller.syncLiveText()
        controller.show(makeKey: makeKey)
        onStateChanged?()
        return controller
    }

    private func addFittedPin(_ image: OwnedImg, colorSpace: CGColorSpace, originScale: CGFloat,
                              at point: CGPoint, makeKey: Bool, sourceText: String? = nil) -> PinWindowController? {
        guard let screen = DisplayGeometry.screenUnderPoint(point, in: NSScreen.screens) else { return nil }
        let visible = screen.visibleFrame
        let baseWidth = CGFloat(image.raw.w) / originScale
        let baseHeight = CGFloat(image.raw.h) / originScale
        let fit = min(0.9 * visible.width / baseWidth, 0.9 * visible.height / baseHeight)
        let zoom: Float = fit < 1 ? DrawQueue.sync { zoom_limit(image.raw.w, image.raw.h, Float(fit)) } : 1
        let width = max(8, (baseWidth * CGFloat(zoom)).rounded())
        let height = max(8, (baseHeight * CGFloat(zoom)).rounded())
        let x = min(max((point.x - width / 2).rounded(), visible.minX), max(visible.minX, visible.maxX - width))
        let y = min(max((point.y - height / 2).rounded(), visible.minY), max(visible.minY, visible.maxY - height))
        return addCapturePin(img: image, colorSpace: colorSpace, originScale: originScale,
                             frame: CGRect(x: x, y: y, width: width, height: height), initialZoom: zoom,
                             makeKey: makeKey, sourceText: sourceText)
    }

    @discardableResult
    func addImage(_ image: CGImage, at point: CGPoint = NSEvent.mouseLocation) -> PinWindowController? {
        guard let converted = MicaSurface.copyToOwnedImg(image) else { return nil }
        return addFittedPin(converted.img, colorSpace: converted.colorSpace, originScale: 1, at: point, makeKey: true)
    }

    @discardableResult
    func pinFromPasteboard(_ board: NSPasteboard? = nil, cursor: CGPoint? = nil,
                           beepOnEmpty: Bool = true, makeKey: Bool = true) -> PinWindowController? {
        let source = board ?? pasteboard ?? .general
        let mouse = cursor ?? NSEvent.mouseLocation
        if let decoded = MicaSurface.decodePasteboardImage(from: source) {
            return addFittedPin(decoded.img, colorSpace: decoded.colorSpace, originScale: decoded.originScale,
                                at: mouse, makeKey: makeKey)
        }
        guard let text = source.string(forType: .string), !text.isEmpty, text.utf16.count <= 20_000,
              let screen = DisplayGeometry.screenUnderPoint(mouse, in: NSScreen.screens),
              let card = MicaSurface.makePinTextCard(text, maximumWidth: screen.visibleFrame.width * 0.7,
                                                     scale: max(2, screen.backingScaleFactor)) else {
            if beepOnEmpty { NSSound.beep() }
            return nil
        }
        return addFittedPin(card.img, colorSpace: card.colorSpace, originScale: card.originScale,
                            at: mouse, makeKey: makeKey, sourceText: text)
    }

    @discardableResult
    func mergePins(layout: Int32, at point: CGPoint = NSEvent.mouseLocation,
                   makeKey: Bool = true) -> PinWindowController? {
        let selected = pins.filter(\.includeInMerge)
        let sources = selected.count >= 2 ? selected : pins.filter { $0.panel.isVisible }
        guard sources.count >= 2 else { return nil }
        let geometry = DisplayGeometry(screens: NSScreen.screens)
        let space = sources.contains { $0.colorSpace.isWideGamutRGB }
            ? CGColorSpace(name: CGColorSpace.displayP3)! : sources[0].colorSpace
        var images = [OwnedImg]()
        var items = [PinMergeItem]()
        for pin in sources {
            let frame = geometry.toQuartz(pin.imageFrame)
            let source = pin.colorSpace == space ? pin.img : MicaSurface.copyToOwnedImg(pin.baseCGImage, in: space)
            guard let source else { return nil }
            images.append(source)
            items.append(PinMergeItem(x: Int32((frame.minX * 2).rounded()), y: Int32((frame.minY * 2).rounded()),
                                      w: source.raw.w, h: source.raw.h, pixels: source.raw.px, offset_x: 0, offset_y: 0))
        }
        let count = Int32(items.count)
        var width: Int32 = 0
        var height: Int32 = 0
        guard pin_merge_arrange(&items, count, layout, &width, &height),
              let merged = OwnedImg(width: Int(width), height: Int(height)),
              withExtendedLifetime(images, { pin_merge_render(merged.raw.px, width, height, items, count) })
        else { return nil }
        if sources.contains(where: { $0.hdrCGImage != nil }) {
            guard let canvas = MicaSurface.linearCanvas(Int(width), Int(height)) else { return nil }
            canvas.setFillColor(CGColor(gray: 1, alpha: 1))
            canvas.fill(CGRect(x: 0, y: 0, width: Int(width), height: Int(height)))
            let ordered = withExtendedLifetime(images) {
                items.map { item in images.firstIndex { $0.raw.px == item.pixels }! }
            }
            for (item, index) in zip(items, ordered) {
                let pin = sources[index]
                let rect = CGRect(x: Int(item.offset_x), y: Int(height - item.offset_y - item.h),
                                  width: Int(item.w), height: Int(item.h))
                canvas.draw(pin.hdrCGImage ?? pin.baseCGImage, in: rect)
            }
            guard let output = canvas.makeImage() else { return nil }
            merged.hdrCGImage = output
        }
        guard let result = addFittedPin(merged, colorSpace: space, originScale: 1, at: point, makeKey: makeKey)
        else { return nil }
        if selected.count >= 2 {
            for pin in selected { pin.includeInMerge = false }
        }
        return result
    }

    func toggleAllVisibility() {
        guard !pins.isEmpty else { return }
        if anyVisible {
            hideAll()
        } else {
            showAll()
        }
    }

    func hideAll() {
        guard !pins.isEmpty else { return }
        for pin in pins where !pin.isClosed {
            pin.contentView.resetPointerState()
            pin.stopWheelAndSettle()
            pin.editorController?.editor.prepareToHide()
            pin.panel.orderOut(nil)
        }
        onStateChanged?()
    }

    func showAll() {
        guard !pins.isEmpty else { return }
        for pin in pins where !pin.isClosed {
            pin.syncWindowLevel()
            pin.syncChrome()
            pin.panel.orderFrontRegardless()
            pin.editorController?.attachChildToolbarIfNeeded()
        }
        onStateChanged?()
    }

    func closeAll(preservingEdits: Bool = true) {
        let snapshot = pins
        for pin in snapshot {
            pin.closePin(preservingEdits: preservingEdits)
        }
    }

    func handleThroughHotkey() {
        if hasClickThroughPins {
            disableAllClickThrough()
            return
        }
        let number = NSWindow.windowNumber(at: NSEvent.mouseLocation, belowWindowWithWindowNumber: 0)
        let hit = pins.first { $0.panel.isVisible && $0.panel.windowNumber == number }
        let target = hit ?? pins.first { $0.panel.isVisible && $0.panel.isKeyWindow }
        target?.enableClickThrough()
    }

    func disableAllClickThrough() {
        dismissHint()
        for pin in pins where pin.isClickThrough { pin.disableClickThrough() }
        onStateChanged?()
    }

    private func dismissHint() {
        hintTimeout?.cancel()
        hintTimeout = nil
        throughHint?.close()
        throughHint = nil
    }

    func didEnableClickThrough(_ pin: PinWindowController) {
        onStateChanged?()
        dismissHint()
        let center = CGPoint(x: pin.imageFrame.midX, y: pin.imageFrame.midY)
        guard let screen = DisplayGeometry.screenUnderPoint(center, in: NSScreen.screens) else { return }
        let hint = throughHotkey?().map { L10n.format("MAC_PIN_THROUGH_HINT_BOTH", $0) }
            ?? L10n.tr("MAC_PIN_THROUGH_HINT_MENU")
        let title = NSTextField(labelWithString: L10n.tr("PIN_THROUGH_ON"))
        title.font = .systemFont(ofSize: 13, weight: .semibold)
        let body = NSTextField(wrappingLabelWithString: hint)
        body.font = .systemFont(ofSize: 12)
        body.textColor = .secondaryLabelColor
        body.preferredMaxLayoutWidth = 320
        let width = max(220, ceil(title.intrinsicContentSize.width), ceil(body.intrinsicContentSize.width))
        let height = ceil(body.intrinsicContentSize.height)
        let area = screen.visibleFrame
        let rect = CGRect(x: area.maxX - width - 48, y: area.minY + 16, width: width + 32, height: height + 46)
        let panel = NSPanel(contentRect: rect, styleMask: [.borderless, .nonactivatingPanel],
                            backing: .buffered, defer: false)
        panel.level = .statusBar
        panel.collectionBehavior = [.canJoinAllSpaces, .fullScreenAuxiliary]
        panel.hidesOnDeactivate = false
        panel.ignoresMouseEvents = true
        panel.isOpaque = false
        panel.backgroundColor = .clear
        panel.animationBehavior = .none
        let card = NSVisualEffectView(frame: CGRect(origin: .zero, size: rect.size))
        card.material = .popover
        card.state = .active
        card.wantsLayer = true
        card.layer?.cornerRadius = 12
        card.layer?.masksToBounds = true
        title.frame = CGRect(x: 16, y: height + 16, width: width, height: 18)
        body.frame = CGRect(x: 16, y: 12, width: width, height: height)
        card.addSubview(title)
        card.addSubview(body)
        panel.contentView = card
        throughHint = panel
        panel.orderFrontRegardless()
        let timeout = DispatchWorkItem { [weak self] in self?.dismissHint() }
        hintTimeout = timeout
        DispatchQueue.main.asyncAfter(deadline: .now() + .milliseconds(2800), execute: timeout)
    }

    func syncAllChrome() {
        for pin in pins where !pin.isClosed {
            pin.syncWindowLevel()
            pin.syncChrome(forceShadowUpdate: true)
        }
    }

    func didClose(_ pin: PinWindowController) {
        pins.removeAll { $0 === pin }
        if !hasClickThroughPins { dismissHint() }
        if pins.isEmpty {
            DrawQueue.sync { DrawQueue.releaseScratch() }
            DispatchQueue.main.async { MemoryReclaim.flushDeferred() }
        }
        onStateChanged?()
    }

    func didDragPin(_ pin: PinWindowController, to point: CGPoint) {
        onDragEnded?(pin, point)
    }
}
