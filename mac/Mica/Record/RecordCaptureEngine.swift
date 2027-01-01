import AVFoundation
import ScreenCaptureKit

final class RecordCaptureEngine: NSObject, SCStreamOutput, SCStreamDelegate {
    let video = DispatchQueue(label: "RecordVideoQueue", qos: .userInitiated)
    private var request: RecordRequest
    var currentRequest: RecordRequest { video.sync { request } }
    private let config: RecordConfig
    private let fps: Int
    private let mp4: RecordMp4Writer?
    private let gif: RecordGifEncoder?
    private var stream: SCStream?
    private var latest: CVPixelBuffer?
    private var minimumFrameTime = CMTime.invalid
    private var lastTime = CMTime.invalid
    private var ripples = RecordClickRipple()
    private var rippleTimer: DispatchSourceTimer?
    private var heartbeat: DispatchSourceTimer?
    private var closing = false
    private var interrupted = false
    let url: URL
    var onInterrupt: (@MainActor () -> Void)?
    var onMicrophoneUnavailable: (@MainActor () -> Void)?

    init(request: RecordRequest, config: RecordConfig, url: URL) throws {
        self.request = request
        self.config = config
        self.url = url
        fps = request.format == .mp4 ? config.fps : config.gifFPS
        mp4 = request.format == .mp4
            ? try RecordMp4Writer(url: url, width: request.width, height: request.height, fps: fps, audio: config.audio != .off)
            : nil
        gif = request.format == .gif
            ? try RecordGifEncoder(url: url, width: request.width, height: request.height, fps: fps)
            : nil
    }

    static var now: CMTime { CMClockGetTime(CMClockGetHostTimeClock()) }
    private var timeline: RecordTimeline { mp4?.timeline ?? gif!.timeline }
    var duration: TimeInterval { video.sync { timeline.elapsed(at: Self.now).seconds } }
    var hasFrame: Bool { video.sync { lastTime.isValid } }
    var hasRippleTimer: Bool { video.sync { rippleTimer != nil } }
    var capturedWidth: Int? { video.sync { latest.map(CVPixelBufferGetWidth) } }

    #if MICA_SELF_TEST
    var testFailNextUpdate = false
    var hasLatestFrame: Bool { video.sync { latest != nil } }
    #endif

    func configuration(cursor: Bool) -> SCStreamConfiguration {
        let request = currentRequest
        let settings = SCStreamConfiguration()
        settings.sourceRect = request.sourceRect
        settings.width = request.width
        settings.height = request.height
        settings.minimumFrameInterval = CMTime(value: 1, timescale: Int32(fps))
        settings.pixelFormat = kCVPixelFormatType_32BGRA
        settings.colorSpaceName = CGColorSpace.sRGB
        settings.queueDepth = 4
        settings.showsCursor = cursor
        settings.capturesAudio = mp4 != nil && config.audio.systemAudio
        settings.excludesCurrentProcessAudio = true
        settings.sampleRate = 48_000
        settings.channelCount = 2
        return settings
    }

    func start() async throws {
        let content = try await SCShareableContent.excludingDesktopWindows(false, onScreenWindowsOnly: false)
        try Task.checkCancellation()
        guard let display = content.displays.first(where: { $0.displayID == request.displayID }) else {
            throw CocoaError(.fileReadUnknown)
        }
        // A headless recording can start with no Mica windows in the shareable application list.
        let ownApps = content.applications.filter { $0.processID == getpid() }
        let filter = SCContentFilter(display: display, excludingApplications: ownApps, exceptingWindows: [])
        if #available(macOS 14.2, *) { filter.includeMenuBar = true }
        let settings = configuration(cursor: config.cursor)
        let capture = SCStream(filter: filter, configuration: settings, delegate: self)
        try capture.addStreamOutput(self, type: .screen, sampleHandlerQueue: video)
        if let mixer = mp4?.mixer {
            if settings.capturesAudio {
                try capture.addStreamOutput(self, type: .audio, sampleHandlerQueue: mixer.queue)
            }
            if config.audio.microphone && !mixer.startMicrophone() {
                await onMicrophoneUnavailable?()
            }
        }
        try await Self.startCapture(mixer: mp4?.mixer) {
            stream = capture
            try await capture.startCapture()
        }
    }

    static func startCapture(mixer: RecordAudioMixer?, _ begin: () async throws -> Void) async throws {
        do {
            try Task.checkCancellation()
            try await begin()
        } catch {
            mixer?.stopCapture()
            throw error
        }
    }

    func update(_ target: RecordRequest, cursor: Bool) async throws {
        #if MICA_SELF_TEST
        if testFailNextUpdate {
            testFailNextUpdate = false
            throw CocoaError(.fileWriteUnknown)
        }
        #endif
        let moved = prepareUpdate(target)
        let settings = configuration(cursor: cursor)
        settings.sourceRect = target.sourceRect
        try await stream?.updateConfiguration(settings)
        finishUpdate(target, moved: moved, cursor: cursor)
    }

    private func prepareUpdate(_ target: RecordRequest) -> Bool {
        video.sync {
            let moved = request.pixels != target.pixels
            if moved && timeline.paused {
                latest = nil
                minimumFrameTime = Self.now
            }
            return moved
        }
    }

    private func finishUpdate(_ target: RecordRequest, moved: Bool, cursor: Bool) {
        video.sync {
            if moved || !cursor { clearRipples() }
            request = target
        }
    }

    func stream(_ stream: SCStream, didStopWithError error: Error) {
        autoreleasepool { captureStopped() }
    }

    func captureStopped() {
        video.async { [weak self] in self?.interrupt() }
    }

    private func interrupt() {
        guard !closing, !interrupted else { return }
        interrupted = true
        Task { @MainActor [weak self] in self?.onInterrupt?() }
    }

    func stream(_ stream: SCStream, didOutputSampleBuffer sample: CMSampleBuffer, of type: SCStreamOutputType) {
        autoreleasepool {
            if type == .audio {
                mp4?.mixer?.ingest(sample, microphone: false, at: sample.presentationTimeStamp)
                return
            }
            guard type == .screen, sample.isValid, sample.dataReadiness == .ready,
                  let info = CMSampleBufferGetSampleAttachmentsArray(sample, createIfNecessary: false)
                      as? [[SCStreamFrameInfo: Any]],
                  info.first?[.status] as? Int == SCFrameStatus.complete.rawValue,
                  let frame = sample.imageBuffer else { return }
            receive(frame, at: sample.presentationTimeStamp)
        }
    }

    func receive(_ frame: CVPixelBuffer, at time: CMTime) {
        dispatchPrecondition(condition: .onQueue(video))
        guard !closing, !interrupted else { return }
        if minimumFrameTime.isValid && CMTimeCompare(time, minimumFrameTime) < 0 { return }
        latest = frame
        emit(at: time)
        if heartbeat == nil && lastTime.isValid && !timeline.paused { startHeartbeat() }
    }

    private func emit(at time: CMTime) {
        guard let latest, !timeline.paused, !closing, !interrupted else { return }
        if lastTime.isValid, (time - lastTime).seconds < 0.5 / Double(fps) { return }
        do {
            let written = try mp4?.append(latest, at: time, ripples: ripples)
                ?? gif!.submit(latest, at: time, ripples: ripples)
            if written { lastTime = time }
        } catch {
            interrupt()
        }
    }

    private func startHeartbeat() {
        let timer = DispatchSource.makeTimerSource(queue: video)
        timer.schedule(deadline: .now() + 1, repeating: 1, leeway: .milliseconds(25))
        timer.setEventHandler { [weak self] in
            autoreleasepool {
                guard let self, (Self.now - self.lastTime).seconds >= 0.95 else { return }
                self.emit(at: Self.now)
            }
        }
        heartbeat = timer
        timer.resume()
    }

    func click(_ position: CGPoint, right: Bool) {
        let time = Self.now
        video.async { [weak self] in
            guard let self, !self.closing, !self.timeline.paused, self.request.selection.contains(position) else { return }
            let point = CGPoint(x: position.x - self.request.selection.minX, y: position.y - self.request.selection.minY)
            self.ripples.add(at: point, scale: self.request.scale, right: right, time: time)
            guard self.rippleTimer == nil else { return }
            let timer = DispatchSource.makeTimerSource(queue: self.video)
            timer.schedule(deadline: .now(), repeating: 1.0 / Double(self.fps), leeway: .milliseconds(1))
            timer.setEventHandler { [weak self] in
                autoreleasepool {
                    guard let self else { return }
                    let time = Self.now
                    self.ripples.expire(at: time)
                    self.emit(at: time)
                    if !self.ripples.active { self.clearRipples() }
                }
            }
            self.rippleTimer = timer
            timer.resume()
        }
    }

    private func clearRipples() {
        rippleTimer?.cancel()
        rippleTimer = nil
        ripples = RecordClickRipple()
    }

    func setPaused(_ value: Bool) {
        video.sync {
            let now = Self.now
            mp4?.setPaused(value, at: now)
            gif?.setPaused(value, at: now)
            clearRipples()
            heartbeat?.cancel()
            heartbeat = nil
            if !value && (lastTime.isValid || latest != nil) {
                emit(at: now)
                startHeartbeat()
            }
        }
    }

    func setMuted(_ muted: Bool) { mp4?.mixer?.setMuted(muted) }

    #if MICA_SELF_TEST
    func testPrepareUpdate(_ target: RecordRequest) -> Bool { prepareUpdate(target) }
    func testFinishUpdate(_ target: RecordRequest, moved: Bool, cursor: Bool) {
        finishUpdate(target, moved: moved, cursor: cursor)
    }
    #endif

    func finish(save: Bool, at time: CMTime) async throws -> RecordResult? {
        video.sync {
            closing = true
            clearRipples()
            heartbeat?.cancel()
            heartbeat = nil
        }
        if let stream {
            try? await stream.stopCapture()
            try? stream.removeStreamOutput(self, type: .screen)
            if mp4 != nil && config.audio.systemAudio { try? stream.removeStreamOutput(self, type: .audio) }
            self.stream = nil
        }
        video.sync { latest = nil }
        guard save else {
            mp4?.cancel()
            gif?.cancel()
            return nil
        }
        if let mp4 { return try await mp4.finish(at: time) }
        return try gif!.close(at: time)
    }
}
