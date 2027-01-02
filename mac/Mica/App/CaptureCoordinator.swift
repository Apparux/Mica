import AppKit
import MicaCore
import UniformTypeIdentifiers
import os

@MainActor final class CaptureCoordinator: NSObject {
    let countdown = DelayCountdownController()
    private let capturer = ScreenCapturer()
    let session = OverlaySessionController()
    private var capture: Task<Void, Never>?
    private(set) var captureSerial = 0
    private(set) var prepareTask: Task<Void, Never>?
    private(set) var recording: RecordSessionControlling?
    var makeRecording: (RecordRequest, RecordSessionCallbacks) -> RecordSessionControlling = {
        RecordSessionController(request: $0, callbacks: $1)
    }
    var canStopRecording: () -> Bool = { false }
    var onRecordChange: (() -> Void)?
    var onActivityChange: (() -> Void)?
    var onTranslateOCR: ((OwnedImg, CGColorSpace, [TranslateOcrLine], CGRect) -> Void)?
    var onShelfOutput: ((CGImage) -> Void)? {
        get { session.onShelfOutput }
        set { session.onShelfOutput = newValue }
    }
    private var afterRecording: (() -> Void)?
    private var scroll: ScrollSessionControlling?
    private var scrollEditor: ScrollEditWindowController?
    private var afterScroll: (() -> Void)?
    var isScrollActive: Bool { scroll != nil || scrollEditor != nil }
    private(set) var isQuickCapturing = false
    var isOverlayActive: Bool { capture != nil }
    private var layout = [CGDirectDisplayID: CGRect]()
    private var scales = [CGDirectDisplayID: CGFloat]()
    private let files = DispatchQueue(label: "io.github.dark-hxx.Mica.save", qos: .utility)
    var visiblePinWindowIDs: (() -> Set<CGWindowID>)?
    var onPin: CapturePinHandler? {
        get { session.onPin }
        set { session.onPin = newValue }
    }

    override init() {
        super.init()
        session.onRecord = { [weak self] request in self?.startRecording(request) }
        session.onLongCapture = { [weak self] request in self?.startScroll(request) }
        session.scanQr = QrScanner.scan
        session.detectPrivacy = PrivacyRedactor.detect
        session.makeQrCapsule = { items, board, scale, finish in
            QrCapsuleView(items: items, pasteboard: board, image: AnnotationRenderer(scale: scale).icon(IC_QR),
                          finish: finish)
        }
        session.makeRuler = { RulerOverlaySession() }
        session.makeLiveText = { LiveTextSession() }
        session.showToast = { OcrToastPanel.show($0, near: $1) }
        session.makeEditor = { image, space, scale, snapshot in
            let editor = AnnotationSession(baseImg: image, colorSpace: space, scale: scale, annotations: [], isPictureMode: false, toolbarSnapshot: snapshot)
            editor?.makeOcrPanel = { OcrPanelController() }
            return editor
        }
        session.makeReplayEditor = { image, space, scale, snapshot, annotations in
            let editor = AnnotationSession(baseImg: image, colorSpace: space, scale: scale,
                                           annotations: annotations, isPictureMode: false,
                                           toolbarSnapshot: snapshot)
            editor?.makeOcrPanel = { OcrPanelController() }
            return editor
        }
        session.onEnd = { [weak self] in
            self?.captureSerial += 1
            self?.prepareTask?.cancel()
            self?.prepareTask = nil
            self?.capture?.cancel()
            self?.capture = nil
            self?.onActivityChange?()
        }
        session.onSave = { [weak self] image, name in try self?.save(image, name: name) == true }
        session.onAutoSave = { [weak self] image, name in
            self?.savePNG(image, name: name, notifyOn: nil)
        }
        countdown.onCapture = { [weak self] in self?.startCapture() }
        NotificationCenter.default.addObserver(self, selector: #selector(updateDisplays),
                                               name: NSApplication.didChangeScreenParametersNotification, object: nil)
        updateDisplays()
    }

    deinit { NotificationCenter.default.removeObserver(self) }

    @objc private func updateDisplays() {
        displayLayoutChanged(NSScreen.screens)
    }

    func displayLayoutChanged(_ screens: [NSScreen]) {
        let frames = Dictionary(uniqueKeysWithValues: screens.map { ($0.displayID, $0.frame) })
        let newScales = Dictionary(uniqueKeysWithValues: screens.map { ($0.displayID, $0.backingScaleFactor) })
        guard frames != layout || newScales != scales else { return }
        recording?.interrupt()
        scales = newScales
        if isScrollActive && frames != layout { scroll?.close() }
        if capture != nil && frames != layout { session.teardown() }
        if countdown.secondsRemaining > 0 && frames != layout { countdown.cancel() }
        layout = frames
        capturer.warmUpTopologyIfPermitted()
    }

    private func startRecording(_ request: RecordRequest) {
        guard recording == nil, !isScrollActive, !isQuickCapturing else { return }
        let callbacks = RecordSessionCallbacks(
            pasteboard: session.pasteboard ?? .general,
            onState: { [weak self] _ in
                self?.onRecordChange?()
                self?.onActivityChange?()
            },
            onEnd: { [weak self] _ in
                guard let self else { return }
                recording = nil
                onRecordChange?()
                onActivityChange?()
                afterRecording?()
                afterRecording = nil
            },
            showMessage: { OcrToastPanel.show($0, near: request.geometry.toAppKit(request.selection)) },
            canStopExternally: canStopRecording)
        let controller = makeRecording(request, callbacks)
        recording = controller
        controller.start()
        onActivityChange?()
    }

    func toggleRecording() {
        guard let recording else {
            performOnSelection(.selection(.record(.mp4)))
            return
        }
        if recording.state.live { return recording.stop() }
        if let screen = NSScreen.screens.first { OcrToastPanel.show("REC_BUSY", near: screen.frame) }
    }

    private func startScroll(_ request: ScrollCaptureRequest) {
        guard recording == nil else { return }
        let callbacks = ScrollSessionCallbacks(
            pasteboard: session.pasteboard ?? .general, makeOcrPanel: { [weak self] in
                let panel = OcrPanelController()
                panel.onTranslate = { [weak self, weak panel] image, space, lines, frame in
                    panel?.close()
                    self?.onTranslateOCR?(image, space, lines, frame)
                }
                return panel
            },
            onPin: session.onPin!, onSave: session.onSave!, onAutoSave: session.onAutoSave!,
            onShelfOutput: { [weak self] in self?.onShelfOutput?($0) },
            onConfirmExit: OverlayDialogs.confirmExit, showToast: session.showToast!,
            onEnd: { [weak self] in
                self?.scroll = nil
                self?.scrollEditor = nil
                self?.onActivityChange?()
                self?.afterScroll?()
                self?.afterScroll = nil
            }, onOpenEditor: { [weak self] request, picture, callbacks in
                guard let self, self.afterScroll == nil else {
                    callbacks.onEnd()
                    return
                }
                let editor = ScrollEditWindowController(request: request, picture: picture, callbacks: callbacks)
                self.scroll = nil
                self.scrollEditor = editor
                editor.show()
            })
        let pins = visiblePinWindowIDs?() ?? []
        let controller = ScrollSessionController(request: request, callbacks: callbacks) { chrome in
            ScreenCapturer.windowCandidates(includingSelfWindowIDs: chrome.union(pins))
        }
        scroll = controller
        onActivityChange?()
        controller.start()
    }

    func endSessions(completion: @escaping () -> Void) -> NSApplication.TerminateReply {
        if let recording {
            afterRecording = completion
            recording.stop()
            return .terminateLater
        }
        if let editor = scrollEditor {
            guard editor.windowShouldClose(editor.window!) else { return .terminateCancel }
            editor.close()
            return .terminateNow
        }
        guard let scroll else { return .terminateNow }
        afterScroll = completion
        scroll.close()
        return .terminateLater
    }

    func startCountdown(seconds: Int) {
        guard recording == nil, capture == nil, !isQuickCapturing, !isScrollActive else { return }
        if countdown.secondsRemaining > 0 {
            countdown.captureNow()
            return
        }
        guard let cursor = DisplayGeometry.screenUnderPoint(NSEvent.mouseLocation, in: NSScreen.screens) else { return }
        countdown.start(seconds: seconds, on: cursor).orderFrontRegardless()
        refreshCaptureFilter()
    }

    private func refreshCaptureFilter() {
        guard !capturer.hasExcludedSelf else { return }
        // Ensure self-exclusion is populated if launch-time enumeration ran before permission was granted.
        CATransaction.flush()
        capturer.warmUpTopologyIfPermitted()
    }

    func startCapture(mode: OverlayMode = .selection, action: AnnotationAction? = nil, hdrOutput: Bool? = nil) {
        guard recording == nil, capture == nil, !isQuickCapturing, !isScrollActive else { return }
        prepareTask?.cancel()
        prepareTask = nil
        captureSerial += 1
        let serial = captureSerial
        if countdown.secondsRemaining > 0 { countdown.cancel() }
        let screens = NSScreen.screens
        guard let cursor = DisplayGeometry.screenUnderPoint(NSEvent.mouseLocation, in: screens) else { return }
        let interval = ScreenCapturer.poster.beginInterval("HotkeyToFreeze")
        let geometry = DisplayGeometry(screens: screens)
        let desktop = screens.reduce(CGRect.null) { $0.union(geometry.toQuartz($1.frame)) }
        let pinIDs = visiblePinWindowIDs?() ?? []
        session.begin(geometry: geometry, desktop: desktop, mode: mode, action: action)
        prepareTask = Task { @MainActor [weak self] in
            await Task.yield()
            guard let self else { return }
            guard !Task.isCancelled, self.captureSerial == serial, self.capture != nil else {
                if self.captureSerial == serial { self.prepareTask = nil }
                return
            }
            self.session.prepare(screens: [cursor])
            if self.captureSerial == serial { self.prepareTask = nil }
        }
        capture = Task(priority: .high) {
            do {
                try await capturer.capture(interval: interval, geometry: geometry, screens: screens, cursor: cursor,
                                           visiblePinWindowIDs: pinIDs, hdrOutput: hdrOutput,
                                           present: session.present, candidates: { candidates in
                    session.updateWindows(candidates, cursor: cursor)
                })
            } catch {
                if Task.isCancelled {
                    if captureSerial == serial {
                        prepareTask?.cancel()
                        prepareTask = nil
                        capture = nil
                        onActivityChange?()
                    }
                    return
                }
                session.teardown()
                NSApp.presentError(error)
            }
        }
        onActivityChange?()
    }

    func performOnSelection(_ action: AnnotationAction) {
        guard recording == nil else { return }
        if isOverlayActive {
            session.performOnSelection(action)
            return
        }
        startCapture(action: action)
    }

    func quickCapture() {
        guard recording == nil, capture == nil, !isQuickCapturing, !isScrollActive else { return }
        if countdown.secondsRemaining > 0 { countdown.cancel() }
        let point = NSEvent.mouseLocation
        let screens = NSScreen.screens
        guard let screen = DisplayGeometry.screenUnderPoint(point, in: screens) else { return }
        let geometry = DisplayGeometry(screens: screens)
        let date = Date()
        let pinIDs = visiblePinWindowIDs?() ?? []
        isQuickCapturing = true
        onActivityChange?()
        Task(priority: .high) {
            defer {
                isQuickCapturing = false
                onActivityChange?()
            }
            do {
                let (snapshot, window) = try await capturer.captureCursorScreen(screen, at: point, geometry: geometry,
                                                                                visiblePinWindowIDs: pinIDs)
                let name = FileNaming(defaults: AppConfig.shared.defaults, window: window, date: date)
                let image = try MicaSurface.exportImage(snapshot.cgImage, hdr: AppConfig.shared.hdrOutput)
                savePNG(image, name: name, notifyOn: screen)
            } catch {
                QuickToastPanel.show(on: screen, saved: nil)
                refreshCaptureFilter()
            }
        }
    }

    func flushSaves() {
        files.sync {}
    }

    @discardableResult
    func pinActiveOverlayIfNeeded() -> Bool {
        guard isOverlayActive else { return false }
        session.pinActiveSelection()
        return true
    }

    func presentSaveDialog(_ image: CGImage, quartzCenter: CGPoint) throws -> Bool {
        let candidate = ScreenCapturer.windowCandidates().first { $0.quartzBounds.contains(quartzCenter) }
        let name = FileNaming(defaults: AppConfig.shared.defaults, window: candidate)
        NSApp.activate()
        return try save(image, name: name)
    }

    private func savePNG(_ image: CGImage, name: FileNaming, notifyOn screen: NSScreen?) {
        let finish: @MainActor @Sendable (URL?) -> Void = { url in
            if url != nil {
                guard screen != nil else { return }
                self.onShelfOutput?(image)
            }
            if let target = screen ?? DisplayGeometry.screenUnderPoint(NSEvent.mouseLocation, in: NSScreen.screens) {
                QuickToastPanel.show(on: target, saved: url)
                self.refreshCaptureFilter()
            }
        }
        files.async {
            do {
                let url = try FileNaming.resolveUniqueFileURL(dir: name.directory(), baseName: name.baseName, ext: "png")
                try MicaSurface.writeImage(image, format: .png, to: url)
                DispatchQueue.main.async { finish(url) }
            } catch {
                DispatchQueue.main.async { finish(nil) }
            }
        }
    }

    private func save(_ image: CGImage, name: FileNaming) throws -> Bool {
        let panel = NSSavePanel()
        let defaults = AppConfig.shared.defaults
        let dir = try name.directory(lastPath: defaults.string(forKey: "last_dir")!)
        panel.title = L10n.tr("SAVE_TITLE")
        panel.directoryURL = dir
        panel.canCreateDirectories = true
        panel.allowedContentTypes = [.png]
        panel.isExtensionHidden = false
        panel.nameFieldStringValue = try FileNaming.resolveUniqueFileURL(dir: dir, baseName: name.baseName,
                                                                        ext: "png").lastPathComponent
        let formats = NSPopUpButton(frame: CGRect(x: 0, y: 0, width: 164, height: 30))
        formats.addItems(withTitles: ["PNG", "JPEG"])
        formats.target = panel
        formats.action = #selector(NSSavePanel.changeMicaFormat(_:))
        panel.accessoryView = formats
        guard panel.runModal() == .OK, let url = panel.url else { return false }
        let isJPEG = formats.indexOfSelectedItem == 1 || ["jpg", "jpeg"].contains(url.pathExtension.lowercased())
        let format: MicaSurface.ImageFormat = isJPEG ? .jpeg(quality: 0.92) : .png
        try MicaSurface.writeImage(image, format: format, to: url)
        defaults.set(url.deletingLastPathComponent().path, forKey: "last_dir")
        return true
    }
}

private extension ScreenCapturer {
    func captureCursorScreen(_ screen: NSScreen, at point: CGPoint, geometry: DisplayGeometry,
                             visiblePinWindowIDs: Set<CGWindowID>) async throws
        -> (DisplaySnapshot, WindowCandidate?) {
        let cursor = geometry.toQuartz(AppKitPt(point: point)).point
        var snapshot: DisplaySnapshot?
        var window: WindowCandidate?
        try await capture(interval: Self.poster.beginInterval("HotkeyToFreeze"), geometry: geometry,
                          screens: [screen], cursor: screen, visiblePinWindowIDs: visiblePinWindowIDs,
                          present: { snapshot = $0 },
                          candidates: { window = $0.first { $0.quartzBounds.contains(cursor) } })
        return (snapshot!, window)
    }
}

private extension NSSavePanel {
    @objc func changeMicaFormat(_ sender: NSPopUpButton) {
        let type: UTType = sender.indexOfSelectedItem == 0 ? .png : .jpeg
        let base = (nameFieldStringValue as NSString).deletingPathExtension
        allowedContentTypes = [type]
        nameFieldStringValue = base + "." + type.preferredFilenameExtension!
    }
}
