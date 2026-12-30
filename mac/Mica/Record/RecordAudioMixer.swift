import AVFoundation
import AudioToolbox

final class RecordAudioMixer: NSObject, AVCaptureAudioDataOutputSampleBufferDelegate {
    // Both SCStream audio and AVCaptureAudioDataOutput deliver directly to this queue.
    let queue = DispatchQueue(label: "RecordAudioQueue", qos: .userInitiated)
    private let input: AVAssetWriterInput
    private let format = AVAudioFormat(commonFormat: .pcmFormatInt16, sampleRate: 48_000,
                                       channels: 2, interleaved: true)!.formatDescription
    private var system = Ring()
    private var mic = Ring()
    private var chunk = [Int16](repeating: 0, count: 2048)
    private var session: AVCaptureSession?
    private var timer: DispatchSourceTimer?
    private var timeline = RecordTimeline()
    private var acceptFrom = CMTime.invalid
    private var muted = false
    private(set) var samplesWritten: Int64 = 0
    private(set) var failure: Error?
    var buffered: (Int, Int) { (system.count, mic.count) }

    init(input: AVAssetWriterInput) {
        self.input = input
    }

    private struct Ring {
        private var samples = [SIMD2<Float>](repeating: .zero, count: 24_000)
        private var head = 0
        private var previous = SIMD2<Float>.zero
        private var phase = 0.0
        private(set) var count = 0

        mutating func clear() {
            previous = .zero
            phase = 0
            count = 0
        }

        mutating func append(_ sample: CMSampleBuffer) throws {
            guard sample.dataBuffer != nil, let format = sample.formatDescription,
                  let stream = CMAudioFormatDescriptionGetStreamBasicDescription(format)?.pointee,
                  stream.mFormatID == kAudioFormatLinearPCM, stream.mSampleRate > 0,
                  stream.mChannelsPerFrame > 0 else { return }
            let float = stream.mFormatFlags & kAudioFormatFlagIsFloat != 0
            guard float ? stream.mBitsPerChannel == 32 : stream.mBitsPerChannel == 16 else { return }
            let step = stream.mSampleRate / 48_000
            try sample.withAudioBufferList { buffers, _ in
                guard buffers.count > 0 else { return }
                let right = min(1, buffers.count - 1)
                let stride = Int(buffers[0].mNumberChannels)
                guard stride > 0 else { return }
                let lane = min(1, stride - 1)
                let bytesPerSample = float ? MemoryLayout<Float>.size : MemoryLayout<Int16>.size
                let (frameBytes, frameOverflow) = stride.multipliedReportingOverflow(by: bytesPerSample)
                let (required, sampleOverflow) = sample.numSamples.multipliedReportingOverflow(by: frameBytes)
                guard !frameOverflow, !sampleOverflow, buffers[0].mData != nil,
                      Int(buffers[0].mDataByteSize) >= required,
                      buffers[right].mData != nil, Int(buffers[right].mDataByteSize) >= required else { return }
                let l = buffers[0].mData!, r = buffers[right].mData!
                for frame in 0..<sample.numSamples {
                    let i = frame * stride
                    let raw = float
                        ? SIMD2(l.assumingMemoryBound(to: Float.self)[i], r.assumingMemoryBound(to: Float.self)[i + lane])
                        : SIMD2(Float(l.assumingMemoryBound(to: Int16.self)[i]),
                                Float(r.assumingMemoryBound(to: Int16.self)[i + lane])) / 32768
                    let pair = SIMD2(max(-1, min(1, raw.x.isFinite ? raw.x : 0)),
                                     max(-1, min(1, raw.y.isFinite ? raw.y : 0)))
                    while phase < 1 {
                        if count == samples.count {
                            head = (head + 1) % samples.count
                            count -= 1
                        }
                        samples[(head + count) % samples.count] = previous + (pair - previous) * Float(phase)
                        count += 1
                        phase += step
                    }
                    previous = pair
                    phase -= 1
                }
            }
            if count > 12_000 {
                head = (head + count - 6_000) % samples.count
                count = 6_000
            }
        }

        mutating func pop() -> SIMD2<Float> {
            guard count > 0 else { return .zero }
            let value = samples[head]
            head = (head + 1) % samples.count
            count -= 1
            return value
        }
    }

    func startMicrophone() -> Bool {
        guard AVCaptureDevice.authorizationStatus(for: .audio) == .authorized,
              let device = AVCaptureDevice.default(for: .audio),
              let source = try? AVCaptureDeviceInput(device: device) else { return false }
        let recorder = AVCaptureSession()
        let output = AVCaptureAudioDataOutput()
        guard recorder.canAddInput(source) else { return false }
        recorder.addInput(source)
        guard recorder.canAddOutput(output) else { return false }
        recorder.addOutput(output)
        output.audioSettings = [AVFormatIDKey: kAudioFormatLinearPCM, AVLinearPCMBitDepthKey: 32,
                                AVLinearPCMIsFloatKey: true, AVLinearPCMIsBigEndianKey: false]
        output.setSampleBufferDelegate(self, queue: queue)
        queue.sync { session = recorder }
        recorder.startRunning()
        return recorder.isRunning
    }

    func captureOutput(_ output: AVCaptureOutput, didOutput sampleBuffer: CMSampleBuffer,
                       from connection: AVCaptureConnection) {
        autoreleasepool {
            guard let clock = session?.synchronizationClock else { return }
            let time = CMSyncConvertTime(sampleBuffer.presentationTimeStamp, from: clock, to: CMClockGetHostTimeClock())
            ingest(sampleBuffer, microphone: true, at: time)
        }
    }

    func ingest(_ sample: CMSampleBuffer, microphone: Bool, at time: CMTime) {
        dispatchPrecondition(condition: .onQueue(queue))
        guard acceptFrom.isValid, time >= acceptFrom, !muted, !timeline.paused, sample.isValid,
              sample.dataReadiness == .ready, sample.numSamples > 0 else { return }
        do {
            if microphone { return try mic.append(sample) }
            try system.append(sample)
        } catch {
            failure = error
        }
    }

    func begin(at time: CMTime, realtime: Bool) {
        queue.sync {
            timeline.begin(at: time)
            acceptFrom = time
            guard realtime else { return }
            let clock = DispatchSource.makeTimerSource(queue: queue)
            clock.schedule(deadline: .now(), repeating: .milliseconds(20))
            clock.setEventHandler { [weak self] in
                autoreleasepool {
                    guard let self, !self.timeline.paused else { return }
                    let elapsed = self.timeline.elapsed(at: CMClockGetTime(CMClockGetHostTimeClock()))
                    self.advance(to: elapsed - CMTime(value: 1, timescale: 25))
                }
            }
            timer = clock
            clock.resume()
        }
    }

    func setMuted(_ value: Bool) {
        queue.sync {
            muted = value
            system.clear()
            mic.clear()
        }
    }

    func setPaused(_ value: Bool, at time: CMTime) {
        queue.sync {
            guard timeline.started else { return }
            if value { advance(to: timeline.elapsed(at: time)) }
            timeline.setPaused(value, at: time)
            acceptFrom = time
            system.clear()
            mic.clear()
        }
    }

    func stopCapture() {
        let recorder = queue.sync { () -> AVCaptureSession? in
            timer?.cancel()
            timer = nil
            acceptFrom = .invalid
            defer { session = nil }
            return session
        }
        recorder?.stopRunning()
    }

    static func pcm(_ samples: inout [Int16], format: CMAudioFormatDescription, pts: CMTime) throws -> CMSampleBuffer {
        let stream = CMAudioFormatDescriptionGetStreamBasicDescription(format)!.pointee
        let frames = samples.count / Int(stream.mChannelsPerFrame)
        let timing = CMSampleTimingInfo(duration: CMTime(value: 1, timescale: Int32(stream.mSampleRate)),
                                        presentationTimeStamp: pts, decodeTimeStamp: .invalid)
        let buffer = try CMSampleBuffer(dataBuffer: nil, formatDescription: format, numSamples: frames,
                                        sampleTimings: [timing], sampleSizes: [Int(stream.mBytesPerFrame)]) { _ in noErr }
        try samples.withUnsafeMutableBytes { bytes in
            let data = AudioBuffer(mNumberChannels: stream.mChannelsPerFrame,
                                   mDataByteSize: UInt32(bytes.count), mData: bytes.baseAddress)
            var list = AudioBufferList(mNumberBuffers: 1, mBuffers: data)
            try buffer.setDataBuffer(fromAudioBufferList: &list)
        }
        guard CMSampleBufferSetDataReady(buffer) == noErr else { throw CocoaError(.fileWriteUnknown) }
        return buffer
    }

    @discardableResult
    func advance(to elapsed: CMTime) -> Bool {
        dispatchPrecondition(condition: .onQueue(queue))
        let target = elapsed.convertScale(48_000, method: .roundTowardZero).value
        while samplesWritten + 1024 <= target {
            guard input.isReadyForMoreMediaData, failure == nil else { return false }
            do {
                try autoreleasepool {
                    for i in 0..<1024 {
                        let pair = (system.pop() + mic.pop()) * 32768
                        chunk[i * 2] = Int16(clamping: Int(pair.x))
                        chunk[i * 2 + 1] = Int16(clamping: Int(pair.y))
                    }
                    let pts = CMTime(value: samplesWritten, timescale: 48_000)
                    let sample = try Self.pcm(&chunk, format: format, pts: pts)
                    guard input.append(sample) else { throw CocoaError(.fileWriteUnknown) }
                    samplesWritten += 1024
                }
            } catch {
                failure = error
                return false
            }
        }
        return true
    }
}
