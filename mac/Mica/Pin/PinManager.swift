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
    }

    deinit {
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
        if key == "pin_top" || key == "pin_frame" || key == "pin_defaults" || key == "theme" {
            syncAllChrome()
        }
    }

    @discardableResult
    func addCapturePin(img: OwnedImg, colorSpace: CGColorSpace, originScale: CGFloat,
                       frame: CGRect, initialZoom: Float = 1.0, makeKey: Bool = true,
                       text: PinTextHandoff? = nil, codes: [QrDecodedItem]? = nil) -> PinWindowController? {
        nextID += 1
        guard let controller = PinWindowController(id: nextID, img: img, colorSpace: colorSpace,
                                                   originScale: originScale, initialFrame: frame,
                                                   initialZoom: initialZoom, manager: self) else {
            NSSound.beep()
            return nil
        }
        pins.append(controller)
        if OcrConfig.shared.pinLiveText, let text, text.pixelSize == CGSize(width: Int(img.raw.w), height: Int(img.raw.h)) {
            controller.liveText.text = text
        }
        controller.scanCodes(seed: codes)
        controller.syncLiveText()
        controller.show(makeKey: makeKey)
        onStateChanged?()
        return controller
    }

    @discardableResult
    func addImage(_ image: CGImage, at point: CGPoint = NSEvent.mouseLocation) -> PinWindowController? {
        guard let screen = DisplayGeometry.screenUnderPoint(point, in: NSScreen.screens) ?? NSScreen.screens.first,
              let converted = MicaSurface.copyToOwnedImg(image) else { return nil }
        let visible = screen.visibleFrame
        let fit = min(0.9 * visible.width / CGFloat(image.width), 0.9 * visible.height / CGFloat(image.height))
        let zoom: Float = fit < 1
            ? DrawQueue.sync { zoom_limit(Int32(image.width), Int32(image.height), Float(fit)) }
            : 1
        let width = max(8, (CGFloat(image.width) * CGFloat(zoom)).rounded())
        let height = max(8, (CGFloat(image.height) * CGFloat(zoom)).rounded())
        let x = min(max((point.x - width / 2).rounded(), visible.minX), max(visible.minX, visible.maxX - width))
        let y = min(max((point.y - height / 2).rounded(), visible.minY), max(visible.minY, visible.maxY - height))
        return addCapturePin(img: converted.img, colorSpace: converted.colorSpace, originScale: 1,
                             frame: CGRect(x: x, y: y, width: width, height: height), initialZoom: zoom)
    }

    @discardableResult
    func pinFromPasteboard(_ board: NSPasteboard? = nil, cursor: CGPoint? = nil,
                           beepOnEmpty: Bool = true, makeKey: Bool = true) -> PinWindowController? {
        let source = board ?? pasteboard ?? .general
        guard let decoded = MicaSurface.decodePasteboardImage(from: source) else {
            if beepOnEmpty { NSSound.beep() }
            return nil
        }

        let mouse = cursor ?? NSEvent.mouseLocation
        let screens = NSScreen.screens
        let screen = DisplayGeometry.screenUnderPoint(mouse, in: screens) ?? screens.first
        let vis = screen?.visibleFrame ?? CGRect(x: 0, y: 0, width: 1440, height: 900)

        let basePtW = CGFloat(decoded.img.raw.w) / decoded.originScale
        let basePtH = CGFloat(decoded.img.raw.h) / decoded.originScale
        let fit = min(0.9 * vis.width / max(1, basePtW), 0.9 * vis.height / max(1, basePtH))
        let initialZoom: Float
        if fit < 1.0 {
            initialZoom = DrawQueue.sync {
                zoom_limit(decoded.img.raw.w, decoded.img.raw.h, Float(fit))
            }
        } else {
            initialZoom = 1.0
        }

        let ptW = max(8.0, (basePtW * CGFloat(initialZoom)).rounded())
        let ptH = max(8.0, (basePtH * CGFloat(initialZoom)).rounded())
        let maxX = max(vis.minX, vis.maxX - ptW)
        let maxY = max(vis.minY, vis.maxY - ptH)
        let x = min(max((mouse.x - ptW / 2).rounded(), vis.minX), maxX)
        let y = min(max((mouse.y - ptH / 2).rounded(), vis.minY), maxY)
        let frame = CGRect(x: x, y: y, width: ptW, height: ptH)

        return addCapturePin(img: decoded.img, colorSpace: decoded.colorSpace, originScale: decoded.originScale,
                             frame: frame, initialZoom: initialZoom, makeKey: makeKey)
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
        let center = CGPoint(x: pin.panel.frame.midX, y: pin.panel.frame.midY)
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
        }
        onStateChanged?()
    }

    func didDragPin(_ pin: PinWindowController, to point: CGPoint) {
        onDragEnded?(pin, point)
    }
}
