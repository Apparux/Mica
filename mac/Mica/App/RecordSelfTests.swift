import AppKit
import AVFoundation
import ImageIO
import UniformTypeIdentifiers

private func recordFootprint() throws -> UInt64 {
    var info = task_vm_info_data_t()
    var count = mach_msg_type_number_t(MemoryLayout.size(ofValue: info) / MemoryLayout<integer_t>.size)
    let status = withUnsafeMutablePointer(to: &info) { pointer in
        pointer.withMemoryRebound(to: integer_t.self, capacity: Int(count)) {
            task_info(mach_task_self_, task_flavor_t(TASK_VM_INFO), $0, &count)
        }
    }
    try requireAnnotation(status == KERN_SUCCESS, "phys_footprint")
    return info.phys_footprint
}

private func recordFrame(width: Int = 192, height: Int = 108, tick: Int = 0, gradient: Bool = false) throws -> CVPixelBuffer {
    var buffer: CVPixelBuffer?
    let attributes = [kCVPixelBufferIOSurfacePropertiesKey: [:] as [String: Any]] as CFDictionary
    guard CVPixelBufferCreate(nil, width, height, kCVPixelFormatType_32BGRA, attributes, &buffer) == 0, let buffer,
          CVPixelBufferLockBaseAddress(buffer, []) == 0 else { throw AnnotationFailure(check: "BGRA fixture") }
    defer { CVPixelBufferUnlockBaseAddress(buffer, []) }
    let px = CVPixelBufferGetBaseAddress(buffer)!.assumingMemoryBound(to: UInt32.self)
    let stride = CVPixelBufferGetBytesPerRow(buffer) / 4
    let colors: [UInt32] = [0xf8fafc, 0xf1f5f9, 0x475569, 0x94a3b8, 0x0e7490, 0x64748b, 0x1e293b, 0x334155]
    for y in 0..<height {
        for x in 0..<width {
            let line = (x + (y / 12) * 37) % 89
            var rgb = colors[x < 44 ? 6 + (y / 18) % 2 : (y % 12 < 3 && line < 69 ? 2 + line / 18 : y / 12 % 2)]
            if (x - 48 - tick * 3) * (x - 48 - tick * 3) + (y - 24) * (y - 24) < 36 {
                rgb = tick % 2 == 0 ? 0x0e7490 : 0xff6600
            }
            if x >= width - 12 && y >= height - 8 { rgb = colors[tick % colors.count] }
            if gradient { rgb = UInt32(truncatingIfNeeded: (y * width + x) &* 0x5ac731) }
            px[y * stride + x] = 0xff000000 | rgb
        }
    }
    return buffer
}

private func recordBytes(_ buffer: CVPixelBuffer) -> Data {
    CVPixelBufferLockBaseAddress(buffer, .readOnly)
    defer { CVPixelBufferUnlockBaseAddress(buffer, .readOnly) }
    return Data(bytes: CVPixelBufferGetBaseAddress(buffer)!,
                count: CVPixelBufferGetBytesPerRow(buffer) * CVPixelBufferGetHeight(buffer))
}

private func recordImage(_ frame: CVPixelBuffer) -> CGImage {
    MicaSurface.makeCGImage(from: MicaSurface.copyFromBGRA(pixelBuffer: frame)!,
                            colorSpace: CGColorSpace(name: CGColorSpace.sRGB)!)!
}

private func recordPCM(rate: Int, channels: Int, frames: Int, level: Int16) throws -> CMSampleBuffer {
    let format = AVAudioFormat(commonFormat: channels == 1 ? .pcmFormatInt16 : .pcmFormatFloat32,
                               sampleRate: Double(rate), channels: AVAudioChannelCount(channels),
                               interleaved: channels == 1)!
    let wave = (0..<frames).map { sin(2 * Double.pi * 600 * Double($0) / Double(rate)) * Double(level) }
    if channels == 1 {
        var samples = wave.map { Int16($0) }
        return try RecordAudioMixer.pcm(&samples, format: format.formatDescription, pts: .zero)
    }
    let pcm = AVAudioPCMBuffer(pcmFormat: format, frameCapacity: AVAudioFrameCount(frames))!
    pcm.frameLength = pcm.frameCapacity
    for lane in 0..<channels {
        for i in 0..<frames { pcm.floatChannelData![lane][i] = Float(wave[i] / 32768) }
    }
    let timing = CMSampleTimingInfo(duration: CMTime(value: 1, timescale: Int32(rate)),
                                    presentationTimeStamp: .zero, decodeTimeStamp: .invalid)
    let sample = try CMSampleBuffer(dataBuffer: nil, formatDescription: format.formatDescription, numSamples: frames,
                                    sampleTimings: [timing], sampleSizes: [4]) { _ in noErr }
    try sample.setDataBuffer(fromAudioBufferList: pcm.audioBufferList)
    try requireAnnotation(CMSampleBufferSetDataReady(sample) == noErr, "planar audio fixture")
    return sample
}

private func verifyRecordAudio(_ asset: AVAsset, track: AVAssetTrack) throws {
    let reader = try AVAssetReader(asset: asset)
    let output = AVAssetReaderTrackOutput(track: track, outputSettings: [
        AVFormatIDKey: kAudioFormatLinearPCM, AVLinearPCMIsFloatKey: false, AVLinearPCMBitDepthKey: 16
    ])
    reader.add(output)
    reader.timeRange = CMTimeRange(start: .zero, duration: CMTime(value: 2, timescale: 1))
    try requireAnnotation(reader.startReading(), "AAC readback")
    var audible = 0, silent = 0
    var peak = 0, mutedPeak = 0
    while let sample = output.copyNextSampleBuffer() {
        if sample.numSamples == 0 { continue }
        let first = sample.presentationTimeStamp.convertScale(48_000, method: .roundHalfAwayFromZero).value
        try sample.withAudioBufferList { buffers, _ in
            let data = buffers[0].mData!.assumingMemoryBound(to: Int16.self)
            for i in 0..<sample.numSamples {
                let n = first + Int64(i)
                let value = abs(Int(data[i * Int(buffers[0].mNumberChannels)]))
                if (12_000..<38_400).contains(n) {
                    peak = max(peak, value)
                    if value > 8000 { audible += 1 }
                }
                if (52_800..<67_200).contains(n) {
                    mutedPeak = max(mutedPeak, value)
                    if value < 100 { silent += 1 }
                }
            }
        }
    }
    print("MIX audible_samples=\(audible) peak=\(peak) silent_samples=\(silent) muted_peak=\(mutedPeak)")
    try requireAnnotation(reader.status == .completed && audible > 9000 && silent == 14_400,
                          "dual audio and mute \(audible)/\(silent)")
}

private func verifyRecordVideo(_ url: URL, fps: Int, seconds: Int) async throws {
    let asset = AVURLAsset(url: url)
    let video = try await asset.loadTracks(withMediaType: .video).first!
    let (size, rate, formats, range) = try await video.load(.naturalSize, .nominalFrameRate, .formatDescriptions, .timeRange)
    let format = formats[0]
    let tags = CMFormatDescriptionGetExtensions(format)! as NSDictionary
    try requireAnnotation(size == CGSize(width: 192, height: 108) && format.mediaSubType == .h264 &&
                          abs(Double(rate) - Double(fps)) < 0.1 && range.start == .zero &&
                          abs(range.duration.seconds - Double(seconds)) < 0.01, "H.264 \(size) \(rate) \(range)")
    for key in [kCMFormatDescriptionExtension_ColorPrimaries, kCMFormatDescriptionExtension_TransferFunction,
                kCMFormatDescriptionExtension_YCbCrMatrix] {
        try requireAnnotation(tags[key] as? String == "ITU_R_709_2", "Rec.709 \(key) \(tags)")
    }
    let reader = try AVAssetReader(asset: asset)
    let output = AVAssetReaderTrackOutput(track: video, outputSettings: nil)
    reader.add(output)
    try requireAnnotation(reader.startReading(), "H.264 PTS readback")
    var count = 0
    while try autoreleasepool(invoking: {
        guard let frame = output.copyNextSampleBuffer() else { return false }
        if frame.numSamples == 0 { return true }
        try requireAnnotation(abs(frame.presentationTimeStamp.seconds - Double(count) / Double(fps)) < 0.001,
                              "video PTS \(frame.presentationTimeStamp.seconds) at \(count)")
        count += 1
        return true
    }) {}
    try requireAnnotation(count == seconds * fps && reader.status == .completed, "H.264 frames \(count)")
    print("PASS MP4 H.264 hardware 192x108 Rec.709 fps=\(fps) frames=\(count) duration=\(range.duration.seconds)")
    guard seconds == 600 else { return }
    let audio = try await asset.loadTracks(withMediaType: .audio).first!
    let (audioRange, descriptors) = try await audio.load(.timeRange, .formatDescriptions)
    let stream = CMAudioFormatDescriptionGetStreamBasicDescription(descriptors[0])!.pointee
    let drift = abs(range.duration.seconds - audioRange.duration.seconds) * 1000
    print("SYNC video_s=\(range.duration.seconds) audio_s=\(audioRange.duration.seconds) drift_ms=\(drift) pauses=3")
    try requireAnnotation(drift < 40 && stream.mFormatID == kAudioFormatMPEG4AAC &&
                          stream.mSampleRate == 48_000 && stream.mChannelsPerFrame == 2, "48 kHz AAC sync")
    try verifyRecordAudio(asset, track: audio)
}

private func checkRecordMP4(in dir: URL, fps: Int, seconds: Int) async throws {
    let url = dir.appending(path: "\(fps).mp4")
    let writer = try RecordMp4Writer(url: url, width: 192, height: 108, fps: fps, audio: seconds == 600, automaticClock: false)
    let frame = try recordFrame()
    let source = recordBytes(frame)
    let system = try recordPCM(rate: 48_000, channels: 2, frames: 48_000 / fps, level: 5000)
    let mic = try recordPCM(rate: 24_000, channels: 1, frames: 24_000 / fps, level: 6000)
    let base = CMTime(value: 42, timescale: 1)
    let gap = CMTime(value: 5, timescale: 1)
    let mixer = writer.mixer
    if let mixer {
        let invalid = try writer.append(frame, at: .invalid)
        try requireAnnotation(!invalid && !writer.timeline.started, "invalid video cannot anchor the session")
        try mixer.queue.sync {
            mixer.ingest(system, microphone: false, at: base)
            mixer.ingest(mic, microphone: true, at: base)
            try requireAnnotation(mixer.buffered == (0, 0) && mixer.samplesWritten == 0 && !writer.timeline.started,
                                  "pre-video system and mic dropped")
        }
    }
    var ripples = RecordClickRipple()
    ripples.add(at: CGPoint(x: 40, y: 40), scale: 1, right: false, time: base)
    ripples.add(at: CGPoint(x: 90, y: 40), scale: 1, right: true, time: base)
    var memory = [UInt64]()
    var offset = base
    for i in 0..<(seconds * fps) {
        try autoreleasepool {
            let elapsed = CMTime(value: Int64(i), timescale: Int32(fps))
            if [100, 250, 450].contains(i / fps) && i % fps == 0 {
                writer.setPaused(true, at: offset + elapsed)
                offset = offset + gap
                let appended = try writer.append(frame, at: offset + elapsed)
                try requireAnnotation(!appended && writer.timeline.elapsed(at: offset + elapsed) == elapsed, "pause freeze")
                writer.setPaused(false, at: offset + elapsed)
            }
            let time = offset + elapsed
            let deadline = ContinuousClock.now + .seconds(5)
            while try !writer.append(frame, at: time, ripples: i == 0 ? ripples : .init()) {
                try requireAnnotation(.now < deadline, "video backpressure at \(i)")
                usleep(500)
            }
            if i == 0 {
                let copy = try ripples.copy(frame, pool: writer.pool!, at: base)
                let result = MicaSurface.copyFromBGRA(pixelBuffer: copy)!
                let left = result.raw.px[40 * 192 + 40], right = result.raw.px[40 * 192 + 90]
                try requireAnnotation(writer.timeline.sessionStartPTS == base && writer.lastPTS == .zero &&
                                      recordBytes(frame) == source && left & 255 > left >> 16 & 255 &&
                                      right & 255 < right >> 16 & 255, "ripple copy and video anchor")
            }
            guard let mixer else { return }
            if i == 0 {
                try mixer.queue.sync {
                    for _ in 0..<16 { mixer.ingest(system, microphone: false, at: time) }
                    try requireAnnotation(mixer.buffered == (6000, 0), "250ms queue trims to 125ms")
                }
                mixer.setMuted(false)
            }
            if i == fps || i == fps * 3 / 2 { mixer.setMuted(i == fps) }
            mixer.queue.sync {
                mixer.ingest(system, microphone: false, at: time)
                mixer.ingest(mic, microphone: true, at: time)
            }
            let next = CMTime(value: Int64(i + 1), timescale: Int32(fps))
            while !mixer.queue.sync(execute: { mixer.advance(to: next) }) {
                if let failure = mixer.queue.sync(execute: { mixer.failure }) { throw failure }
                try requireAnnotation(.now < deadline, "audio backpressure at \(i)")
                usleep(500)
            }
            if (i + 1).isMultiple(of: fps * 60) { memory.append(try recordFootprint()) }
        }
    }
    let result = try await writer.finish(at: offset + CMTime(value: Int64(seconds), timescale: 1))
    try requireAnnotation(result?.url == url && source == recordBytes(frame), "finish, immutable capture source")
    if let mixer {
        print("FOOTPRINT interval_s=60 bytes=\(memory) samples=\(mixer.samplesWritten)")
        try requireAnnotation(memory.count == 10 && memory.last! <= memory[1] + 5 * 1024 * 1024 &&
                              mixer.samplesWritten == 28_800_000, "600s memory and sample count")
    }
    try await verifyRecordVideo(url, fps: fps, seconds: seconds)
}

private func checkRecordGIF(in dir: URL, fps: Int) throws {
    let url = dir.appending(path: "\(fps).gif")
    let optimized = dir.appending(path: "optimized-\(fps).gif")
    let encoder = try RecordGifEncoder(url: url, width: 320, height: 180, fps: fps)
    let count = 30
    var plain = Data()
    let destination = CGImageDestinationCreateWithURL(optimized as CFURL, UTType.gif.identifier as CFString, count, nil)!
    for i in 0..<count {
        try autoreleasepool {
            let frame = try recordFrame(width: 320, height: 180, tick: i)
            let time = CMTime(value: Int64(i), timescale: Int32(fps))
            let deadline = ContinuousClock.now + .seconds(3)
            while !encoder.submit(frame, at: time) {
                try requireAnnotation(.now < deadline, "GIF submit \(i)")
                usleep(500)
            }
            let image = recordImage(frame)
            let cs = ((i + 1) * 100 + fps / 2) / fps - (i * 100 + fps / 2) / fps
            let options = [kCGImagePropertyGIFDictionary: [kCGImagePropertyGIFDelayTime: Double(cs) / 100]] as CFDictionary
            CGImageDestinationAddImage(destination, image, options)

            // ImageIO automatically crops multi-image GIFs. Encode each full frame independently,
            // moving its global table to the local descriptor when joining the unchanged LZW payloads.
            let data = NSMutableData()
            let single = CGImageDestinationCreateWithData(data, UTType.gif.identifier as CFString, 1, nil)!
            CGImageDestinationAddImage(single, image, options)
            try requireAnnotation(CGImageDestinationFinalize(single), "ImageIO full frame")
            let bytes = data as Data
            let tableEnd = 13 + (6 << Int(bytes[10] & 7))
            let descriptor = tableEnd + 8
            try requireAnnotation(bytes[10] & 128 != 0 && bytes[tableEnd] == 0x21 && bytes[descriptor] == 0x2c &&
                                  bytes[descriptor + 9] == 0 && bytes[descriptor + 5 ..< descriptor + 9] == bytes[6..<10],
                                  "ImageIO full canvas descriptor")
            if i == 0 {
                plain.append(bytes.prefix(13))
                plain[10] &= 0x70
            }
            plain.append(bytes[tableEnd ..< descriptor + 9])
            plain.append(0x80 | (bytes[10] & 7))
            plain.append(bytes[13..<tableEnd])
            plain.append(bytes[(descriptor + 10)..<(bytes.count - 1)])
        }
    }
    let result = try encoder.close(at: CMTime(value: Int64(count), timescale: Int32(fps)))!
    try requireAnnotation(CGImageDestinationFinalize(destination), "ImageIO GIF finalization")
    plain.append(0x3b)
    let full = plain.count
    let naive = CGImageSourceCreateWithData(plain as CFData, nil)!
    let multi = try optimized.resourceValues(forKeys: [.fileSizeKey]).fileSize!
    try requireAnnotation(CGImageSourceGetCount(naive) == count &&
                          CGImageSourceCreateImageAtIndex(naive, count - 1, nil) != nil, "ImageIO full frames readback")
    let saved = 100.0 * (1 - Double(result.bytes) / Double(full))
    let source = CGImageSourceCreateWithURL(url as CFURL, nil)!
    try requireAnnotation(CGImageSourceGetCount(source) == count, "GIF frame count")
    var duration = 0
    for i in 0..<count {
        try autoreleasepool {
            guard let image = CGImageSourceCreateImageAtIndex(source, i, nil),
                  let read = MicaSurface.copyToOwnedImg(image)?.img,
                  let expected = MicaSurface.copyFromBGRA(pixelBuffer: try recordFrame(width: 320, height: 180, tick: i))
            else { throw AnnotationFailure(check: "GIF readback \(i)") }
            try requireAnnotation(image.width == 320 && image.height == 180, "GIF canvas \(image.width)×\(image.height)")
            let properties = CGImageSourceCopyPropertiesAtIndex(source, i, nil) as! [CFString: Any]
            let gif = properties[kCGImagePropertyGIFDictionary] as! [CFString: Any]
            let seconds = gif[kCGImagePropertyGIFUnclampedDelayTime] as! Double
            duration += Int((seconds * 100).rounded())
            try requireAnnotation(duration == ((i + 1) * 100 + fps / 2) / fps, "GIF delay \(duration) at \(i)")
            for p in 0..<(320 * 180) where (read.raw.px[p] ^ expected.raw.px[p]) & 0xffffff != 0 {
                throw AnnotationFailure(check: "GIF \(i) pixel \(p) \(read.raw.px[p]) != \(expected.raw.px[p])")
            }
        }
    }
    print("GIF fps=\(fps) frames=\(count) diff_px=0 cs=\(duration) bytes=\(result.bytes) ImageIO_full=\(full) ImageIO_auto=\(multi) saved_pct=\(saved)")
    try requireAnnotation(saved >= 60, "GIF size reduction")
}

private func checkRecordBackpressure(in dir: URL) throws {
    let url = dir.appending(path: "gradient.gif")
    let encoder = try RecordGifEncoder(url: url, width: 640, height: 360, fps: 10)
    let frame = try recordFrame(width: 640, height: 360, gradient: true)
    for i in 0..<64 { encoder.submit(frame, at: CMTime(value: Int64(i), timescale: 10)) }
    let result = try encoder.close(at: CMTime(value: 700, timescale: 1))
    let source = CGImageSourceCreateWithURL(url as CFURL, nil)!
    try requireAnnotation(encoder.dropped > 0 && result?.duration == 700 && CGImageSourceGetCount(source) == 2 &&
                          CGImageSourceCreateImageAtIndex(source, 1, nil) != nil, "GIF drop-newest, merge, long delay")
    let discard = dir.appending(path: "discard.gif")
    let gif = try RecordGifEncoder(url: discard, width: 640, height: 360, fps: 15)
    gif.submit(frame, at: .zero)
    gif.cancel()
    let video = dir.appending(path: "discard.mp4")
    let mp4 = try RecordMp4Writer(url: video, width: 640, height: 360, fps: 30, audio: false)
    try mp4.append(frame, at: .zero)
    mp4.cancel()
    try requireAnnotation(!FileManager.default.fileExists(atPath: discard.path) &&
                          !FileManager.default.fileExists(atPath: video.path), "cancel removes MP4 and GIF")
    print("PASS RecordGifQueue drop-newest=\(encoder.dropped)/64 quantization, identical frames, 700s delay, cancel cleanup")
}

@MainActor func checkS6A(suite: String) async throws {
    let defaults = AppConfig.shared.defaults
    let saved = defaults.persistentDomain(forName: suite)
    let dir = FileManager.default.temporaryDirectory.appending(path: UUID().uuidString, directoryHint: .isDirectory)
    try FileManager.default.createDirectory(at: dir, withIntermediateDirectories: true)
    defer {
        defaults.setPersistentDomain(saved ?? [:], forName: suite)
        try? FileManager.default.removeItem(at: dir)
        DrawQueue.sync { DrawQueue.releaseScratch() }
        MemoryReclaim.flushDeferred()
    }
    let keys = ["rec_dir", "rec_fps", "rec_gif_fps", "rec_countdown", "rec_cursor", "rec_click_fx", "rec_audio"]
    try requireAnnotation(keys.allSatisfy { defaults.object(forKey: $0) == nil }, "rec_* lazy startup")
    try requireAnnotation(RecordConfig.current == RecordConfig() && keys.allSatisfy { defaults.object(forKey: $0) != nil },
                          "seven record defaults")
    let standard = URL.downloadsDirectory.appending(path: "Mica/Recordings", directoryHint: .isDirectory)
    let parent = standard.deletingLastPathComponent()
    let parentExisted = FileManager.default.fileExists(atPath: parent.path)
    let existed = FileManager.default.fileExists(atPath: standard.path)
    func directory() -> String { FileNaming(defaults: defaults, window: nil).recordingDirectory().path }
    try requireAnnotation(directory() == standard.path, "default recording directory")
    if !existed { _ = rmdir(standard.path) }
    if !parentExisted { _ = rmdir(parent.path) }
    defaults.set(dir.path, forKey: "save_dir")
    try requireAnnotation(directory() == dir.path, "follow screenshot directory")
    let custom = dir.appending(path: "custom", directoryHint: .isDirectory)
    let preferences = RecordConfig(directory: custom.path, fps: 60, gifFPS: 10, countdown: 0,
                                   cursor: false, clickFX: true, audio: .both)
    RecordConfig.current = preferences
    try requireAnnotation(RecordConfig.current == preferences && directory() == custom.path, "record directory override")
    RecordConfig.current.directory = "/dev/null/recordings"
    try requireAnnotation(directory() == URL.moviesDirectory.path, "unavailable recording directory")
    let image = recordImage(try recordFrame())
    let screens = [0, 1].map { index -> DisplaySnapshot in
        let rect = CGRect(x: index * 96, y: 0, width: 96, height: 54)
        return DisplaySnapshot(displayID: UInt32(index + 1), appKitFrame: rect, quartzFrame: rect,
                               safeTopInset: 0, scale: 2, colorSpace: .sRGB, cgImage: image)
    }
    func selection(_ width: CGFloat) -> RecordRequest? {
        RecordRequest(format: .mp4, selection: CGRect(x: 86, y: 2, width: width, height: 32.5),
                      screens: screens, geometry: DisplayGeometry(primaryHeight: 54))
    }
    let request = selection(50.5)
    try requireAnnotation(request?.displayID == 2 && request?.width == 80 && request?.height == 64 &&
                          request?.sourceRect.origin == CGPoint(x: 0, y: 2) && selection(25) == nil,
                          "largest display intersection, even pixels and minimum")
    print("PASS seven lazy preferences, recording paths and single-display crop")
    try checkRecordGIF(in: dir, fps: 10)
    try checkRecordGIF(in: dir, fps: 15)
    try checkRecordBackpressure(in: dir)
    for fps in RecordConfig.videoRates {
        try await checkRecordMP4(in: dir, fps: fps, seconds: fps == 60 ? 600 : 1)
    }
    print("PASS first video PTS anchor, pre-video audio dropped, immutable ripple source, dual mix and mute")
}
