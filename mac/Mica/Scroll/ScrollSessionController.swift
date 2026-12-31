import AppKit
import Carbon
import MicaCore
import ScreenCaptureKit

extension MmapImageBuffer {
    func owned() throws -> OwnedImg {
        guard let copy = OwnedImg(width: width, height: height) else { throw CocoaError(.fileReadTooLarge) }
        memcpy(copy.raw.px, pixels, width * height * 4)
        return copy
    }
}

extension ScrollCaptureRequest {
    init(adjusting original: Self, selection: CGRect, windows: [WindowCandidate]) {
        displayID = original.displayID
        display = original.display
        scale = original.scale
        colorSpace = original.colorSpace
        geometry = original.geometry
        self.selection = selection
        let center = CGPoint(x: selection.midX, y: selection.midY)
        hand = center
        window = windows.first { $0.quartzBounds.contains(center) }
    }
}

extension ScrollSessionCallbacks {
    @MainActor func output(_ action: ScrollAction, picture: MmapImageBuffer, request: ScrollCaptureRequest) throws -> Bool {
        let defaults = AppConfig.shared.defaults
        let name = FileNaming(defaults: defaults, window: request.window)
        let space = request.colorSpace
        guard let image = picture.image(space: space) else { throw CocoaError(.fileReadUnknown) }
        if action == .save {
            NSApp.activate()
            let saved = try onSave(image, name)
            if saved { onShelfOutput(image) }
            return saved
        }
        let size = CGSize(width: CGFloat(picture.width) / request.scale, height: CGFloat(picture.height) / request.scale)
        if action == .copy {
            try MicaSurface.copyToPasteboard(image, pointSize: size, to: pasteboard)
            onShelfOutput(image)
        }
        if action == .pin {
            let source = request.geometry.toAppKit(request.selection)
            let screen = NSScreen.screens.first { $0.displayID == request.displayID }
            let visible = screen?.visibleFrame ?? request.geometry.toAppKit(request.display)
            let fit = min(1, 0.9 * visible.width / size.width, 0.9 * visible.height / size.height)
            let zoom = CGFloat(zoom_limit(Int32(picture.width), Int32(picture.height), Float(fit)))
            let width = max(1, (size.width * zoom).rounded())
            let height = max(1, (size.height * zoom).rounded())
            let x = max(visible.minX, min(source.midX - width / 2, visible.maxX - width))
            let y = min(visible.maxY - height, max(visible.minY, source.midY - height / 2))
            let frame = CGRect(x: x.rounded(), y: y.rounded(), width: width, height: height)
            onPin(try picture.owned(), space, request.scale, frame, nil, nil)
        }
        if defaults.bool(forKey: "also_save") {
            onAutoSave(image, name)
            if action != .copy { onShelfOutput(image) }
        }
        return true
    }
}

@MainActor final class ScrollSessionController: ScrollSessionControlling {
    private var request: ScrollCaptureRequest
    private let callbacks: ScrollSessionCallbacks
    private let windows: (Set<CGWindowID>) -> [WindowCandidate]
    let frame: ScrollFramePanel
    let bar: ScrollBarPanel
    let preview = ScrollPreviewPanel()
    private var engine: ScrollStitchEngine?
    private var stream: SCStream?
    private var launch: Task<Void, Never>?
    private var reading: OcrPanelControlling?
    private var keys = [EventHotKeyRef]()
    private var handler: EventHandlerRef?
    private var changing = false
    private var closing = false
    private var modal = false
    private var copyPending = false
    private(set) var ready = false
    private(set) var lastUpdate: ScrollUpdate?
    private(set) var sourceRect = CGRect.zero

    init(request: ScrollCaptureRequest, callbacks: ScrollSessionCallbacks,
         windows: @escaping (Set<CGWindowID>) -> [WindowCandidate]) {
        self.request = request
        self.callbacks = callbacks
        self.windows = windows
        frame = ScrollFramePanel(request)
        bar = ScrollBarPanel(scale: request.scale, canEdit: callbacks.onOpenEditor != nil)
    }

    private var visible: CGRect {
        NSScreen.screens.first { $0.displayID == request.displayID }?.visibleFrame ?? request.geometry.toAppKit(request.display)
    }

    func start() {
        frame.onBegin = { [weak self] in
            guard let self, !self.changing, self.reading == nil, !self.modal, let engine = self.engine else { return false }
            return ScrollQueue.shared.sync {
                guard !engine.locked else { return false }
                engine.pauseAuto()
                engine.suspend(true)
                return true
            }
        }
        frame.onChange = { [weak self] area, finish in
            guard let self else { return }
            self.bar.place(near: self.request.geometry.toAppKit(area), in: self.visible)
            if finish {
                self.request = ScrollCaptureRequest(adjusting: self.request, selection: area, windows: self.windows([]))
                self.configure()
            }
        }
        bar.onAction = { [weak self] action, sideways in self?.perform(action, sideways: sideways) }
        installKeys()
        bar.place(near: request.geometry.toAppKit(request.selection), in: visible)
        showChrome()
        configure()
    }

    private func configure() {
        changing = true
        ready = false
        let previous = stream, old = engine
        stream = nil
        engine = nil
        let request = self.request
        let geometry = request.geometry
        let own = NSApp.windows.filter { $0 !== frame && ($0.isVisible || $0 === preview) }
        let chrome = Set(own.compactMap { CGWindowID(exactly: $0.windowNumber) })
        let next = ScrollStitchEngine(request: request, work: geometry.toQuartz(visible), bar: geometry.toQuartz(bar.frame),
                                      windows: { [windows] in windows(chrome) })
        next.onUpdate = { [weak self, weak next] update in
            guard let self, !self.closing, let next, self.engine === next else { return }
            self.ready = update.ready
            self.lastUpdate = update
            if update.locked && !self.frame.locked { self.frame.lock() }
            guard !self.modal else { return }
            self.preview.update(update, geometry: geometry)
            self.bar.update(update)
            if self.copyPending && self.ready && !self.changing {
                self.copyPending = false
                self.perform(.copy)
            }
        }
        next.onError = { [weak self, weak next] error in
            guard let self, let next, self.engine === next, !self.closing else { return }
            self.failed(error)
        }
        launch = Task {
            if let previous { try? await previous.stopCapture() }
            if let old { ScrollQueue.shared.sync { old.release() } }
            guard !closing else { return }
            do {
                let content = try await SCShareableContent.excludingDesktopWindows(false, onScreenWindowsOnly: false)
                guard !closing else { return }
                let apps = content.applications.filter { $0.processID == getpid() }
                guard !apps.isEmpty, let display = content.displays.first(where: { $0.displayID == request.displayID })
                else { throw CocoaError(.fileReadUnknown) }
                let filter = SCContentFilter(display: display, excludingApplications: apps, exceptingWindows: [])
                if #available(macOS 14.2, *) { filter.includeMenuBar = true }
                try ScrollQueue.shared.sync { try next.open() }
                engine = next
                let config = next.configuration()
                sourceRect = config.sourceRect
                let capture = SCStream(filter: filter, configuration: config, delegate: next)
                stream = capture
                try capture.addStreamOutput(next, type: .screen, sampleHandlerQueue: ScrollQueue.shared)
                try await capture.startCapture()
                changing = false
                if copyPending && ready && !closing {
                    copyPending = false
                    perform(.copy)
                }
            } catch {
                if !closing { failed(error) }
            }
        }
    }

    private func failed(_ error: Error) {
        NSLog("Scrolling capture: %@", error.localizedDescription)
        callbacks.showToast("LONG_INIT_FAILED", frame.frame)
        close()
    }

    private func installKeys() {
        var type = EventTypeSpec(eventClass: OSType(kEventClassKeyboard), eventKind: UInt32(kEventHotKeyPressed))
        let result = InstallEventHandler(GetApplicationEventTarget(), { _, event, context in
            var key = EventHotKeyID()
            let status = GetEventParameter(event, EventParamName(kEventParamDirectObject),
                                           EventParamType(typeEventHotKeyID), nil, MemoryLayout<EventHotKeyID>.size,
                                           nil, &key)
            guard status == noErr, key.signature == 0x4D534352 else { return OSStatus(eventNotHandledErr) }
            let owner = Unmanaged<ScrollSessionController>.fromOpaque(context!).takeUnretainedValue()
            MainActor.assumeIsolated { owner.perform(key.id == kVK_Escape ? .close : .copy) }
            return noErr
        }, 1, &type, Unmanaged.passUnretained(self).toOpaque(), &handler)
        if result != noErr { NSLog("Scroll key handler failed (%d)", result) }
        enableKeys()
    }

    private func enableKeys() {
        for code in [kVK_Escape, kVK_Return, kVK_ANSI_KeypadEnter] {
            let id = EventHotKeyID(signature: 0x4D534352, id: UInt32(code))
            var ref: EventHotKeyRef?
            let status = RegisterEventHotKey(UInt32(code), 0, id, GetApplicationEventTarget(),
                                              OptionBits(kEventHotKeyExclusive), &ref)
            if let ref { keys.append(ref) }
            if status != noErr { NSLog("Scroll hotkey %d failed (%d)", code, status) }
        }
    }

    private func disableKeys() {
        for ref in keys { UnregisterEventHotKey(ref) }
        keys.removeAll()
    }

    func perform(_ action: ScrollAction, sideways: Bool = false) {
        guard !closing, !modal else { return }
        if let reading {
            reading.close()
            if action == .ocr || action == .ocrCopy { return }
        }
        guard let engine, !changing, ready else {
            if action == .close { close() }
            if action == .copy { copyPending = true }
            return
        }
        let paused = ScrollQueue.shared.sync { engine.pauseAuto() }
        if action == .auto {
            if !paused {
                let trusted = PermissionState.accessibilityGranted
                ScrollQueue.shared.async { engine.autoScroll(authorized: trusted, sideways: sideways) }
            }
            return
        }
        if action == .close && paused { return }
        ScrollQueue.shared.sync { engine.suspend(true) }
        disableKeys()
        modal = true
        if action == .save || action == .close {
            hideChrome()
        }
        if action == .close {
            if !AppConfig.shared.defaults.bool(forKey: "exit_ask") || callbacks.onConfirmExit() {
                close()
                return
            }
            resume()
            return
        }
        do {
            let edit = action == .edit && callbacks.onOpenEditor != nil
            guard let picture = ScrollQueue.shared.sync(execute: { engine.picture(detach: edit) })
            else { throw CocoaError(.fileReadTooLarge) }
            if edit {
                finish(edit: picture)
                return
            }
            if action == .ocr || action == .ocrCopy {
                let image = try picture.owned()
                let panel = callbacks.makeOcrPanel()
                panel.onClose = { [weak self] copied in
                    guard let self else { return }
                    self.reading = nil
                    copied ? self.close() : self.resume()
                }
                reading = panel
                modal = false
                let beside = preview.isVisible ? frame.frame.union(preview.frame) : frame.frame
                panel.show(image, space: request.colorSpace, beside: beside, pasteboard: callbacks.pasteboard,
                           direct: action == .ocrCopy)
                return
            }
            if try callbacks.output(action, picture: picture, request: request) {
                close()
                return
            }
        } catch {
            callbacks.showToast(action == .save ? "OV_SAVE_FAILED" : "COPY_FAILED", frame.frame)
        }
        resume()
    }

    func hideChrome() {
        for panel in [frame, bar, preview] { panel.orderOut(nil) }
    }

    func showChrome() {
        frame.orderFrontRegardless()
        bar.orderFrontRegardless()
        if let lastUpdate {
            preview.update(lastUpdate, geometry: request.geometry)
            bar.update(lastUpdate)
        }
    }

    private func resume() {
        guard !closing, let engine else { return }
        modal = false
        enableKeys()
        showChrome()
        ScrollQueue.shared.sync { engine.suspend(false) }
    }

    func close() { finish(edit: nil) }

    private func finish(edit: MmapImageBuffer?) {
        guard !closing else { return }
        closing = true
        disableKeys()
        if let handler { RemoveEventHandler(handler) }
        handler = nil
        reading?.onClose = nil
        reading?.close()
        reading = nil
        frame.lock()
        for panel in [frame, bar, preview] { panel.close() }
        if let engine { ScrollQueue.shared.sync { engine.suspend(true) } }
        Task {
            await launch?.value
            if let stream { try? await stream.stopCapture() }
            stream = nil
            lastUpdate = nil
            if let engine { ScrollQueue.shared.sync { engine.release() } }
            self.engine = nil
            if let edit, let open = callbacks.onOpenEditor {
                open(request, edit, callbacks)
                return
            }
            callbacks.onEnd()
        }
    }
}
