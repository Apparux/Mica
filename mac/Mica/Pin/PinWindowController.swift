import AppKit
import Carbon
import IOSurface
import MicaCore
import QuartzCore

final class PinPanel: NSPanel {
    weak var ownerController: PinWindowController?

    override var canBecomeKey: Bool { !ignoresMouseEvents }
    override var canBecomeMain: Bool { false }

    override func constrainFrameRect(_ frameRect: NSRect, to screen: NSScreen?) -> NSRect {
        frameRect
    }

    override func performKeyEquivalent(with event: NSEvent) -> Bool {
        if ownerController?.handleKeyDown(event) == true { return true }
        return super.performKeyEquivalent(with: event)
    }

    override func cancelOperation(_ sender: Any?) {
        if let editor = ownerController?.editorController {
            editor.requestExit()
            return
        }
        ownerController?.escape()
    }
}

@MainActor final class PinWindowController: NSObject {
    enum Transform: String, CaseIterable {
        case clockwise = "ROT_CW"
        case counterclockwise = "ROT_CCW"
        case horizontal = "FLIP_H"
        case vertical = "FLIP_V"

        var shortcut: (key: String, code: Int, shift: Bool) {
            switch self {
            case .clockwise: return ("r", kVK_ANSI_R, false)
            case .counterclockwise: return ("r", kVK_ANSI_R, true)
            case .horizontal: return ("h", kVK_ANSI_H, true)
            case .vertical: return ("v", kVK_ANSI_V, true)
            }
        }
    }

    let id: Int
    weak var manager: PinManager?
    let panel: PinPanel
    let contentView: PinContentView
    let liveText: LiveTextControlling
    private(set) var sourceText: String?
    var recallID: UInt64?
    var recallGroup = PinRecallGroup.capture
    var includeInMerge = false
    private var qrTask: Task<Void, Never>?
    private(set) var codes = [QrDecodedItem]()
    private var copyRequest: Task<Void, Never>?

    private(set) var img: OwnedImg
    private(set) var colorSpace: CGColorSpace
    private(set) var originScale: CGFloat
    var hdrCGImage: CGImage? { img.hdrCGImage }
    private var exportImage: CGImage { AppConfig.shared.hdrOutput ? hdrCGImage ?? baseCGImage : baseCGImage }
    private(set) var baseCGImage: CGImage

    private(set) var zoom: Float
    private(set) var alpha: Int = 100
    private(set) var isOnTop: Bool = false
    private(set) var isClosed: Bool = false
    private var isSaving: Bool = false
    private(set) var editorController: PinEditorController?
    private struct RecallOriginal {
        let id: UInt64?
        let group: PinRecallGroup
        let img: OwnedImg
        let colorSpace: CGColorSpace
        let originScale: CGFloat
        let baseCGImage: CGImage
        let frame: CGRect
        let zoom: Float
        let sourceText: String?
    }
    private var recallOriginal: RecallOriginal?
    private var recallCurrentID: UInt64?
    private var recallGeneration = 0
    private var recallLoading = false

    var isEditing: Bool { editorController != nil }

    private var mips = (PinMip(), PinMip(), PinMip())
    private var zoomSurface: IOSurface?
    private var settledCGImage: CGImage?
    private var settleWorkItem: DispatchWorkItem?

    private var wheelDisplayLink: CADisplayLink?
    private var wheelAnchor = ZoomAnchor(at: POINT(x: Int32.min, y: Int32.min), fx: 0, fy: 0)
    private var wheelTarget: Float = 1.0
    private var wheelLastMs: Double = 0
    private var wheelEndMs: Double = 0

    private(set) var isPinching = false
    private var pinchAnchorScreenPt = CGPoint.zero
    private var pinchFx: CGFloat = 0.5
    private var pinchFy: CGFloat = 0.5
    private var pinchRawZoom: Float = 1.0

    private var lastShadowEnabled: Bool?
    private var lastCornerRadius: CGFloat = -1
    private var lastShadowSize = CGSize.zero
    private var borderOverride: Bool?
    private var shadowOverride: Bool?
    private(set) var expandedState: (frame: CGRect, zoom: Float)?

    var hasActiveMips: Bool {
        mips.0.px != nil || mips.1.px != nil || mips.2.px != nil
    }
    var hasActiveZoomSurface: Bool { zoomSurface != nil }
    var hasActiveDisplayLink: Bool { wheelDisplayLink != nil }
    var hasSettledCGImage: Bool { settledCGImage != nil }
    var currentCornerRadius: CGFloat { contentView.layer?.cornerRadius ?? 0 }
    var currentBorderWidth: CGFloat { contentView.borderLayer.borderWidth }
    var hudText: String? { contentView.currentHUDText }

    var isClickThrough: Bool { panel.ignoresMouseEvents }
    var isCollapsed: Bool { expandedState != nil }
    var showsBorder: Bool { borderOverride ?? PinConfig.shared.pinBorder }
    var showsShadow: Bool { shadowOverride ?? PinConfig.shared.pinShadow }
    var effectiveOnTop: Bool { isClickThrough || PinConfig.shared.pinTop || isOnTop }
    private var canChangeImage: Bool { !isClosed && !isClickThrough && !contentView.isDragging && !isSaving && !isEditing }

    init?(id: Int, img: OwnedImg, colorSpace: CGColorSpace, originScale: CGFloat,
          initialFrame: CGRect, initialZoom: Float = 1.0, manager: PinManager,
          sourceText: String? = nil) {
        guard let image = MicaSurface.makeCGImage(from: img, colorSpace: colorSpace) else { return nil }
        self.id = id
        self.img = img
        self.colorSpace = colorSpace
        self.originScale = max(1.0, originScale)
        self.zoom = initialZoom
        self.wheelTarget = initialZoom
        self.manager = manager
        self.sourceText = sourceText
        self.liveText = manager.makeLiveText()
        self.baseCGImage = image

        let panel = PinPanel(contentRect: initialFrame, styleMask: [.borderless, .nonactivatingPanel],
                             backing: .buffered, defer: false)
        panel.collectionBehavior = [.canJoinAllSpaces, .fullScreenAuxiliary]
        panel.hidesOnDeactivate = false
        panel.isOpaque = false
        panel.backgroundColor = .clear
        panel.animationBehavior = .none
        panel.isReleasedWhenClosed = false
        panel.acceptsMouseMovedEvents = true
        if let nsSpace = NSColorSpace(cgColorSpace: colorSpace) {
            panel.colorSpace = nsSpace
        }
        self.panel = panel
        self.contentView = PinContentView(frame: CGRect(origin: .zero, size: initialFrame.size))

        super.init()
        panel.ownerController = self
        AccessibilityStyle.observe(self, #selector(displayOptionsChanged))
        contentView.controller = self
        contentView.autoresizingMask = [.width, .height]
        panel.contentView!.addSubview(contentView)
        setImageFrame(initialFrame, display: false)
        panel.initialFirstResponder = contentView

        let center = NotificationCenter.default
        center.addObserver(self, selector: #selector(backingPropertiesDidChange),
                           name: NSWindow.didChangeBackingPropertiesNotification, object: panel)
        center.addObserver(self, selector: #selector(windowFocusDidChange),
                           name: NSWindow.didBecomeKeyNotification, object: panel)
        center.addObserver(self, selector: #selector(windowFocusDidChange),
                           name: NSWindow.didResignKeyNotification, object: panel)

        syncWindowLevel()
        syncChrome(forceShadowUpdate: true)
        settleZoomNow()
    }

    deinit {
        var localMips = mips
        if localMips.0.px != nil || localMips.1.px != nil || localMips.2.px != nil {
            DrawQueue.sync {
                withUnsafeMutablePointer(to: &localMips) { ptr in
                    ptr.withMemoryRebound(to: PinMip.self, capacity: 3) { pin_mip_free($0) }
                }
            }
        }
    }

    // AppKit rounds window frames to points. Keep the subpixel offset in the content view.
    var imageFrame: CGRect { panel.convertToScreen(contentView.frame) }

    func setImageFrame(_ frame: CGRect, display: Bool) {
        let bounds = frame.integral
        panel.setFrame(bounds, display: false)
        contentView.frame = frame.offsetBy(dx: -bounds.minX, dy: -bounds.minY)
        if display { panel.displayIfNeeded() }
    }

    func show(makeKey: Bool = true) {
        guard !isClosed else { return }
        syncWindowLevel()
        syncChrome()
        if makeKey {
            panel.makeKeyAndOrderFront(nil)
            panel.makeFirstResponder(editorController?.canvasView ?? contentView)
        } else {
            panel.orderFrontRegardless()
        }
        editorController?.attachChildToolbarIfNeeded()
    }

    @objc private func windowFocusDidChange(_ note: Notification) {
        guard !isClosed else { return }
        syncChrome()
    }

    @objc private func backingPropertiesDidChange(_ note: Notification) {
        guard !isClosed else { return }
        let scale = max(1.0, panel.backingScaleFactor)
        contentView.imageLayer.contentsScale = scale
        contentView.borderLayer.contentsScale = scale
        contentView.refreshHighlight()
        syncChrome(forceShadowUpdate: true)
        if isEditing {
            editorController?.repositionToolbar()
            return
        }
        if wheelDisplayLink == nil && !isPinching && !contentView.isDragging {
            settleZoomNow()
        }
    }

    func syncWindowLevel() {
        guard !isClosed else { return }
        if effectiveOnTop {
            panel.isFloatingPanel = true
            panel.level = .floating
        } else {
            panel.isFloatingPanel = false
            panel.level = .normal
        }
        editorController?.syncToolbarLevel()
    }

    func syncChrome(forceShadowUpdate: Bool = false) {
        guard !isClosed else { return }
        let borderOn = showsBorder
        let shadowOn = showsShadow
        let size = imageFrame.size
        let shortSide = min(size.width, size.height)
        let radius: CGFloat
        if isEditing || !borderOn || shortSide < 24 {
            radius = 0
        } else if shortSide < 64 {
            radius = 4
        } else {
            radius = 8
        }

        let scale = max(1.0, panel.backingScaleFactor)
        let active = isEditing || contentView.isHovered || contentView.isDragging || panel.isKeyWindow
        var resolvedBorder: CGColor?
        if borderOn {
            contentView.effectiveAppearance.performAsCurrentDrawingAppearance {
                if active {
                    resolvedBorder = NSColor.controlAccentColor.cgColor
                } else {
                    let dark = contentView.effectiveAppearance.bestMatch(from: [.darkAqua, .aqua]) == .darkAqua
                    resolvedBorder = dark
                        ? CGColor(srgbRed: 0x33 / 255.0, green: 0x41 / 255.0, blue: 0x55 / 255.0, alpha: 1.0)
                        : CGColor(srgbRed: 0xCB / 255.0, green: 0xD5 / 255.0, blue: 0xE1 / 255.0, alpha: 1.0)
                }
            }
        }

        CATransaction.begin()
        CATransaction.setDisableActions(true)
        contentView.layer?.cornerRadius = radius
        contentView.borderLayer.cornerRadius = radius
        contentView.updateBorder(color: resolvedBorder, scale: scale, clickThrough: isClickThrough)
        CATransaction.commit()

        let shadowChanged = (lastShadowEnabled != shadowOn) || (lastCornerRadius != radius) || (lastShadowSize != size)
        if panel.hasShadow != shadowOn {
            panel.hasShadow = shadowOn
        }
        if forceShadowUpdate || shadowChanged {
            lastShadowEnabled = shadowOn
            lastCornerRadius = radius
            lastShadowSize = size
            panel.invalidateShadow()
        }
    }

    // MARK: - Resampling & Dynamic / Settled Presentation

    private func freeMips() {
        guard hasActiveMips else { return }
        DrawQueue.sync {
            withUnsafeMutablePointer(to: &mips) { ptr in
                ptr.withMemoryRebound(to: PinMip.self, capacity: 3) { pin_mip_free($0) }
            }
        }
    }

    private func releaseZoomSurface() {
        zoomSurface?.setPurgeable(.purgeableVolatile, oldState: nil)
        zoomSurface = nil
    }

    private func scheduleSettle(afterMilliseconds ms: Int = 100) {
        settleWorkItem?.cancel()
        let item = DispatchWorkItem { [weak self] in
            self?.settleZoomNow()
        }
        settleWorkItem = item
        DispatchQueue.main.asyncAfter(deadline: .now() + .milliseconds(ms), execute: item)
    }

    private func applyZoomedFrame(_ newFrame: CGRect, zoom newZoom: Float, interactive: Bool, flashLabel: Bool = true) {
        guard !isClosed else { return }
        zoom = newZoom
        if flashLabel {
            contentView.flashHUD("\(Int((newZoom * 100.0).rounded()))%")
        }
        CATransaction.begin()
        CATransaction.setDisableActions(true)
        updateImagePresentation(for: newFrame.size, interactive: interactive)
        if imageFrame != newFrame {
            setImageFrame(newFrame, display: true)
        }
        syncChrome()
        CATransaction.commit()
    }

    private func resampleZoom(_ surface: IOSurface, width: Int, height: Int) -> Bool {
        guard IOSurfaceLock(surface, [], nil) == 0 else { return false }
        defer { IOSurfaceUnlock(surface, [], nil) }
        let pixels = IOSurfaceGetBaseAddress(surface).assumingMemoryBound(to: UInt32.self)
        let stride = Int32(IOSurfaceGetBytesPerRow(surface) / 4)
        let w = Int32(width), h = Int32(height)
        var source = img.raw
        // Only the serial path can build or modify the mip chain.
        if width * height < 1_000_000 || (w * 2 <= source.w && h * 2 <= source.h) {
            return withUnsafeMutablePointer(to: &mips) { ptr in
                ptr.withMemoryRebound(to: PinMip.self, capacity: 3) { mip in
                    pin_resample_fast(&source, mip, w, h, pixels, stride, 0, 0, w, h)
                }
            }
        }

        let slices = min(16, height)
        return withUnsafeTemporaryAllocation(of: Bool.self, capacity: slices) { results in
            // concurrentPerform joins before unlock. Each worker owns its rows and one result slot.
            nonisolated(unsafe) let frame = (source: source, pixels: pixels, results: results)
            DispatchQueue.concurrentPerform(iterations: slices) { index in
                let top = index * height / slices
                let bottom = (index + 1) * height / slices
                let output = frame.pixels + top * Int(stride)
                var src = frame.source
                var unused = (PinMip(), PinMip(), PinMip())
                frame.results[index] = withUnsafeMutablePointer(to: &unused) { ptr in
                    ptr.withMemoryRebound(to: PinMip.self, capacity: 3) { mip in
                        pin_resample_fast(&src, mip, w, h, output, stride, 0, Int32(top), w, Int32(bottom - top))
                    }
                }
            }
            return results.allSatisfy { $0 }
        }
    }

    private func updateImagePresentation(for pointSize: CGSize, interactive: Bool) {
        let scale = max(1.0, panel.backingScaleFactor)
        let iw = Int(img.raw.w), ih = Int(img.raw.h)
        let isNative1to1 = abs(zoom - 1.0) < 0.0001 && abs(scale - originScale) < 0.01
        let dstW = isNative1to1 ? iw : max(8, Int((pointSize.width * scale).rounded()))
        let dstH = isNative1to1 ? ih : max(8, Int((pointSize.height * scale).rounded()))
        contentView.imageLayer.contentsScale = scale
        contentView.borderLayer.contentsScale = scale

        contentView.imageLayer.setEDR(hdrCGImage != nil)
        if let hdrCGImage {
            contentView.imageLayer.magnificationFilter = .nearest
            contentView.imageLayer.minificationFilter = .linear
            contentView.imageLayer.contents = hdrCGImage
            return
        }
        if dstW == iw && dstH == ih {
            if !interactive {
                freeMips()
                releaseZoomSurface()
            }
            settledCGImage = nil
            contentView.imageLayer.magnificationFilter = .nearest
            contentView.imageLayer.minificationFilter = .nearest
            contentView.imageLayer.contents = baseCGImage
            return
        }

        let maxPixels: Int64 = 4096 * 4096
        if Int64(dstW) * Int64(dstH) > maxPixels {
            if !interactive { freeMips() }
            releaseZoomSurface()
            settledCGImage = nil
            contentView.imageLayer.magnificationFilter = .linear
            contentView.imageLayer.minificationFilter = .linear
            contentView.imageLayer.contents = baseCGImage
            return
        }

        if interactive {
            if let surface = MicaSurface.makeDisplayIOSurface(width: dstW, height: dstH, colorSpace: colorSpace) {
                let rendered = DrawQueue.sync { resampleZoom(surface, width: dstW, height: dstH) }
                if rendered {
                    releaseZoomSurface()
                    zoomSurface = surface
                    settledCGImage = nil
                    contentView.imageLayer.magnificationFilter = .nearest
                    contentView.imageLayer.minificationFilter = .nearest
                    contentView.imageLayer.contents = nil
                    contentView.imageLayer.contents = surface
                    return
                }
            }
            contentView.imageLayer.magnificationFilter = .linear
            contentView.imageLayer.minificationFilter = .linear
            contentView.imageLayer.contents = baseCGImage
            return
        }

        // Settled high-quality rest presentation
        let useBicubic = DrawQueue.sync {
            withExtendedLifetime(img) {
                var src = img.raw
                return pin_scale_filtered(&src, Int32(dstW), Int32(dstH))
            }
        }
        var builtImage: CGImage?
        if let out = OwnedImg(width: dstW, height: dstH) {
            let ok = DrawQueue.sync { () -> Bool in
                if useBicubic {
                    return withExtendedLifetime((img, out)) {
                        var src = img.raw
                        var dst = out.raw
                        return pin_resample(&src, Int32(dstW), Int32(dstH), &dst, 0, 0)
                    }
                }
                return withUnsafeMutablePointer(to: &mips) { ptr in
                    ptr.withMemoryRebound(to: PinMip.self, capacity: 3) { mipPtr in
                        withExtendedLifetime((img, out)) {
                            var src = img.raw
                            return pin_resample_fast(&src, mipPtr, Int32(dstW), Int32(dstH),
                                                     out.raw.px, out.raw.w, 0, 0, Int32(dstW), Int32(dstH))
                        }
                    }
                }
            }
            if ok {
                builtImage = MicaSurface.makeCGImage(from: out, colorSpace: colorSpace)
            }
        }
        freeMips()
        releaseZoomSurface()
        DrawQueue.sync { DrawQueue.releaseScratch() }
        settledCGImage = builtImage
        contentView.imageLayer.magnificationFilter = .nearest
        contentView.imageLayer.minificationFilter = .nearest
        contentView.imageLayer.contents = builtImage ?? baseCGImage
    }

    func settleZoomNow() {
        guard !isClosed, !isCollapsed else { return }
        settleWorkItem?.cancel()
        settleWorkItem = nil
        CATransaction.begin()
        CATransaction.setDisableActions(true)
        updateImagePresentation(for: imageFrame.size, interactive: false)
        syncChrome()
        CATransaction.commit()
    }

    // MARK: - Wheel, Pinch & Edge Resize

    func stopWheelAnimation() {
        wheelDisplayLink?.invalidate()
        wheelDisplayLink = nil
    }

    func stopWheelAndSettle() {
        let wasAnimating = isPinching || wheelDisplayLink != nil || settleWorkItem != nil || hasActiveZoomSurface || hasActiveMips
        isPinching = false
        stopWheelAnimation()
        if wasAnimating {
            settleZoomNow()
        }
    }

    private func frameFromWheelAnchor(for z: Float) -> CGRect {
        let basePtW = max(1, Int32((CGFloat(img.raw.w) / originScale).rounded()))
        let basePtH = max(1, Int32((CGFloat(img.raw.h) / originScale).rounded()))
        let rc = DrawQueue.sync { zoom_rect(&wheelAnchor, basePtW, basePtH, z) }
        return CGRect(x: CGFloat(rc.left), y: CGFloat(rc.top),
                      width: CGFloat(rc.right - rc.left), height: CGFloat(rc.bottom - rc.top))
    }

    func wheelZoom(deltaUnits: Int32, anchorScreenPt: CGPoint, precise: Bool) {
        guard !isClosed, !isCollapsed, deltaUnits != 0 else { return }
        isPinching = false
        let f = imageFrame
        let winUnit = RECT(left: Int32(f.minX.rounded()),
                           top: Int32(f.minY.rounded()),
                           right: Int32(f.maxX.rounded()),
                           bottom: Int32(f.maxY.rounded()))
        let atUnit = POINT(x: Int32(anchorScreenPt.x.rounded()),
                           y: Int32(anchorScreenPt.y.rounded()))

        if precise {
            stopWheelAnimation()
            let next = DrawQueue.sync {
                zoom_hold(&wheelAnchor, winUnit, atUnit)
                return zoom_wheel(img.raw.w, img.raw.h, zoom, deltaUnits)
            }
            wheelTarget = next
            applyZoomedFrame(frameFromWheelAnchor(for: next), zoom: next, interactive: true)
            scheduleSettle(afterMilliseconds: 100)
            return
        }

        let active = wheelDisplayLink != nil
        let target = DrawQueue.sync {
            zoom_hold(&wheelAnchor, winUnit, atUnit)
            return zoom_wheel(img.raw.w, img.raw.h, active ? wheelTarget : zoom, deltaUnits)
        }
        wheelTarget = target
        let now = DrawQueue.sync { now_ms() }
        wheelEndMs = now + 180.0
        settleWorkItem?.cancel()
        settleWorkItem = nil

        let reduceMotion = AccessibilityStyle.reduceMotion
        if reduceMotion || !panel.isVisible {
            stopWheelAnimation()
            applyZoomedFrame(frameFromWheelAnchor(for: target), zoom: target, interactive: true)
            scheduleSettle(afterMilliseconds: 100)
            return
        }

        if !active {
            wheelLastMs = now - (1000.0 / 60.0)
            let link = contentView.displayLink(target: self, selector: #selector(wheelTick(_:)))
            link.add(to: .main, forMode: .common)
            wheelDisplayLink = link
            wheelTick(link)
        }
    }

    @objc private func displayOptionsChanged() {
        guard !isClosed else { return }
        if AccessibilityStyle.reduceMotion && wheelDisplayLink != nil { finishWheelMotion() }
        syncChrome()
    }

    @objc private func wheelTick(_ link: CADisplayLink) {
        guard !isClosed else {
            stopWheelAnimation()
            return
        }
        let now = DrawQueue.sync { now_ms() }
        if now >= wheelEndMs || wheelTarget == zoom {
            finishWheelMotion()
            return
        }
        var current = zoom
        let dt = now - wheelLastMs
        let keepGoing = DrawQueue.sync {
            zoom_step(img.raw.w, img.raw.h, &current, wheelTarget, dt)
        }
        if !keepGoing {
            finishWheelMotion()
            return
        }
        wheelLastMs = now
        applyZoomedFrame(frameFromWheelAnchor(for: current), zoom: current, interactive: true)
    }

    private func finishWheelMotion() {
        stopWheelAnimation()
        applyZoomedFrame(frameFromWheelAnchor(for: wheelTarget), zoom: wheelTarget, interactive: true)
        scheduleSettle(afterMilliseconds: 100)
    }

    func beginPinch(anchorScreenPt: CGPoint) {
        guard !isClosed, !isCollapsed else { return }
        stopWheelAnimation()
        settleWorkItem?.cancel()
        settleWorkItem = nil
        let f = imageFrame
        pinchAnchorScreenPt = anchorScreenPt
        pinchFx = f.width > 0 ? (anchorScreenPt.x - f.minX) / f.width : 0.5
        pinchFy = f.height > 0 ? (anchorScreenPt.y - f.minY) / f.height : 0.5
        pinchRawZoom = zoom
        isPinching = true
    }

    func updatePinch(magnification: CGFloat) {
        guard !isClosed, !isCollapsed else { return }
        if !isPinching { beginPinch(anchorScreenPt: CGPoint(x: imageFrame.midX, y: imageFrame.midY)) }
        let factor = Float(max(0.1, 1.0 + magnification))
        let prev = zoom
        pinchRawZoom = DrawQueue.sync { zoom_limit(img.raw.w, img.raw.h, pinchRawZoom * factor) }
        let crossedOne = (prev < 1.0 && pinchRawZoom > 1.0) || (prev > 1.0 && pinchRawZoom < 1.0)
        let next: Float = (crossedOne || abs(pinchRawZoom - 1.0) < 0.012) ? 1.0 : pinchRawZoom
        wheelTarget = next

        let basePtW = CGFloat(img.raw.w) / originScale
        let basePtH = CGFloat(img.raw.h) / originScale
        let ptW = max(8.0, (basePtW * CGFloat(next)).rounded())
        let ptH = max(8.0, (basePtH * CGFloat(next)).rounded())
        let x = (pinchAnchorScreenPt.x - pinchFx * ptW).rounded()
        let y = (pinchAnchorScreenPt.y - pinchFy * ptH).rounded()

        applyZoomedFrame(CGRect(x: x, y: y, width: ptW, height: ptH), zoom: next, interactive: true)
        scheduleSettle(afterMilliseconds: 100)
    }

    func endPinch() {
        guard !isClosed else { return }
        isPinching = false
        wheelAnchor.at = POINT(x: Int32.min, y: Int32.min)
        scheduleSettle(afterMilliseconds: 100)
    }

    func dragEdgeResize(edges: AnnotationEdges, startFrame: CGRect, dx: CGFloat, dy: CGFloat) {
        guard !isClosed, !isCollapsed, !edges.isEmpty else { return }
        stopWheelAnimation()
        let cw = edges.contains(.left) ? startFrame.width - dx
            : (edges.contains(.right) ? startFrame.width + dx : startFrame.width)
        let ch = edges.contains(.top) ? startFrame.height + dy
            : (edges.contains(.bottom) ? startFrame.height - dy : startFrame.height)
        let hasH = !edges.intersection([.left, .right]).isEmpty
        let hasV = !edges.intersection([.top, .bottom]).isEmpty

        let baseW = Double(img.raw.w) / Double(originScale)
        let baseH = Double(img.raw.h) / Double(originScale)
        let rawZ: Float
        if hasH && hasV {
            rawZ = Float((Double(cw) * baseW + Double(ch) * baseH) / (baseW * baseW + baseH * baseH))
        } else if hasH {
            rawZ = Float(Double(cw) / baseW)
        } else {
            rawZ = Float(Double(ch) / baseH)
        }
        let next = DrawQueue.sync { zoom_limit(img.raw.w, img.raw.h, rawZ) }
        wheelTarget = next

        let nw = max(8.0, (CGFloat(baseW) * CGFloat(next)).rounded())
        let nh = max(8.0, (CGFloat(baseH) * CGFloat(next)).rounded())
        let nx = edges.contains(.left) ? startFrame.maxX - nw
            : (edges.contains(.right) ? startFrame.minX : (startFrame.midX - nw / 2).rounded())
        let ny = edges.contains(.bottom) ? startFrame.maxY - nh
            : (edges.contains(.top) ? startFrame.minY : (startFrame.midY - nh / 2).rounded())

        wheelAnchor.at = POINT(x: Int32.min, y: Int32.min)
        applyZoomedFrame(CGRect(x: nx, y: ny, width: nw, height: nh), zoom: next, interactive: true)
    }

    // MARK: - Discrete transforms and click-through

    private func rotatedFrame() -> CGRect {
        let screens = NSScreen.screens
        let frame = imageFrame
        let center = CGPoint(x: frame.midX, y: frame.midY)
        guard let screen = DisplayGeometry.screenUnderPoint(center, in: screens) else { return frame }
        let geometry = DisplayGeometry(screens: screens)
        let current = MicaSurface.pixelRect(geometry.toQuartz(frame), scale: 1)
        let work = MicaSurface.pixelRect(geometry.toQuartz(screen.visibleFrame), scale: 1)
        let width = max(8, Int32((CGFloat(img.raw.w) / originScale * CGFloat(zoom)).rounded()))
        let height = max(8, Int32((CGFloat(img.raw.h) / originScale * CGFloat(zoom)).rounded()))
        let single = screen.frame.contains(frame)
        let rect = DrawQueue.sync { pin_rotate_rect(current, width, height, work, single) }
        return geometry.toAppKit(DisplayPx(clip: rect).rect)
    }

    func applyTransform(_ transform: Transform) {
        guard canChangeImage else { return }
        if isCollapsed { toggleThumbnail() }
        let transformed = DrawQueue.sync { () -> OwnedImg? in
            var source = img.raw
            switch transform {
            case .clockwise, .counterclockwise:
                var rotated = Img()
                guard pin_img_rotate_90(&source, &rotated, transform == .clockwise) else { return nil }
                defer { img_destroy(&rotated) }
                // OwnedImg owns its allocation and cannot adopt a foreign Img.
                let width = Int(rotated.w), height = Int(rotated.h)
                guard let result = OwnedImg(width: width, height: height) else { return nil }
                memcpy(result.raw.px, rotated.px, width * height * 4)
                return result
            case .horizontal, .vertical:
                // An in-flight recognizer may still be reading the previous image.
                guard let flipped = img.copy() else { return nil }
                var destination = flipped.raw
                if transform == .horizontal { pin_img_flip_h(&destination) }
                if transform == .vertical { pin_img_flip_v(&destination) }
                return flipped
            }
        }
        guard let transformed, let image = MicaSurface.makeCGImage(from: transformed, colorSpace: colorSpace) else {
            NSSound.beep()
            return
        }
        if let hdrCGImage {
            let width = Int(transformed.raw.w), height = Int(transformed.raw.h)
            guard let canvas = MicaSurface.linearCanvas(width, height) else { NSSound.beep(); return }
            canvas.interpolationQuality = .none
            canvas.translateBy(x: CGFloat(width) / 2, y: CGFloat(height) / 2)
            switch transform {
            case .clockwise: canvas.rotate(by: -.pi / 2)
            case .counterclockwise: canvas.rotate(by: .pi / 2)
            case .horizontal: canvas.scaleBy(x: -1, y: 1)
            case .vertical: canvas.scaleBy(x: 1, y: -1)
            }
            let size = CGSize(width: hdrCGImage.width, height: hdrCGImage.height)
            canvas.draw(hdrCGImage, in: CGRect(x: -size.width / 2, y: -size.height / 2,
                                               width: size.width, height: size.height))
            guard let output = canvas.makeImage() else { NSSound.beep(); return }
            transformed.hdrCGImage = output
        }
        resetLiveText()
        stopWheelAnimation()
        settleWorkItem?.cancel()
        settleWorkItem = nil
        isPinching = false
        wheelAnchor.at = POINT(x: Int32.min, y: Int32.min)
        freeMips()
        releaseZoomSurface()
        settledCGImage = nil
        let rotated = transform == .clockwise || transform == .counterclockwise
        img = transformed
        commitRecallPage()
        baseCGImage = image
        if !rotated { scanCodes() }
        syncLiveText(delay: 300)
        applyZoomedFrame(rotated ? rotatedFrame() : imageFrame, zoom: zoom, interactive: false, flashLabel: false)
        contentView.flashHUD(L10n.tr("PIN_" + transform.rawValue))
    }

    @objc private func menuTransform(_ item: NSMenuItem) {
        applyTransform(item.representedObject as! Transform)
    }

    @objc func enableClickThrough() {
        guard canChangeImage else { return }
        stopWheelAndSettle()
        contentView.resetPointerState()
        panel.ignoresMouseEvents = true
        if panel.isKeyWindow { panel.resignKey() }
        contentView.updateTrackingAreas()
        syncWindowLevel()
        syncChrome()
        manager?.didEnableClickThrough(self)
    }

    func disableClickThrough() {
        panel.ignoresMouseEvents = false
        contentView.updateTrackingAreas()
        syncWindowLevel()
        syncChrome()
        if panel.isVisible { contentView.flashHUD(L10n.tr("PIN_THROUGH_OFF")) }
    }

    // MARK: - Opacity, Reset, Copy, Save, Context Menu & Keyboard

    func stepOpacity(by delta: Int) {
        setOpacity(alpha + delta)
    }

    func setOpacity(_ percent: Int) {
        guard !isClosed else { return }
        stopWheelAnimation()
        alpha = min(100, max(10, percent))
        panel.alphaValue = CGFloat(alpha) / 100.0
        contentView.flashHUD(L10n.format("PIN_OPACITY", alpha))
    }

    @objc func resetView() {
        guard !isClosed else { return }
        if isCollapsed { toggleThumbnail() }
        if zoom == 1.0 && alpha == 100 { return }
        stopWheelAnimation()
        settleWorkItem?.cancel()
        settleWorkItem = nil

        if alpha != 100 {
            alpha = 100
            panel.alphaValue = 1.0
            if zoom == 1.0 {
                contentView.flashHUD(L10n.format("PIN_OPACITY", 100))
                return
            }
        }

        let target = DrawQueue.sync { zoom_limit(img.raw.w, img.raw.h, 1.0) }
        wheelTarget = target
        wheelAnchor.at = POINT(x: Int32.min, y: Int32.min)
        let ptW = max(8.0, (CGFloat(img.raw.w) / originScale * CGFloat(target)).rounded())
        let ptH = max(8.0, (CGFloat(img.raw.h) / originScale * CGFloat(target)).rounded())
        let old = imageFrame
        let newFrame = CGRect(x: old.minX, y: old.maxY - ptH, width: ptW, height: ptH)
        applyZoomedFrame(newFrame, zoom: target, interactive: false, flashLabel: true)
    }

    func scanCodes(seed: [QrDecodedItem]? = nil) {
        qrTask?.cancel()
        qrTask = nil
        codes.removeAll()
        guard OcrConfig.shared.qrDetect, img.raw.w >= 24, img.raw.h >= 24 else { return }
        if let seed {
            codes = seed
            return
        }
        guard let scan = manager?.scanQr else { return }
        qrTask = Task(priority: .utility) { [weak self, img] in
            let items = await scan(img)
            guard !Task.isCancelled else { return }
            self?.codes = items
            self?.qrTask = nil
        }
    }

    func syncLiveText(delay: Int = 0) {
        let enabled = OcrConfig.shared.pinLiveText
        if !enabled || isEditing { contentView.clearTextSelection() }
        let smart = editorController?.editor.usesSmartMarker == true && editorController?.editor.ocrPanel == nil
        guard !isClosed, isEditing ? smart : enabled else {
            liveText.cancelScan()
            return
        }
        liveText.scan(after: delay, source: { [weak self] in
            guard let self else { return nil }
            return (self.img, self.colorSpace)
        }) { [weak self] in
            self?.contentView.refreshCursor()
        }
    }

    private func resetLiveText() {
        copyRequest?.cancel()
        copyRequest = nil
        liveText.cancelScan()
        contentView.clearTextSelection()
        liveText.text = nil
    }

    @objc private func toggleLiveText() {
        OcrConfig.shared.pinLiveText.toggle()
    }

    func escape() {
        if restoreRecallOriginal() { return }
        if !contentView.clearTextSelection() { closePin() }
    }

    @discardableResult
    func handleRecallShortcut(_ event: NSEvent) -> Bool {
        guard !isEditing, !contentView.isSelectingText, panel.isKeyWindow || contentView.isHovered else { return false }
        let code = Int(event.keyCode)
        let modifiers = event.modifierFlags.intersection([.command, .control, .option, .shift])
        if code == kVK_Escape && modifiers.isEmpty {
            guard recallOriginal != nil else { return false }
            if !event.isARepeat { restoreRecallOriginal() }
            return true
        }
        let older = (modifiers == .option && code == kVK_UpArrow) ||
            (panel.isKeyWindow && modifiers.isEmpty && (code == kVK_PageUp || code == kVK_ANSI_Comma))
        let newer = (modifiers == .option && code == kVK_DownArrow) ||
            (panel.isKeyWindow && modifiers.isEmpty && (code == kVK_PageDown || code == kVK_ANSI_Period))
        guard (older || newer), PinConfig.shared.pinRecall, !isClickThrough, !isCollapsed else { return false }
        if recallLoading { return true }
        recallLoading = true
        recallGeneration += 1
        let generation = recallGeneration
        PinRecallStore.shared.adjacent(to: recallCurrentID ?? recallID, in: recallGroup, older: older) { [weak self] item in
            guard let self, generation == self.recallGeneration else { return }
            self.recallLoading = false
            guard !self.isClosed, !self.isEditing, !self.isClickThrough, !self.isCollapsed, let item else { return }
            self.showRecallImage(item)
        }
        return true
    }

    private func showRecallImage(_ item: PinRecallImage) {
        guard let rendered = MicaSurface.makeCGImage(from: item.image, colorSpace: item.colorSpace) else { return }
        if recallOriginal == nil {
            recallOriginal = RecallOriginal(id: recallID, group: recallGroup, img: img, colorSpace: colorSpace,
                                            originScale: originScale, baseCGImage: baseCGImage,
                                            frame: imageFrame, zoom: zoom, sourceText: sourceText)
        }
        stopWheelAnimation()
        settleWorkItem?.cancel()
        settleWorkItem = nil
        freeMips()
        releaseZoomSurface()
        settledCGImage = nil
        resetLiveText()
        img = item.image
        colorSpace = item.colorSpace
        originScale = item.originScale
        sourceText = item.sourceText
        recallGroup = item.group
        baseCGImage = rendered
        zoom = item.zoom
        wheelTarget = item.zoom
        recallCurrentID = item.id
        let frame = imageFrame
        let width = max(8, CGFloat(img.raw.w) / originScale * CGFloat(zoom))
        let height = max(8, CGFloat(img.raw.h) / originScale * CGFloat(zoom))
        setImageFrame(CGRect(x: frame.minX, y: frame.maxY - height, width: width, height: height), display: true)
        scanCodes()
        syncLiveText(delay: 0)
        settleZoomNow()
        contentView.flashHUD("\(item.ordinal)/\(item.total)")
    }

    private func commitRecallPage() {
        recallGeneration += 1
        recallLoading = false
        recallOriginal = nil
        recallCurrentID = nil
    }

    @discardableResult
    func restoreRecallOriginal() -> Bool {
        recallGeneration += 1
        recallLoading = false
        guard let original = recallOriginal else { return false }
        stopWheelAnimation()
        settleWorkItem?.cancel()
        settleWorkItem = nil
        freeMips()
        releaseZoomSurface()
        settledCGImage = nil
        resetLiveText()
        expandedState = nil
        contentView.imageLayer.contentsGravity = .resize
        img = original.img
        colorSpace = original.colorSpace
        originScale = original.originScale
        sourceText = original.sourceText
        recallGroup = original.group
        baseCGImage = original.baseCGImage
        zoom = original.zoom
        wheelTarget = original.zoom
        recallID = original.id
        recallOriginal = nil
        recallCurrentID = nil
        setImageFrame(original.frame, display: true)
        scanCodes()
        syncLiveText(delay: 0)
        settleZoomNow()
        return true
    }

    @objc func copyCurrentSelection() {
        guard liveText.hasSelection else {
            copyPin()
            return
        }
        let message = liveText.copySelection(to: manager?.pasteboard ?? .general)
        contentView.flashHUD(L10n.tr(message))
    }

    @objc private func copyRecognizedText() {
        copyRequest?.cancel()
        copyRequest = Task { [weak self, service = liveText.service, img, colorSpace] in
            let output = try? await service.recognize(img, space: colorSpace, background: false).1
            guard !Task.isCancelled, let self else { return }
            self.copyRequest = nil
            guard let text = output?.tableTSV ?? output?.plain, !text.isEmpty else {
                self.contentView.flashHUD(L10n.tr(output == nil ? "OCR_FAILED" : "OCR_NONE"))
                return
            }
            let board = self.manager?.pasteboard ?? .general
            board.clearContents()
            self.contentView.flashHUD(L10n.tr(board.setString(text, forType: .string) ? "OCR_COPIED" : "OCR_FAILED"))
        }
    }

    func runOCR() { copyRecognizedText() }

    @objc func copyPin() {
        guard !isClosed else { return }
        let pointSize = CGSize(width: CGFloat(img.raw.w) / originScale,
                               height: CGFloat(img.raw.h) / originScale)
        let board = manager?.pasteboard ?? .general
        do {
            try MicaSurface.copyToPasteboard(exportImage, pointSize: pointSize, to: board)
            contentView.flashHUD(L10n.tr("PIN_COPIED"))
        } catch {
            NSSound.beep()
        }
    }

    @objc private func sendToShelf() {
        guard !isClosed else { return }
        guard manager?.onSendToShelf?(baseCGImage) == true else {
            contentView.flashHUD(L10n.tr("SH_SAVE_FAILED"))
            return
        }
        closePin(autoShelf: false)
    }

    @objc func savePin() {
        guard !isClosed, !isSaving, let saveHandler = manager?.onSave else { return }
        stopWheelAndSettle()
        isSaving = true
        let snapshot = exportImage
        let screens = NSScreen.screens
        let quartzCenter: CGPoint
        if !screens.isEmpty {
            let geometry = DisplayGeometry(screens: screens)
            let mid = CGPoint(x: imageFrame.midX, y: imageFrame.midY)
            quartzCenter = geometry.toQuartz(AppKitPt(point: mid)).point
        } else {
            quartzCenter = CGPoint(x: imageFrame.midX, y: imageFrame.midY)
        }
        do {
            let saved = try saveHandler(snapshot, quartzCenter)
            guard !isClosed else { return }
            isSaving = false
            if saved {
                contentView.flashHUD(L10n.tr("PIN_SAVED"))
            }
        } catch {
            guard !isClosed else { return }
            isSaving = false
            contentView.flashHUD(L10n.tr("PIN_SAVE_FAILED"))
        }
    }

    @objc func toggleTopAll() {
        PinConfig.shared.pinTop.toggle()
        manager?.syncAllChrome()
    }

    @objc func toggleTopThis() {
        guard !isClosed else { return }
        isOnTop.toggle()
        syncWindowLevel()
    }

    @objc func toggleBorder() {
        borderOverride = !showsBorder
        syncChrome()
    }

    @objc func toggleShadow() {
        shadowOverride = !showsShadow
        syncChrome(forceShadowUpdate: true)
    }

    func toggleThumbnail() {
        guard !isClosed, !isEditing, !isClickThrough else { return }
        stopWheelAndSettle()
        contentView.clearTextSelection()
        contentView.hideHUD()
        CATransaction.begin()
        CATransaction.setDisableActions(true)
        defer { CATransaction.commit() }
        if let expandedState {
            self.expandedState = nil
            contentView.imageLayer.contentsGravity = .resize
            wheelTarget = expandedState.zoom
            applyZoomedFrame(expandedState.frame, zoom: expandedState.zoom, interactive: false, flashLabel: false)
            return
        }

        expandedState = (imageFrame, zoom)
        freeMips()
        releaseZoomSurface()
        settledCGImage = nil
        contentView.imageLayer.contentsGravity = .resizeAspect
        contentView.imageLayer.minificationFilter = .linear
        contentView.imageLayer.contents = hdrCGImage ?? baseCGImage
        let frame = CGRect(x: imageFrame.midX.rounded() - 48, y: imageFrame.midY.rounded() - 48,
                           width: 96, height: 96)
        setImageFrame(frame, display: true)
        syncChrome(forceShadowUpdate: true)
    }

    // MARK: - In-Place Annotation Editing

    @objc func beginEditing() {
        guard canChangeImage, !isPinching else { return }
        if isCollapsed { toggleThumbnail() }
        guard let session = manager?.makeEditor?(img, colorSpace, originScale) else {
            NSSound.beep()
            return
        }
        stopWheelAndSettle()
        contentView.hideHUD()

        let controller = PinEditorController(pin: self, editor: session)
        editorController = controller
        syncLiveText()
        panel.alphaValue = 1.0
        controller.mount()
        syncWindowLevel()
        syncChrome(forceShadowUpdate: true)
        if panel.isVisible {
            panel.makeKeyAndOrderFront(nil)
            panel.makeFirstResponder(controller.canvasView)
        }
    }

    func finishEditing(image: OwnedImg? = nil, hudKey: String? = nil) {
        if let image {
            guard let rendered = MicaSurface.makeCGImage(from: image, colorSpace: colorSpace) else {
                NSSound.beep()
                return
            }
            freeMips()
            releaseZoomSurface()
            settledCGImage = nil
            resetLiveText()
            img = image
            commitRecallPage()
            baseCGImage = rendered
            scanCodes()
        }
        editorController?.teardown()
        editorController = nil
        if image == nil && !OcrConfig.shared.pinLiveText { liveText.text = nil }
        syncLiveText(delay: image == nil ? 0 : 300)
        panel.alphaValue = CGFloat(alpha) / 100.0
        settleZoomNow()
        syncChrome(forceShadowUpdate: true)
        if panel.isVisible { panel.makeFirstResponder(contentView) }
        if let hudKey { contentView.flashHUD(L10n.tr(hudKey)) }
    }

    @objc private func closePinAction() {
        closePin()
    }

    func closePin(preservingEdits: Bool = true, autoShelf: Bool = true) {
        guard !isClosed else { return }
        _ = restoreRecallOriginal()
        if preservingEdits && autoShelf { PinRecallStore.shared.rememberClosedPin(self) }
        isClosed = true
        if preservingEdits && autoShelf { manager?.onManualClose?(baseCGImage) }
        qrTask?.cancel()
        codes.removeAll()
        resetLiveText()
        editorController?.pinWillClose(preservingEdits: preservingEdits)
        editorController = nil
        stopWheelAnimation()
        settleWorkItem?.cancel()
        settleWorkItem = nil
        NotificationCenter.default.removeObserver(self)
        panel.ownerController = nil
        contentView.controller = nil
        contentView.clearHUDAndTearDown()
        settledCGImage = nil
        releaseZoomSurface()
        freeMips()
        panel.orderOut(nil)
        panel.close()
        panel.contentView = nil
        manager?.didClose(self)
    }

    @objc private func closeAllPinsAction() {
        manager?.closeAll()
    }

    @objc private func openPreferencesAction() {
        manager?.onOpenPreferences?()
    }

    private func appendCodeActions(to menu: NSMenu) {
        let multiple = codes.count > 1
        let actions = multiple ? NSMenu() : menu
        if multiple {
            let key = codes.contains(where: \.isBarcode) ? "PM_CODE_MENU" : "PM_QR_MENU"
            let title = L10n.format(key, Int32(codes.count))
            menu.addItem(withTitle: title, action: nil, keyEquivalent: "").submenu = actions
        }
        for (index, code) in codes.enumerated() {
            if index > 0 { actions.addItem(.separator()) }
            let preview = String(code.preview.prefix(36)) + (code.preview.count > 36 ? "…" : "")
            func add(_ key: String, action: Selector) {
                let title = L10n.tr(key) + (multiple ? "  \(preview)" : "")
                let item = actions.addItem(withTitle: title, action: action, keyEquivalent: "")
                item.target = self
                item.representedObject = code
            }
            add(code.isBarcode ? "PM_BAR_COPY" : "PM_QR_COPY", action: #selector(copyCode))
            if code.openURL != nil {
                add(code.isBarcode ? "PM_BAR_OPEN" : "PM_QR_OPEN", action: #selector(openCode))
            }
        }
    }

    @objc private func copyCode(_ item: NSMenuItem) {
        let code = item.representedObject as! QrDecodedItem
        contentView.flashHUD(L10n.tr(code.copy(to: manager?.pasteboard ?? .general)))
    }

    @objc func copySourceText() {
        guard let sourceText else { return }
        let board = manager?.pasteboard ?? .general
        board.clearContents()
        contentView.flashHUD(L10n.tr(board.setString(sourceText, forType: .string) ? "OCR_COPIED" : "COPY_FAILED"))
    }

    @objc private func openCode(_ item: NSMenuItem) {
        let code = item.representedObject as! QrDecodedItem
        NSWorkspace.shared.open(code.openURL!)
    }

    @objc private func toggleMergeSelection() {
        includeInMerge.toggle()
    }

    @objc private func mergePins(_ item: NSMenuItem) {
        guard manager?.mergePins(layout: Int32(item.tag)) != nil else {
            NSSound.beep()
            return
        }
    }

    func buildContextMenu() -> NSMenu {
        func clean(_ key: String) -> String {
            L10n.tr(key).components(separatedBy: "\t").first!
                .replacingOccurrences(of: "...", with: "…")
        }
        let menu = NSMenu()
        menu.autoenablesItems = false

        if sourceText != nil {
            menu.addItem(withTitle: clean("PM_COPY_ORIGINAL"), action: #selector(copySourceText),
                         keyEquivalent: "").target = self
        }
        let selected = liveText.hasSelection
        if selected {
            menu.addItem(withTitle: clean("PM_COPY_TEXT"), action: #selector(copyCurrentSelection), keyEquivalent: "c").target = self
        }
        menu.addItem(withTitle: clean(selected ? "PM_COPY_IMAGE" : "PM_COPY"),
                     action: #selector(copyPin), keyEquivalent: selected ? "" : "c").target = self

        let saveItem = NSMenuItem(title: clean("PM_SAVE"), action: #selector(savePin), keyEquivalent: "s")
        saveItem.keyEquivalentModifierMask = .command
        saveItem.target = self
        menu.addItem(saveItem)

        let editItem = NSMenuItem(title: clean("PM_EDIT"), action: #selector(beginEditing), keyEquivalent: " ")
        editItem.keyEquivalentModifierMask = []
        editItem.target = self
        menu.addItem(editItem)
        if !codes.isEmpty { appendCodeActions(to: menu) }
        menu.addItem(withTitle: clean("PM_OCR"), action: #selector(copyRecognizedText), keyEquivalent: "").target = self
        if manager?.onSendToShelf != nil && ShelfConfig.shared.enabled {
            menu.addItem(withTitle: clean("PM_TO_SHELF"), action: #selector(sendToShelf), keyEquivalent: "").target = self
        }

        menu.addItem(.separator())

        let transforms = NSMenu(title: clean("PM_TRANSFORM"))
        for transform in Transform.allCases {
            if transform == .horizontal { transforms.addItem(.separator()) }
            let shortcut = transform.shortcut
            let item = transforms.addItem(withTitle: clean("PM_" + transform.rawValue),
                                          action: #selector(menuTransform(_:)), keyEquivalent: shortcut.key)
            item.keyEquivalentModifierMask = shortcut.shift ? [.command, .shift] : .command
            item.representedObject = transform
            item.target = self
        }
        menu.addItem(withTitle: transforms.title, action: nil, keyEquivalent: "").submenu = transforms

        let resetItem = NSMenuItem(title: clean("PM_RESET"), action: #selector(resetView), keyEquivalent: "0")
        resetItem.keyEquivalentModifierMask = .command
        resetItem.target = self
        resetItem.isEnabled = isCollapsed || zoom != 1.0 || alpha != 100
        menu.addItem(resetItem)

        let through = menu.addItem(withTitle: clean("PM_THROUGH"), action: #selector(enableClickThrough),
                                   keyEquivalent: "t")
        through.target = self

        menu.addItem(.separator())

        let include = menu.addItem(withTitle: clean("PM_MERGE_INCLUDE"), action: #selector(toggleMergeSelection),
                                   keyEquivalent: "")
        include.state = includeInMerge ? .on : .off
        include.target = self

        let merge = NSMenu(title: clean("PM_MERGE"))
        for (key, layout) in [("PM_MERGE_HORIZONTAL", PIN_MERGE_HORIZONTAL),
                              ("PM_MERGE_VERTICAL", PIN_MERGE_VERTICAL),
                              ("PM_MERGE_GRID", PIN_MERGE_GRID)] {
            let item = merge.addItem(withTitle: clean(key), action: #selector(mergePins(_:)), keyEquivalent: "")
            item.tag = Int(layout)
            item.target = self
        }
        menu.addItem(withTitle: merge.title, action: nil, keyEquivalent: "").submenu = merge

        let borderItem = menu.addItem(withTitle: clean("G_PIN_BORDER"), action: #selector(toggleBorder),
                                      keyEquivalent: "")
        borderItem.state = showsBorder ? .on : .off
        borderItem.target = self
        let shadowItem = menu.addItem(withTitle: clean("G_PIN_SHADOW"), action: #selector(toggleShadow),
                                      keyEquivalent: "")
        shadowItem.state = showsShadow ? .on : .off
        shadowItem.target = self

        menu.addItem(.separator())

        let topAllItem = NSMenuItem(title: clean("PM_TOP_ALL"), action: #selector(toggleTopAll), keyEquivalent: "")
        topAllItem.state = PinConfig.shared.pinTop ? .on : .off
        topAllItem.target = self
        menu.addItem(topAllItem)

        let topThisItem = NSMenuItem(title: clean("PM_TOP"), action: #selector(toggleTopThis), keyEquivalent: "")
        topThisItem.state = isOnTop ? .on : .off
        topThisItem.target = self
        menu.addItem(topThisItem)

        let live = menu.addItem(withTitle: clean("G_PIN_LIVE_TEXT"), action: #selector(toggleLiveText), keyEquivalent: "")
        live.target = self
        live.state = OcrConfig.shared.pinLiveText ? .on : .off

        menu.addItem(.separator())

        let closeItem = NSMenuItem(title: clean("PM_CLOSE"), action: #selector(closePinAction), keyEquivalent: "\u{1b}")
        closeItem.keyEquivalentModifierMask = []
        closeItem.target = self
        menu.addItem(closeItem)

        let closeAllItem = NSMenuItem(title: clean("M_CLOSE_PINS"), action: #selector(closeAllPinsAction),
                                      keyEquivalent: "")
        closeAllItem.target = self
        menu.addItem(closeAllItem)

        menu.addItem(.separator())

        let prefsItem = NSMenuItem(title: clean("M_SETTINGS"), action: #selector(openPreferencesAction),
                                   keyEquivalent: "")
        prefsItem.target = self
        menu.addItem(prefsItem)

        return menu
    }

    func handleKeyDown(_ event: NSEvent) -> Bool {
        guard !isClosed, !isClickThrough, event.type == .keyDown else { return false }
        if let editorController {
            return editorController.handleKeyDown(event)
        }
        let code = Int(event.keyCode)
        let flags = event.modifierFlags.intersection([.command, .control, .option, .shift])

        if handleRecallShortcut(event) { return true }

        if code == kVK_Space && flags.isEmpty {
            if !event.isARepeat { beginEditing() }
            return true
        }
        if code == kVK_Escape && flags.isEmpty {
            if !event.isARepeat { escape() }
            return true
        }
        if panel.isKeyWindow, !contentView.isSelectingText,
           flags.intersection([.command, .control, .option]).isEmpty {
            let distance = CGFloat(flags.contains(.shift) ? 10 : 1) / max(1, panel.backingScaleFactor)
            let frame = imageFrame
            let origin: CGPoint?
            switch code {
            case kVK_LeftArrow: origin = CGPoint(x: frame.minX - distance, y: frame.minY)
            case kVK_RightArrow: origin = CGPoint(x: frame.minX + distance, y: frame.minY)
            case kVK_UpArrow: origin = CGPoint(x: frame.minX, y: frame.minY + distance)
            case kVK_DownArrow: origin = CGPoint(x: frame.minX, y: frame.minY - distance)
            default: origin = nil
            }
            if let origin {
                setImageFrame(CGRect(origin: origin, size: frame.size), display: true)
                return true
            }
        }
        guard !flags.intersection([.command, .control]).isEmpty, !flags.contains(.option) else { return false }
        if let transform = Transform.allCases.first(where: {
            $0.shortcut.code == code && $0.shortcut.shift == flags.contains(.shift)
        }) {
            applyTransform(transform)
            return true
        }
        if !flags.contains(.shift) {
            switch code {
            case kVK_ANSI_T:
                enableClickThrough()
                return true
            case kVK_ANSI_A:
                contentView.selectAll(nil)
                return true
            case kVK_ANSI_C:
                copyCurrentSelection()
                return true
            case kVK_ANSI_S:
                savePin()
                return true
            case kVK_ANSI_0, kVK_ANSI_Keypad0:
                resetView()
                return true
            default:
                break
            }
        }
        return false
    }
}
