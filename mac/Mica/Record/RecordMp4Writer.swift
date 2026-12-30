import AVFoundation
import VideoToolbox

struct RecordTimeline {
    private(set) var sessionStartPTS = CMTime.invalid
    private var pausePTS = CMTime.invalid
    private var offset = CMTime.zero
    var started: Bool { sessionStartPTS.isValid }
    var paused: Bool { pausePTS.isValid }

    mutating func begin(at time: CMTime) {
        sessionStartPTS = time
    }

    func elapsed(at time: CMTime) -> CMTime {
        guard started else { return .zero }
        return (paused ? pausePTS : time) - sessionStartPTS - offset
    }

    mutating func setPaused(_ value: Bool, at time: CMTime) {
        guard value != paused else { return }
        if value {
            pausePTS = time
            return
        }
        if started { offset = offset + (time - pausePTS) }
        pausePTS = .invalid
    }
}

final class RecordMp4Writer {
    private let writer: AVAssetWriter
    private let videoInput: AVAssetWriterInput
    private let audioInput: AVAssetWriterInput?
    private let adaptor: AVAssetWriterInputPixelBufferAdaptor
    private let width, height: Int
    private let automaticClock: Bool
    private let frameDuration: CMTime
    private var tail: CVPixelBuffer?
    private(set) var lastPTS = CMTime.invalid
    private(set) var timeline = RecordTimeline()
    let mixer: RecordAudioMixer?
    var pool: CVPixelBufferPool? { adaptor.pixelBufferPool }

    init(url: URL, width: Int, height: Int, fps: Int, audio: Bool, automaticClock: Bool = true) throws {
        self.width = width
        self.height = height
        self.automaticClock = automaticClock
        frameDuration = CMTime(value: 1, timescale: Int32(fps))
        writer = try AVAssetWriter(outputURL: url, fileType: .mp4)
        writer.movieFragmentInterval = CMTime(seconds: 10, preferredTimescale: 600)
        let settings: [String: Any] = [
            AVVideoCodecKey: AVVideoCodecType.h264, AVVideoWidthKey: width, AVVideoHeightKey: height,
            AVVideoEncoderSpecificationKey: [kVTVideoEncoderSpecification_RequireHardwareAcceleratedVideoEncoder: true],
            AVVideoCompressionPropertiesKey: [
                AVVideoAverageBitRateKey: min(40_000_000, max(1_000_000, width * height * fps / 10)),
                AVVideoExpectedSourceFrameRateKey: fps, AVVideoMaxKeyFrameIntervalKey: 2 * fps,
                AVVideoAllowFrameReorderingKey: false
            ],
            AVVideoColorPropertiesKey: [
                AVVideoColorPrimariesKey: AVVideoColorPrimaries_ITU_R_709_2,
                AVVideoTransferFunctionKey: AVVideoTransferFunction_ITU_R_709_2,
                AVVideoYCbCrMatrixKey: AVVideoYCbCrMatrix_ITU_R_709_2
            ]
        ]
        videoInput = AVAssetWriterInput(mediaType: .video, outputSettings: settings)
        videoInput.expectsMediaDataInRealTime = true
        adaptor = AVAssetWriterInputPixelBufferAdaptor(assetWriterInput: videoInput, sourcePixelBufferAttributes: [
            kCVPixelBufferPixelFormatTypeKey as String: kCVPixelFormatType_32BGRA,
            kCVPixelBufferWidthKey as String: width, kCVPixelBufferHeightKey as String: height,
            kCVPixelBufferIOSurfacePropertiesKey as String: [:] as [String: Any]
        ])
        guard writer.canAdd(videoInput) else { throw CocoaError(.fileWriteUnknown) }
        writer.add(videoInput)
        let input = audio ? AVAssetWriterInput(mediaType: .audio, outputSettings: [
            AVFormatIDKey: kAudioFormatMPEG4AAC, AVSampleRateKey: 48_000,
            AVNumberOfChannelsKey: 2, AVEncoderBitRateKey: 128_000
        ]) : nil
        audioInput = input
        mixer = input.map(RecordAudioMixer.init)
        if let input {
            input.expectsMediaDataInRealTime = true
            guard writer.canAdd(input) else { throw CocoaError(.fileWriteUnknown) }
            writer.add(input)
        }
        guard writer.startWriting() else { throw writer.error ?? CocoaError(.fileWriteUnknown) }
    }

    @discardableResult
    func append(_ source: CVPixelBuffer, at time: CMTime, ripples: RecordClickRipple = .init()) throws -> Bool {
        guard !timeline.paused, time.isNumeric,
              CVPixelBufferGetPixelFormatType(source) == kCVPixelFormatType_32BGRA,
              CVPixelBufferGetWidth(source) == width, CVPixelBufferGetHeight(source) == height else { return false }
        guard writer.status == .writing else { throw writer.error ?? CocoaError(.fileWriteUnknown) }
        guard videoInput.isReadyForMoreMediaData else { return false }
        if !timeline.started {
            timeline.begin(at: time)
            writer.startSession(atSourceTime: .zero)
        }
        let pts = timeline.elapsed(at: time)
        guard !lastPTS.isValid || pts > lastPTS else { return false }
        guard let pool else { throw CocoaError(.fileWriteUnknown) }
        let frame = try ripples.copy(source, pool: pool, at: time)
        guard adaptor.append(frame, withPresentationTime: pts) else {
            throw writer.error ?? CocoaError(.fileWriteUnknown)
        }
        if !lastPTS.isValid { mixer?.begin(at: time, realtime: automaticClock) }
        lastPTS = pts
        tail = frame
        return true
    }

    func setPaused(_ value: Bool, at time: CMTime) {
        timeline.setPaused(value, at: time)
        mixer?.setPaused(value, at: time)
    }

    func cancel() {
        mixer?.stopCapture()
        let buffers = pool
        discard()
        if let buffers { CVPixelBufferPoolFlush(buffers, .excessBuffers) }
    }

    private func discard() {
        tail = nil
        if writer.status == .writing { writer.cancelWriting() }
        try? FileManager.default.removeItem(at: writer.outputURL)
    }

    func finish(at time: CMTime) async throws -> RecordResult? {
        mixer?.stopCapture()
        let buffers = pool
        defer {
            tail = nil
            if writer.status != .completed { discard() }
            if let buffers { CVPixelBufferPoolFlush(buffers, .excessBuffers) }
        }
        guard let tail else { return nil }
        let duration = max(lastPTS + frameDuration, timeline.elapsed(at: time))
        let deadline = ContinuousClock.now + .seconds(10)
        let finalPTS = duration - frameDuration
        if finalPTS > lastPTS {
            while !videoInput.isReadyForMoreMediaData {
                guard writer.status == .writing, ContinuousClock.now < deadline else {
                    throw writer.error ?? CocoaError(.fileWriteUnknown)
                }
                try await Task.sleep(for: .milliseconds(2))
            }
            guard adaptor.append(tail, withPresentationTime: finalPTS) else {
                throw writer.error ?? CocoaError(.fileWriteUnknown)
            }
        }
        videoInput.markAsFinished()
        if let mixer {
            while !mixer.queue.sync(execute: { mixer.advance(to: duration) }) {
                if let failure = mixer.queue.sync(execute: { mixer.failure }) { throw failure }
                guard writer.status == .writing, ContinuousClock.now < deadline else {
                    throw writer.error ?? CocoaError(.fileWriteUnknown)
                }
                try await Task.sleep(for: .milliseconds(2))
            }
            audioInput?.markAsFinished()
        }
        writer.endSession(atSourceTime: duration)
        await writer.finishWriting()
        guard writer.status == .completed else { throw writer.error ?? CocoaError(.fileWriteUnknown) }
        return RecordResult(url: writer.outputURL, duration: duration.seconds,
                            bytes: try writer.outputURL.resourceValues(forKeys: [.fileSizeKey]).fileSize!)
    }
}
