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
    let isHDR: Bool
    private let writer: AVAssetWriter
    var workingURL: URL { writer.outputURL }
    private let destinationURL: URL
    private let workingDirectory: URL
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

    init(url: URL, width: Int, height: Int, fps: Int, audio: Bool, automaticClock: Bool = true,
         isHDR: Bool = false) throws {
        self.isHDR = isHDR
        self.width = width
        self.height = height
        self.automaticClock = automaticClock
        frameDuration = CMTime(value: 1, timescale: Int32(fps))
        let fileManager = FileManager.default
        let workingDirectory = url.deletingLastPathComponent()
            .appendingPathComponent(".mica-record-\(UUID().uuidString).noindex", isDirectory: true)
        try fileManager.createDirectory(at: workingDirectory, withIntermediateDirectories: false)
        let workingURL = workingDirectory.appendingPathComponent(url.lastPathComponent)
        let writer: AVAssetWriter
        do { writer = try AVAssetWriter(outputURL: workingURL, fileType: .mp4) }
        catch {
            try? fileManager.removeItem(at: workingDirectory)
            throw error
        }
        self.writer = writer
        destinationURL = url
        self.workingDirectory = workingDirectory
        defer {
            if writer.status != .writing { try? fileManager.removeItem(at: workingDirectory) }
        }
        writer.movieFragmentInterval = CMTime(seconds: 10, preferredTimescale: 600)
        var compression: [String: Any] = [
            AVVideoAverageBitRateKey: min(40_000_000, max(1_000_000, width * height * fps / 10)),
            AVVideoExpectedSourceFrameRateKey: fps, AVVideoMaxKeyFrameIntervalKey: 2 * fps,
            AVVideoAllowFrameReorderingKey: false
        ]
        if isHDR { compression[AVVideoProfileLevelKey] = kVTProfileLevel_HEVC_Main10_AutoLevel }
        let settings: [String: Any] = [
            AVVideoCodecKey: isHDR ? AVVideoCodecType.hevc : AVVideoCodecType.h264,
            AVVideoWidthKey: width, AVVideoHeightKey: height,
            AVVideoEncoderSpecificationKey: [kVTVideoEncoderSpecification_RequireHardwareAcceleratedVideoEncoder: true],
            AVVideoCompressionPropertiesKey: compression,
            AVVideoColorPropertiesKey: [
                AVVideoColorPrimariesKey: isHDR ? AVVideoColorPrimaries_ITU_R_2020 : AVVideoColorPrimaries_ITU_R_709_2,
                AVVideoTransferFunctionKey: isHDR ? AVVideoTransferFunction_SMPTE_ST_2084_PQ : AVVideoTransferFunction_ITU_R_709_2,
                AVVideoYCbCrMatrixKey: isHDR ? AVVideoYCbCrMatrix_ITU_R_2020 : AVVideoYCbCrMatrix_ITU_R_709_2
            ]
        ]
        guard writer.canApply(outputSettings: settings, forMediaType: .video) else { throw CocoaError(.featureUnsupported) }
        videoInput = AVAssetWriterInput(mediaType: .video, outputSettings: settings)
        videoInput.expectsMediaDataInRealTime = true
        adaptor = AVAssetWriterInputPixelBufferAdaptor(assetWriterInput: videoInput, sourcePixelBufferAttributes: isHDR ? nil : [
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
              CVPixelBufferGetWidth(source) == width, CVPixelBufferGetHeight(source) == height else { return false }
        let format = CVPixelBufferGetPixelFormatType(source)
        if isHDR {
            guard format == kCVPixelFormatType_420YpCbCr10BiPlanarVideoRange ||
                    format == kCVPixelFormatType_444YpCbCr10BiPlanarFullRange else {
                throw CocoaError(.featureUnsupported)
            }
            if !timeline.started {
                func attachment(_ key: CFString) -> String? {
                    CVBufferCopyAttachment(source, key, nil) as? String
                }
                guard attachment(kCVImageBufferColorPrimariesKey) == kCVImageBufferColorPrimaries_ITU_R_2020 as String,
                      attachment(kCVImageBufferTransferFunctionKey) == kCVImageBufferTransferFunction_SMPTE_ST_2084_PQ as String,
                      attachment(kCVImageBufferYCbCrMatrixKey) == kCVImageBufferYCbCrMatrix_ITU_R_2020 as String
                else { throw CocoaError(.featureUnsupported) }
            }
        }
        if !isHDR && format != kCVPixelFormatType_32BGRA { return false }
        guard writer.status == .writing else { throw writer.error ?? CocoaError(.fileWriteUnknown) }
        guard videoInput.isReadyForMoreMediaData else { return false }
        if !timeline.started {
            timeline.begin(at: time)
            writer.startSession(atSourceTime: .zero)
        }
        let pts = timeline.elapsed(at: time)
        guard !lastPTS.isValid || pts > lastPTS else { return false }
        let frame: CVPixelBuffer
        if isHDR {
            frame = source
        } else {
            guard let pool else { throw CocoaError(.fileWriteUnknown) }
            frame = try ripples.copy(source, pool: pool, at: time)
        }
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
        try? FileManager.default.removeItem(at: workingDirectory)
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
        let fileManager = FileManager.default
        defer { try? fileManager.removeItem(at: workingDirectory) }
        if fileManager.fileExists(atPath: destinationURL.path) {
            _ = try fileManager.replaceItemAt(destinationURL, withItemAt: writer.outputURL)
        } else {
            try fileManager.moveItem(at: writer.outputURL, to: destinationURL)
        }
        return RecordResult(url: destinationURL, duration: duration.seconds,
                            bytes: try destinationURL.resourceValues(forKeys: [.fileSizeKey]).fileSize!)
    }
}
