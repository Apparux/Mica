import AppKit
import AVFoundation
import Carbon

@MainActor final class RecordSessionController: RecordSessionControlling {
    private let callbacks: RecordSessionCallbacks
    private let connect: (RecordCaptureEngine) async throws -> Void
    let frame: RecordFramePanel
    let bar = RecordBarPanel()
    private var counter: RecordCountdownPanel?
    private var timer: Timer?
    private var remaining = 0
    private var launch: Task<Void, Never>?
    private var streamUpdate: Task<Void, Never>?
    private var pendingCursor: Bool?
    private var resuming = false
    private var monitor: Any?
    private var handler: EventHandlerRef?
    private(set) var keys = [Int: EventHotKeyRef]()
    private(set) var request: RecordRequest
    private(set) var config = RecordConfig.current
    private(set) var state = RecordSessionState.ready
    private(set) var engine: RecordCaptureEngine?
    private(set) var muted = false
    private(set) var ended = false
    var isFrameVisible: Bool { frame.isVisible }
    var isBarVisible: Bool { bar.isVisible }
    #if MICA_SELF_TEST
    var testIsUpdating: Bool { resuming || pendingCursor != nil || streamUpdate != nil }
    #endif

    init(request: RecordRequest, callbacks: RecordSessionCallbacks,
         connect: @escaping (RecordCaptureEngine) async throws -> Void = { try await $0.start() }) {
        self.request = request
        self.callbacks = callbacks
        self.connect = connect
        frame = RecordFramePanel(request)
    }

    private var screen: NSScreen {
        NSScreen.screens.first { $0.displayID == request.displayID } ?? NSScreen.screens[0]
    }

    private var area: CGRect { request.geometry.toAppKit(request.selection) }

    func start() {
        RecordToastPanel.current?.close()
        frame.onChange = { [weak self] request in
            guard let self else { return }
            self.request.resize(to: request.pixels)
            if state == .ready { bar.dimensions(self.request) }
            if state == .recording { updateStream() }
            bar.place(near: area, in: screen.visibleFrame)
        }
        bar.onAction = { [weak self] action, index in self?.perform(action, index: index) }
        let center = NSWorkspace.shared.notificationCenter
        for event in [NSWorkspace.willSleepNotification, NSWorkspace.screensDidSleepNotification] {
            center.addObserver(self, selector: #selector(interrupt), name: event, object: nil)
        }
        installHandler()
        transition(.ready)
    }

    private func transition(_ next: RecordSessionState) {
        state = next
        registerKeys()
        frame.show(next)
        refreshBar()
        updateBarVisibility()
        callbacks.onState(next)
    }

    private func refreshBar() {
        bar.render(state, request: request, config: config, muted: muted)
        if state == .ready || state == .countdown { bar.place(near: area, in: screen.visibleFrame) }
        if state.live { updateStats() }
    }

    private func updateBarVisibility() {
        let hidden = state == .recording && config.hideBar && callbacks.canStopExternally()
        if hidden && bar.isVisible { bar.orderOut(nil) }
        if !hidden && !bar.isVisible { bar.orderFrontRegardless() }
    }

    private func updateStats() {
        guard let engine else { return }
        let bytes = (try? engine.workingURL.resourceValues(forKeys: [.fileSizeKey]))?.fileSize ?? 0
        bar.update(duration: engine.duration, bytes: bytes)
    }

    func perform(_ action: RecordAction, index: Int = 0) {
        guard state != .saving else { return }
        if action == .start && !state.live { return begin() }
        if action == .cancel && !state.live { return finish(save: false) }
        if action == .discard && state.live { return finish(save: false) }
        if state.live {
            switch action {
            case .pause: togglePause()
            case .stop: stop()
            case .cursor:
                pendingCursor = !(pendingCursor ?? config.cursor)
                updateStream()
            case .mute:
                muted.toggle()
                engine?.setMuted(muted)
                refreshBar()
            default: break
            }
            return
        }
        guard state == .ready, launch == nil else { return }
        switch action {
        case .format: request.format = RecordFormat.allCases[index]
        case .rate where request.format == .mp4: config.fps = RecordConfig.videoRates[index]
        case .rate: config.gifFPS = RecordConfig.gifRates[index]
        case .audio: config.audio = RecordAudioMode.allCases[index]
        case .cursor: config.cursor.toggle()
        case .hdr where request.supportsHDR: config.hdr.toggle()
        case .highlight: config.clickFX.toggle()
        case .countdown: config.countdown = config.countdown == 0 ? 3 : 0
        default: return
        }
        refreshBar()
    }

    private func begin() {
        guard launch == nil else { return }
        if state == .ready && config.countdown > 0 {
            transition(.countdown)
            remaining = config.countdown
            let countdown = RecordCountdownPanel()
            countdown.skip = { [weak self] in self?.begin() }
            counter = countdown
            countdown.show(remaining, in: area)
            let clock = Timer(timeInterval: 1, repeats: true) { [weak self] _ in
                MainActor.assumeIsolated { self?.tick() }
            }
            timer = clock
            RunLoop.main.add(clock, forMode: .common)
            return
        }
        timer?.invalidate()
        timer = nil
        counter?.close()
        counter = nil
        frame.stopTracking()
        launch = Task { [self] in
            defer { launch = nil }
            var preferences = config
            preferences.hdr = RecordConfig.current.hdr
            RecordConfig.current = preferences
            if request.format == .mp4 && config.audio.microphone {
                let status = PermissionState.microphoneStatus
                let granted = status == .notDetermined ? await PermissionState.requestMicrophoneAccess() : status == .authorized
                guard !Task.isCancelled else { return }
                if !granted { microphoneUnavailable() }
            }
            guard !Task.isCancelled else { return }
            do {
                let name = FileNaming(defaults: AppConfig.shared.defaults, window: nil)
                let url = try FileNaming.resolveUniqueFileURL(dir: name.recordingDirectory(), baseName: name.baseName,
                                                               ext: request.format.rawValue)
                let engine = try await RecordCaptureEngine.launch(
                    request: request, config: config, url: url,
                    microphoneUnavailable: { [weak self] in self?.microphoneUnavailable() }, connect: connect)
                self.engine = engine
                guard !Task.isCancelled else { return }
                engine.onInterrupt = { [weak self] in self?.interrupt() }
                config.hdr = engine.isHDR
                transition(.recording)
                bar.place(near: area, in: screen.visibleFrame)
                if engine.didInterrupt { return interrupt() }
                trackClicks()
                timer = Timer.scheduledTimer(withTimeInterval: 1, repeats: true) { [weak self] _ in
                    MainActor.assumeIsolated {
                        self?.updateBarVisibility()
                        self?.updateStats()
                    }
                }
            } catch {
                if !Task.isCancelled { finish(save: true, interrupted: true, failed: true) }
            }
        }
    }

    private func tick() {
        remaining -= 1
        if remaining == 0 { return begin() }
        counter?.show(remaining, in: area)
    }

    static func microphoneAlert() -> NSAlert {
        let alert = NSAlert()
        alert.window.collectionBehavior = [.moveToActiveSpace, .fullScreenAuxiliary]
        alert.messageText = L10n.tr("MAC_MIC_TITLE")
        alert.informativeText = L10n.tr("MAC_MIC_DENIED")
        alert.addButton(withTitle: L10n.tr("OK_BTN"))
        alert.addButton(withTitle: L10n.tr("MAC_PERM_OPEN_SETTINGS"))
        return alert
    }

    private func microphoneUnavailable() {
        guard state != .saving else { return }
        config.audio = config.audio.systemAudio ? .system : .off
        NSApp.activate()
        if Self.microphoneAlert().runModal() == .alertSecondButtonReturn { PermissionState.openMicrophoneSettings() }
        if state.live { refreshBar() }
    }

    // Coalesce drag events and cursor changes into one ordered stream of configuration updates.
    private func updateStream() {
        guard streamUpdate == nil, let engine else { return }
        streamUpdate = Task { [self] in
            defer { streamUpdate = nil }
            await launch?.value
            do {
                while !Task.isCancelled {
                    let current = engine.currentRequest
                    let target = state == .recording || resuming ? request : current
                    let cursor = pendingCursor ?? config.cursor
                    if target.pixels == current.pixels && cursor == config.cursor { break }
                    try await engine.update(target, cursor: cursor)
                    guard !Task.isCancelled else { return }
                    if cursor != config.cursor {
                        config.cursor = cursor
                        RecordConfig.current.cursor = cursor
                        trackClicks()
                        refreshBar()
                    }
                }
                pendingCursor = nil
                if resuming && !Task.isCancelled {
                    resuming = false
                    engine.setPaused(false)
                    transition(.recording)
                }
            } catch {
                guard !Task.isCancelled else { return }
                resuming = false
                pendingCursor = nil
                request = engine.currentRequest
                frame.restore(request)
                refreshBar()
                bar.place(near: area, in: screen.visibleFrame)
                updateBarVisibility()
            }
        }
    }

    private func trackClicks() {
        if let monitor { NSEvent.removeMonitor(monitor) }
        monitor = nil
        guard !config.hdr && config.cursor && config.clickFX else { return }
        monitor = NSEvent.addGlobalMonitorForEvents(matching: [.leftMouseDown, .rightMouseDown]) { [weak self] event in
            guard let self, state == .recording, let point = event.cgEvent?.location else { return }
            engine?.click(point, right: event.type == .rightMouseDown)
        }
    }

    func togglePause() {
        guard state.live, !resuming, let engine else { return }
        if state == .paused && (streamUpdate != nil || engine.currentRequest.pixels != request.pixels) {
            resuming = true
            updateStream()
            return
        }
        let paused = state == .recording
        engine.setPaused(paused)
        transition(paused ? .paused : .recording)
    }

    func stop() { finish(save: state.live) }
    @objc func interrupt() { finish(save: state.live, interrupted: true) }

    private func finish(save: Bool, interrupted: Bool = false, failed: Bool = false) {
        guard state != .saving else { return }
        state = .saving
        removeKeys()
        if let handler { RemoveEventHandler(handler) }
        handler = nil
        if let monitor { NSEvent.removeMonitor(monitor) }
        monitor = nil
        NSWorkspace.shared.notificationCenter.removeObserver(self)
        timer?.invalidate()
        timer = nil
        counter?.close()
        counter = nil
        frame.stopTracking()
        if save {
            refreshBar()
            updateBarVisibility()
        }
        callbacks.onState(.saving)
        let time = RecordCaptureEngine.now
        let starting = launch, updating = streamUpdate
        starting?.cancel()
        updating?.cancel()
        Task { [self] in
            await starting?.value
            await updating?.value
            let result: RecordResult?
            do {
                result = try await engine?.finish(save: save, at: time)
            } catch {
                callbacks.showMessage("REC_FAILED")
                return complete(nil, interrupted: interrupted)
            }
            if result == nil && (failed || save) {
                callbacks.showMessage(interrupted && !failed ? "MAC_REC_INTERRUPTED" : "REC_FAILED")
            }
            complete(result, interrupted: interrupted)
        }
    }

    private func complete(_ result: RecordResult?, interrupted: Bool) {
        engine = nil
        frame.close()
        bar.close()
        if let result {
            RecordToastPanel.show(result, on: screen, board: callbacks.pasteboard, interrupted: interrupted)
        }
        Self.releaseRecordingBuffers()
        ended = true
        callbacks.onEnd(result)
    }

    static func releaseRecordingBuffers() {
        DrawQueue.sync { DrawQueue.releaseScratch() }
        MemoryReclaim.flushDeferred()
        DispatchQueue.main.async { MemoryReclaim.flushDeferred() }
    }

    private func installHandler() {
        var type = EventTypeSpec(eventClass: OSType(kEventClassKeyboard), eventKind: UInt32(kEventHotKeyPressed))
        let status = InstallEventHandler(GetApplicationEventTarget(), { _, event, context in
            var key = EventHotKeyID()
            let code = GetEventParameter(event, EventParamName(kEventParamDirectObject),
                                         EventParamType(typeEventHotKeyID), nil, MemoryLayout<EventHotKeyID>.size,
                                         nil, &key)
            guard code == noErr, key.signature == 0x4d524543 else { return OSStatus(eventNotHandledErr) }
            let owner = Unmanaged<RecordSessionController>.fromOpaque(context!).takeUnretainedValue()
            MainActor.assumeIsolated {
                switch Int(key.id) {
                case kVK_Escape: owner.perform(.cancel)
                case kVK_ANSI_P: owner.togglePause()
                default: owner.perform(.start)
                }
            }
            return noErr
        }, 1, &type, Unmanaged.passUnretained(self).toOpaque(), &handler)
        if status != noErr { NSLog("Recording key handler failed (%d)", status) }
    }

    private func registerKeys() {
        removeKeys()
        for code in state.live ? [kVK_ANSI_P] : [kVK_Return, kVK_ANSI_KeypadEnter, kVK_Escape] {
            let id = EventHotKeyID(signature: 0x4d524543, id: UInt32(code))
            let flags = code == kVK_ANSI_P ? UInt32(controlKey | shiftKey) : 0
            var key: EventHotKeyRef?
            let status = RegisterEventHotKey(UInt32(code), flags, id, GetApplicationEventTarget(),
                                              OptionBits(kEventHotKeyExclusive), &key)
            keys[code] = key
            if status != noErr { NSLog("Recording hotkey %d failed (%d)", code, status) }
        }
    }

    private func removeKeys() {
        for key in keys.values { UnregisterEventHotKey(key) }
        keys.removeAll()
    }
}
