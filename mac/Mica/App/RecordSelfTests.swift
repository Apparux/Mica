#if MICA_SELF_TEST
import AppKit
import Carbon
import AVFoundation
import ImageIO
import ScreenCaptureKit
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

func recordFrame(width: Int = 192, height: Int = 108, tick: Int = 0, gradient: Bool = false) throws -> CVPixelBuffer {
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

private func recordMarkerPixels(_ image: OwnedImg?, request: RecordRequest) throws -> (panel: Int, bar: Int) {
    guard let image, image.raw.w == request.width, image.raw.h == request.height else {
        throw AnnotationFailure(check: "desktop frame dimensions")
    }
    var panel = 0, bar = 0
    for i in 0..<(request.width * request.height) {
        let pixel = image.raw.px[i]
        let red = (pixel >> 16) & 255, green = (pixel >> 8) & 255, blue = pixel & 255
        if red > 215 && green < 40 && blue > 215 { panel += 1 }
        if red < 40 && green > 215 && blue < 40 { bar += 1 }
    }
    return (panel, bar)
}

func recordPCM(rate: Int, channels: Int, frames: Int, level: Int16, malformed: Bool = false) throws -> CMSampleBuffer {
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
    if malformed {
        pcm.floatChannelData![0][0] = .nan
        pcm.floatChannelData![1][0] = .infinity
        pcm.floatChannelData![0][1] = -.infinity
        pcm.floatChannelData![1][1] = .greatestFiniteMagnitude
    }
    let timing = CMSampleTimingInfo(duration: CMTime(value: 1, timescale: Int32(rate)),
                                    presentationTimeStamp: .zero, decodeTimeStamp: .invalid)
    let sample = try CMSampleBuffer(dataBuffer: nil, formatDescription: format.formatDescription, numSamples: frames,
                                    sampleTimings: [timing], sampleSizes: [4]) { _ in noErr }
    try sample.setDataBuffer(fromAudioBufferList: pcm.audioBufferList)
    try requireAnnotation(CMSampleBufferSetDataReady(sample) == noErr, "planar audio fixture")
    return sample
}

private func emptyRecordPCM(rate: Int) throws -> CMSampleBuffer {
    let format = AVAudioFormat(commonFormat: .pcmFormatFloat32, sampleRate: Double(rate), channels: 2,
                               interleaved: false)!
    let timing = CMSampleTimingInfo(duration: CMTime(value: 1, timescale: Int32(rate)),
                                    presentationTimeStamp: .zero, decodeTimeStamp: .invalid)
    let sample = try CMSampleBuffer(dataBuffer: nil, formatDescription: format.formatDescription, numSamples: 8,
                                    sampleTimings: [timing], sampleSizes: [4]) { _ in noErr }
    try requireAnnotation(CMSampleBufferSetDataReady(sample) == noErr, "empty PCM fixture readiness")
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
    let writer = try RecordMp4Writer(url: url, width: 192, height: 108, fps: fps,
                                     audio: seconds == 600, automaticClock: false)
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
                                  "pre-video audio dropped")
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
                try mixer.queue.sync {
                    mixer.ingest(try emptyRecordPCM(rate: 48_000), microphone: false, at: time)
                    try requireAnnotation(mixer.buffered == (0, 0) && mixer.failure == nil, "empty PCM after video anchor")
                    let malformed = try recordPCM(rate: 48_000, channels: 2, frames: 8, level: 1000, malformed: true)
                    mixer.ingest(malformed, microphone: false, at: time)
                    try requireAnnotation(mixer.buffered == (8, 0), "non-finite PCM reaches active mixer")
                }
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

private func produceRecordMP4(in dir: URL, fps: Int) async throws {
    let url = dir.appending(path: "production-\(fps).mp4")
    let writer = try RecordMp4Writer(url: url, width: 192, height: 108, fps: fps, audio: true, automaticClock: false)
    guard let mixer = writer.mixer else { throw AnnotationFailure(check: "production audio mixer") }
    let frame = try recordFrame()
    let system = try recordPCM(rate: 48_000, channels: 2, frames: 48_000 / fps, level: 5000)
    let mic = try recordPCM(rate: 24_000, channels: 1, frames: 24_000 / fps, level: 6000)
    let base = CMTime(value: 1, timescale: 1)
    let pauseGap = CMTime(value: 1, timescale: 1)
    var offset = base
    var ripples = RecordClickRipple()
    ripples.add(at: CGPoint(x: 40, y: 40), scale: 1, right: false, time: base)
    for i in 0..<fps {
        try autoreleasepool {
            let elapsed = CMTime(value: Int64(i), timescale: Int32(fps))
            if i == fps / 2 {
                writer.setPaused(true, at: offset + elapsed)
                offset = offset + pauseGap
                writer.setPaused(false, at: offset + elapsed)
            }
            let time = offset + elapsed
            ripples.expire(at: time)
            let deadline = ContinuousClock.now + .seconds(5)
            while try !writer.append(frame, at: time, ripples: ripples) {
                try requireAnnotation(.now < deadline, "production MP4 backpressure")
                usleep(500)
            }
            try mixer.queue.sync {
                mixer.ingest(system, microphone: false, at: time)
                mixer.ingest(mic, microphone: true, at: time)
                try requireAnnotation(mixer.buffered.0 > 0 && mixer.buffered.1 > 0, "production audio inputs")
            }
            let next = CMTime(value: Int64(i + 1), timescale: Int32(fps))
            while !mixer.queue.sync(execute: { mixer.advance(to: next) }) {
                if let failure = mixer.queue.sync(execute: { mixer.failure }) { throw failure }
                try requireAnnotation(.now < deadline, "production audio backpressure")
                usleep(500)
            }
        }
    }
    let result = try await writer.finish(at: offset + CMTime(value: 1, timescale: 1))
    try requireAnnotation(result?.duration == 1 && (result?.bytes ?? 0) > 0 &&
                          mixer.samplesWritten == 48_000 / 1024 * 1024, "production MP4 and 48 kHz mix")
    try FileManager.default.removeItem(at: url)
}

private func produceRecordGIF(in dir: URL, fps: Int) throws {
    let url = dir.appending(path: "production-\(fps).gif")
    let encoder = try RecordGifEncoder(url: url, width: 320, height: 180, fps: fps)
    for i in 0..<fps {
        let frame = try recordFrame(width: 320, height: 180, tick: i)
        let deadline = ContinuousClock.now + .seconds(5)
        while !encoder.submit(frame, at: CMTime(value: Int64(i), timescale: Int32(fps))) {
            try requireAnnotation(.now < deadline, "production GIF backpressure")
            usleep(500)
        }
    }
    let result = try encoder.close(at: CMTime(value: 1, timescale: 1))
    try requireAnnotation(result?.duration == 1 && (result?.bytes ?? 0) > 0, "production GIF")
    try FileManager.default.removeItem(at: url)
}

@MainActor private func exerciseRecordSettings(allPages: Bool) throws {
    let settings = SettingsWindowController()
    defer { settings.close() }
    if allPages {
        settings.translateStore = TranslateStore.shared
        for tab in SettingsWindowController.Tab.allCases where tab != .record {
            try autoreleasepool {
                settings.select(tab)
                try requireAnnotation(settings.window?.title == tab.label, "settings \(tab)")
            }
        }
    }
    settings.present(.record)
    settings.window?.displayIfNeeded()
    guard let page = settings.window?.contentView as? RecordSettingsView else {
        throw AnnotationFailure(check: "production record settings")
    }
    page.videoRate.selectItem(at: 2)
    page.gifRate.selectItem(at: 0)
    page.audio.selectItem(at: 3)
    NSApp.sendAction(page.audio.action!, to: page.audio.target, from: page.audio)
    page.clickFX.performClick(nil)
    page.countdown.performClick(nil)
    let changed = RecordConfig(fps: 60, gifFPS: 10, countdown: 0, clickFX: true, audio: .both)
    try requireAnnotation(RecordConfig.current == changed, "record controls changed")
    page.resetPage()
    try requireAnnotation(RecordConfig.current == RecordConfig(), "record settings reset")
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
    let keys = ["rec_dir", "rec_fps", "rec_gif_fps", "rec_countdown", "rec_cursor", "rec_click_fx", "rec_audio", "rec_hide_bar"]
    try requireAnnotation(keys.allSatisfy { defaults.object(forKey: $0) == nil }, "rec_* lazy startup")
    try requireAnnotation(RecordConfig.current == RecordConfig() && keys.allSatisfy { defaults.object(forKey: $0) != nil },
                          "eight record defaults")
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
    print("PASS eight lazy preferences, recording paths and single-display crop")
    try checkRecordGIF(in: dir, fps: 10)
    try checkRecordGIF(in: dir, fps: 15)
    try checkRecordBackpressure(in: dir)
    for fps in RecordConfig.videoRates {
        try await checkRecordMP4(in: dir, fps: fps, seconds: fps == 60 ? 600 : 1)
    }
    print("PASS first video PTS anchor, pre-video audio dropped, empty/NaN/Inf PCM after anchor, immutable ripple source, dual mix and mute")
}

@MainActor func recordingRequest(_ format: RecordFormat, width: Int = 192, height: Int = 108) throws -> RecordRequest {
    let screen = NSScreen.screens[0]
    let geometry = DisplayGeometry(screens: NSScreen.screens)
    let display = geometry.toQuartz(screen.frame)
    let scale = screen.backingScaleFactor
    let size = CGSize(width: CGFloat(width) / scale, height: CGFloat(height) / scale)
    let area = CGRect(x: floor(display.midX - size.width / 2), y: floor(display.midY - size.height / 2),
                      width: size.width, height: size.height)
    let snapshot = DisplaySnapshot(displayID: screen.displayID, appKitFrame: screen.frame, quartzFrame: display,
                                   safeTopInset: 0, scale: scale, colorSpace: .sRGB, cgImage: recordImage(try recordFrame()))
    return RecordRequest(format: format, selection: area, screens: [snapshot], geometry: geometry)!
}

@MainActor func waitRecord(_ stage: String, _ condition: () -> Bool) async throws {
    let end = ContinuousClock.now + .seconds(15)
    while !condition() {
        try requireAnnotation(.now < end, "timeout waiting for \(stage)")
        try await Task.sleep(for: .milliseconds(10))
    }
}

@MainActor private func recordKey(_ code: Int) throws {
    var event: EventRef?
    guard CreateEvent(nil, OSType(kEventClassKeyboard), UInt32(kEventHotKeyPressed),
                      GetCurrentEventTime(), 0, &event) == noErr, let event else {
        throw AnnotationFailure(check: "record key")
    }
    defer { ReleaseEvent(event) }
    var key = EventHotKeyID(signature: 0x4d524543, id: UInt32(code))
    try requireAnnotation(SetEventParameter(event, EventParamName(kEventParamDirectObject), EventParamType(typeEventHotKeyID),
                                            MemoryLayout<EventHotKeyID>.size, &key) == noErr &&
                          SendEventToEventTarget(event, GetApplicationEventTarget()) == noErr, "Carbon record \(code)")
}

@MainActor private func checkRecordEntry() throws {
    let frame = try recordFrame()
    for picture in [true, false] {
        let editor = AnnotationSession(baseImg: MicaSurface.copyFromBGRA(pixelBuffer: frame)!,
                                       colorSpace: CGColorSpace(name: CGColorSpace.sRGB)!, scale: 1,
                                       annotations: [], isPictureMode: picture)!
        let buttons = editor.toolbar.main.buttons.filter { [-12, -13].contains($0.tag) }
        try requireAnnotation(buttons.map(\.tag) == (picture ? [] : [-12, -13]), "record toolbar \(picture)")
        var received = [RecordFormat]()
        editor.onAction = { if case .selection(.record(let format)) = $0 { received.append(format) } }
        for button in buttons { try press(button) }
        for flag in [NSEvent.ModifierFlags.command, .control] {
            for code in [kVK_ANSI_R, kVK_ANSI_G] {
                let event = NSEvent.keyEvent(with: .keyDown, location: .zero, modifierFlags: [flag, .shift], timestamp: 0,
                                             windowNumber: 0, context: nil, characters: "", charactersIgnoringModifiers: "",
                                             isARepeat: false, keyCode: UInt16(code))!
                try requireAnnotation(editor.keyDown(event) == !picture, "picture shortcut \(code) \(picture)")
            }
        }
        try requireAnnotation(received == (picture ? [] : [.mp4, .gif, .mp4, .gif, .mp4, .gif]), "toolbar and shortcuts")
    }
    let overlay = OverlaySessionController()
    let area = CGRect(x: 0, y: 0, width: 192, height: 108)
    overlay.makeEditor = { AnnotationSession(baseImg: $0, colorSpace: $1, scale: $2, annotations: [], isPictureMode: false, toolbarSnapshot: $3) }
    var format: RecordFormat?
    overlay.onRecord = { format = $0.format }
    overlay.begin(geometry: DisplayGeometry(primaryHeight: 108), desktop: area, mode: .selection,
                  action: .selection(.record(.gif)))
    defer { overlay.teardown() }
    overlay.present(DisplaySnapshot(displayID: 1, appKitFrame: area.offsetBy(dx: -12000, dy: -12000),
                                    quartzFrame: area, safeTopInset: 0, scale: 1, colorSpace: .sRGB, cgImage: recordImage(frame)))
    let select = NSEvent.keyEvent(with: .keyDown, location: .zero, modifierFlags: .command, timestamp: 0,
                                  windowNumber: 0, context: nil, characters: "a", charactersIgnoringModifiers: "a",
                                  isARepeat: false, keyCode: UInt16(kVK_ANSI_A))!
    try requireAnnotation(overlay.keyDown(select) && format == .gif && !overlay.hasActiveEscapeHotKey,
                          "pending recording starts on selection and releases overlay")
    print("PASS toolbar IC_REC/IC_GIF, Shift+Cmd/Ctrl R/G, disabled in picture mode, pending selection")
}

@MainActor private func checkRecordSettings(_ dir: URL) throws {
    let settings = SettingsWindowController()
    defer { settings.close() }
    let window = try checkSettingsLayout(settings)
    settings.select(.record)
    let page = window.contentView as! RecordSettingsView
    page.setDirectory(dir.path)
    page.videoRate.selectItem(at: 2)
    page.gifRate.selectItem(at: 0)
    page.audio.selectItem(at: 3)
    page.countdown.state = .off
    page.clickFX.state = .on
    page.hideBar.state = .on
    page.cursor.state = .off
    try press(page.cursor)
    try requireAnnotation(!page.clickFX.isEnabled && RecordConfig.current ==
                          RecordConfig(directory: dir.path, fps: 60, gifFPS: 10, countdown: 0, cursor: false,
                                       clickFX: true, audio: .both, hideBar: true), "all eight persisted controls")
    page.destination.selectItem(at: 0)
    try press(page.destination)
    try requireAnnotation(RecordConfig.current.directory.isEmpty, "follow screenshot directory")
    page.resetPage()
    try requireAnnotation(page.clickFX.isEnabled && RecordConfig.current == RecordConfig(), "reset recording settings")
    try press(page.shortcuts)
    try requireAnnotation(window.contentView is HotkeysSettingsView && HotkeyAction.allCases.count == 17 &&
                          AppConfig.shared[.record] == "none", "record shortcut page")
    print("PASS S6B pages=10x8 hotkeys=16 record settings persistence, reset and shortcut link")
}

@MainActor private func checkRecordToast(_ board: NSPasteboard) throws -> URL {
    guard let toast = RecordToastPanel.current, toast.isVisible, toast.buttons.count == 4,
          let string = board.string(forType: .fileURL), let url = URL(string: string) else {
        throw AnnotationFailure(check: "saved recording file URL and Toast")
    }
    defer { toast.close() }
    var actions = [URL]()
    toast.reveal = { actions.append($0) }
    toast.play = { actions.append($0) }
    board.clearContents()
    for (i, button) in toast.buttons.enumerated() {
        try requireAnnotation(button.toolTip?.isEmpty == false, "toast action \(i)")
        try press(button)
        if i == 0 { try requireAnnotation(board.string(forType: .fileURL) == string, "copy recording file") }
    }
    try requireAnnotation(actions == [url, url] && board.string(forType: .string) == url.path, "reveal/play/copy path")
    return url
}

private func playableMovie(_ url: URL) async throws -> CGImage {
    let asset = AVURLAsset(url: url)
    let (playable, duration) = try await asset.load(.isPlayable, .duration)
    try requireAnnotation(playable && duration.seconds > 0, "playable MP4 \(duration.seconds)")
    return try await AVAssetImageGenerator(asset: asset).image(at: .zero).image
}

@MainActor func checkS6B(suite: String) async throws {
    let config = AppConfig.shared
    let saved = config.defaults.persistentDomain(forName: suite)
    let board = NSPasteboard.withUniqueName()
    let dir = FileManager.default.temporaryDirectory.appending(path: UUID().uuidString, directoryHint: .isDirectory)
    try FileManager.default.createDirectory(at: dir, withIntermediateDirectories: true)
    defer {
        RecordToastPanel.current?.close()
        board.releaseGlobally()
        config.defaults.setPersistentDomain(saved ?? [:], forName: suite)
        L10n.reload()
        try? FileManager.default.removeItem(at: dir)
    }
    try checkRecordEntry()
    try checkRecordSettings(dir)
    config.onboardingShown = true
    config[.pin] = "none"
    config[.capture] = "none"
    config[.record] = "Cmd+Ctrl+Alt+Shift+8"
    let delegate = AppDelegate()
    delegate.applicationDidFinishLaunching(Notification(name: NSApplication.didFinishLaunchingNotification))
    let menu = delegate.statusMenu
    delegate.menuNeedsUpdate(menu)
    let coordinator = delegate.coordinator
    coordinator.session.pasteboard = board
    defer {
        delegate.hotkeys.isTemporarilyDisabled = true
        NSApp.mainMenu = nil
    }
    let entry = menu.items.first { $0.representedObject as? HotkeyAction == .record }!
    try requireAnnotation(!entry.isHidden && delegate.hotkeys.status[.record] == .registered, "idle recording hotkey")
    let settingsItem = menu.items.first { $0.action == #selector(AppDelegate.showSettings) }!
    let updateItem = menu.item(withTitle: L10n.tr("M_UPDATE") + "…")!
    let release = UpdateRelease(tag: "v2.3.6-mac.1", link: UpdateRelease.tagRoot + "v2.3.6-mac.1")!
    delegate.receivedAutomaticUpdate(.newer(release), fullscreen: true)
    try requireAnnotation(!settingsItem.isHidden && !updateItem.isHidden && updateItem.title.contains(release.tag),
                          "idle settings and available update menu")
    let request = try recordingRequest(.mp4)
    let frame = try recordFrame()
    coordinator.makeRecording = { request, callbacks in
        RecordSessionController(request: request, callbacks: callbacks) { engine in
            let settings = engine.configuration(cursor: true)
            try requireAnnotation(settings.queueDepth == 4 && settings.width == 192 && settings.height == 108 &&
                                  settings.sourceRect == request.sourceRect && settings.colorSpaceName == CGColorSpace.sRGB &&
                                  settings.showsCursor && settings.excludesCurrentProcessAudio, "SCStream configuration")
            engine.video.sync { engine.receive(frame, at: RecordCaptureEngine.now) }
        }
    }
    for reason in ["cancel", "stop-sharing", "display", "sleep", "hotkey", "discard", "quit"] {
        RecordConfig.current = RecordConfig(directory: dir.path, countdown: 3, clickFX: true)
        coordinator.session.onRecord?(request)
        guard let controller = coordinator.recording as? RecordSessionController else {
            throw AnnotationFailure(check: "record factory")
        }
        let controls = controller.bar.controls
        try requireAnnotation(controller.state == .ready && controls[.audio] != nil && controller.keys[kVK_Return] != nil &&
                              controller.keys[kVK_Escape] != nil && entry.isHidden && settingsItem.isHidden && updateItem.isHidden,
                              "ready keys and menu")
        controller.perform(.format, index: 1)
        try requireAnnotation(controller.request.format == .gif && controller.bar.controls[.audio] == nil, "silent GIF")
        controller.perform(.format, index: 0)
        try recordKey(kVK_Return)
        try requireAnnotation(controller.state == .countdown && controller.keys[kVK_Escape] != nil, "countdown")
        if reason == "cancel" {
            try recordKey(kVK_Escape)
            try await waitRecord("cancel") { controller.ended }
            try requireAnnotation(coordinator.recording == nil && controller.keys.isEmpty &&
                                  (try FileManager.default.contentsOfDirectory(atPath: dir.path)).isEmpty, "cancel cleanup")
            continue
        }
        try recordKey(kVK_Return)
        try await waitRecord("first frame") { controller.engine?.hasFrame == true || controller.ended }
        guard let url = controller.engine?.url else { throw AnnotationFailure(check: "first frame \(reason)") }
        try requireAnnotation(controller.state == .recording && Set(controller.keys.keys) == [kVK_ANSI_P] &&
                              menu.item(withTitle: L10n.tr("REC_TRAY_PAUSE"))?.isHidden == false &&
                              menu.items.contains { !$0.isHidden && $0.title.hasPrefix(L10n.tr("REC_TRAY_END")) },
                              "recording keys and menu")
        coordinator.quickCapture()
        coordinator.startCountdown(seconds: 3)
        coordinator.startCapture()
        try requireAnnotation(!coordinator.isQuickCapturing && coordinator.countdown.secondsRemaining == 0 &&
                              !coordinator.isOverlayActive, "recording mutual exclusion")
        if reason == "stop-sharing" {
            try recordKey(kVK_ANSI_P)
            try requireAnnotation(controller.state == .paused && controller.keys[kVK_Escape] == nil &&
                                  menu.item(withTitle: L10n.tr("REC_TRAY_RESUME"))?.isHidden == false, "pause and menu")
            try recordKey(kVK_ANSI_P)
            try requireAnnotation(controller.state == .recording, "resume")
            controller.engine?.click(CGPoint(x: request.selection.midX, y: request.selection.midY), right: true)
            try requireAnnotation(controller.engine?.hasRippleTimer == true, "click driver started")
            try await waitRecord("ripple timer suspended") { controller.engine?.hasRippleTimer == false }
        }
        var quit = false
        switch reason {
        case "stop-sharing": controller.engine?.captureStopped()
        case "display": coordinator.displayLayoutChanged([])
        case "sleep": NSWorkspace.shared.notificationCenter.post(name: NSWorkspace.willSleepNotification, object: nil)
        case "hotkey": delegate.hotkeys.trigger(.record, fullscreen: false)
        case "quit":
            let reply = coordinator.endSessions { quit = true }
            try requireAnnotation(reply == .terminateLater && !quit, "termination waits for finalization")
        default: try press(controller.bar.controls[.discard]!)
        }
        try await waitRecord(reason) { [weak engine = controller.engine] in controller.ended && engine == nil }
        try requireAnnotation(controller.keys.isEmpty && !controller.bar.isVisible && coordinator.recording == nil &&
                              !entry.isHidden && quit == (reason == "quit"), "release \(reason)")
        if reason == "discard" {
            try requireAnnotation(!FileManager.default.fileExists(atPath: url.path) && RecordToastPanel.current == nil,
                                  "discard removes file and suppresses toast")
            continue
        }
        let copied = try checkRecordToast(board)
        let image = try await playableMovie(url)
        try requireAnnotation(copied.path == url.path && image.width == 192 && image.height == 108, "saved \(reason)")
        print("PASS recording \(reason) playable MP4 \(image.width)x\(image.height) pasteboard=URL toast=4 released=YES")
    }
    print("PASS ready/countdown/live/paused/saving, Carbon Return/Esc/Ctrl-Shift-P, mutual exclusion, cancel/discard")
}

@MainActor private func checkS6DesktopRecording(_ suite: String) async throws {
    try requireAnnotation(PermissionState.granted && !NSScreen.screens.isEmpty, "desktop recording needs Screen Recording permission")
    let defaults = AppConfig.shared.defaults
    let saved = defaults.persistentDomain(forName: suite)
    let dir = FileManager.default.temporaryDirectory.appending(path: UUID().uuidString, directoryHint: .isDirectory)
    try FileManager.default.createDirectory(at: dir, withIntermediateDirectories: true)
    let board = NSPasteboard.withUniqueName()
    defer {
        RecordToastPanel.current?.close()
        defaults.setPersistentDomain(saved ?? [:], forName: suite)
        board.releaseGlobally()
        try? FileManager.default.removeItem(at: dir)
    }
    RecordConfig.current = RecordConfig(directory: dir.path, countdown: 0, clickFX: true)
    let request = try recordingRequest(.mp4, width: 1024, height: 320)
    let area = request.geometry.toAppKit(request.selection)
    let own = NSPanel(contentRect: CGRect(x: area.midX - 64, y: area.midY + 6, width: 128, height: 40),
                      styleMask: [.borderless, .nonactivatingPanel], backing: .buffered, defer: false)
    own.level = .statusBar
    own.backgroundColor = NSColor(srgbRed: 1, green: 0, blue: 1, alpha: 1)
    own.isOpaque = true
    own.collectionBehavior = [.canJoinAllSpaces, .fullScreenAuxiliary]
    own.orderFrontRegardless()
    defer { own.close() }
    let desktop = try await SCShareableContent.excludingDesktopWindows(false, onScreenWindowsOnly: true)
    guard let display = desktop.displays.first(where: { $0.displayID == request.displayID }) else {
        throw AnnotationFailure(check: "positive fixture display")
    }
    let unfiltered = SCContentFilter(display: display, excludingWindows: [])
    if #available(macOS 14.2, *) { unfiltered.includeMenuBar = true }

    func capture(_ format: RecordFormat, interrupt: Bool = false) async throws -> URL {
        var selection = request
        selection.format = format
        var states = [RecordSessionState]()
        var result: RecordResult?
        let controller = RecordSessionController(request: selection, callbacks: RecordSessionCallbacks(
            pasteboard: board, onState: { states.append($0) }, onEnd: { result = $0 }, showMessage: { _ in }))
        controller.start()
        try requireAnnotation(controller.state == .ready && controller.isFrameVisible && controller.isBarVisible,
                              "desktop recording chrome")
        controller.perform(.start)
        try await waitRecord("desktop first frame") { controller.engine?.hasFrame == true || controller.ended }
        guard let config = controller.engine?.configuration(cursor: false), controller.engine?.capturedWidth == request.width else {
            throw AnnotationFailure(check: "desktop \(format) engine or first frame")
        }
        try requireAnnotation(config.queueDepth == 4 && config.sourceRect == request.sourceRect &&
                              config.colorSpaceName == CGColorSpace.sRGB && config.excludesCurrentProcessAudio,
                              "desktop SCStream configuration")
        if !interrupt {
            let bar = controller.bar
            bar.setFrameOrigin(CGPoint(x: area.midX - bar.frame.width / 2, y: area.midY - bar.frame.height - 6))
            bar.controls[.cursor]?.layer?.backgroundColor = NSColor(srgbRed: 0, green: 1, blue: 0, alpha: 1).cgColor
            bar.displayIfNeeded()
            try requireAnnotation(area.contains(own.frame) && area.contains(bar.frame), "both fixtures in capture rect")
            try await Task.sleep(for: .milliseconds(150))
            let positive = try await SCScreenshotManager.captureImage(contentFilter: unfiltered, configuration: config)
            let markers = try recordMarkerPixels(MicaSurface.copyToOwnedImg(positive)?.img, request: request)
            try requireAnnotation(markers.panel > 0 && markers.bar > 0, "positive \(format) pixels \(markers)")
            print("S6_POSITIVE format=\(format.rawValue) fixture_pixels=\(markers.panel) bar_pixels=\(markers.bar)")
            controller.engine?.click(CGPoint(x: request.selection.midX, y: request.selection.midY), right: false)
            try await Task.sleep(for: .milliseconds(420))
            controller.stop()
        }
        if interrupt { controller.engine?.captureStopped() }
        try await waitRecord("desktop \(format) finish") { [weak engine = controller.engine] in
            controller.ended && engine == nil
        }
        guard let result else { throw AnnotationFailure(check: "desktop \(format) saved result") }
        try requireAnnotation(states.contains(.recording) && states.contains(.saving) && controller.keys.isEmpty &&
                              !controller.isFrameVisible && !controller.isBarVisible && RecordToastPanel.current?.isVisible == true &&
                              result.url.deletingLastPathComponent().standardizedFileURL.path == dir.standardizedFileURL.path,
                              "desktop \(format) release, toast and output directory")
        RecordToastPanel.current?.close()
        return result.url
    }

    let movie = try await capture(.mp4)
    let asset = AVURLAsset(url: movie)
    guard try await asset.load(.isPlayable), let track = try await asset.loadTracks(withMediaType: .video).first else {
        throw AnnotationFailure(check: "desktop MP4 playback")
    }
    let reader = try AVAssetReader(asset: asset)
    let output = AVAssetReaderTrackOutput(track: track, outputSettings: [
        kCVPixelBufferPixelFormatTypeKey as String: kCVPixelFormatType_32BGRA
    ])
    reader.add(output)
    try requireAnnotation(reader.startReading(), "desktop MP4 reader")
    var mp4Frames = 0, mp4LeakPixels = 0
    while let sample = output.copyNextSampleBuffer() {
        guard let frame = sample.imageBuffer else { throw AnnotationFailure(check: "desktop MP4 frame \(mp4Frames)") }
        let markers = try recordMarkerPixels(MicaSurface.copyFromBGRA(pixelBuffer: frame), request: request)
        mp4LeakPixels += markers.panel + markers.bar
        mp4Frames += 1
    }
    try requireAnnotation(reader.status == .completed && mp4Frames > 1 && mp4LeakPixels == 0,
                          "desktop MP4 pixels frames=\(mp4Frames) leakage=\(mp4LeakPixels)")

    let gif = try await capture(.gif)
    guard let gifSource = CGImageSourceCreateWithURL(gif as CFURL, nil) else {
        throw AnnotationFailure(check: "desktop GIF source")
    }
    let gifFrames = CGImageSourceGetCount(gifSource)
    var gifLeakPixels = 0
    for index in 0..<gifFrames {
        guard let frame = CGImageSourceCreateImageAtIndex(gifSource, index, nil) else {
            throw AnnotationFailure(check: "desktop GIF frame \(index)")
        }
        let markers = try recordMarkerPixels(MicaSurface.copyToOwnedImg(frame)?.img, request: request)
        gifLeakPixels += markers.panel + markers.bar
    }
    try requireAnnotation(gifFrames > 1 && gifLeakPixels == 0, "desktop GIF pixels frames=\(gifFrames) leakage=\(gifLeakPixels)")

    let interrupted = try await capture(.mp4, interrupt: true)
    let image = try await playableMovie(interrupted)
    try requireAnnotation(image.width == request.width && image.height == request.height, "interrupted frame dimensions")
    print("S6_DESKTOP_STREAM size=\(image.width)x\(image.height) mp4_frames=\(mp4Frames) mp4_leakage_pixels=\(mp4LeakPixels) gif_frames=\(gifFrames) gif_leakage_pixels=\(gifLeakPixels) interrupted=PASS")
    print("PASS real SCStream MP4/GIF, positive panel and bar, zero leakage pixels, captureStopped playable, released=YES")
}

@MainActor func checkS6C(suite: String, desktop: Bool) async throws {
    if desktop {
        try await checkS6DesktopRecording(suite)
        return
    }
    let defaults = AppConfig.shared.defaults
    let saved = defaults.persistentDomain(forName: suite)
    let dir = FileManager.default.temporaryDirectory.appending(path: UUID().uuidString, directoryHint: .isDirectory)
    try FileManager.default.createDirectory(at: dir, withIntermediateDirectories: true)
    let board = NSPasteboard.withUniqueName()
    defer {
        RecordToastPanel.current?.close()
        board.releaseGlobally()
        defaults.setPersistentDomain(saved ?? [:], forName: suite)
        try? FileManager.default.removeItem(at: dir)
    }
    let second = CMTime(value: 1, timescale: 1)
    var timeline = RecordTimeline()
    timeline.begin(at: .zero)
    timeline.setPaused(true, at: second)
    timeline.setPaused(true, at: second + second)
    try requireAnnotation(timeline.elapsed(at: second + second) == second, "duplicate pause must keep first PTS")
    timeline.setPaused(false, at: second + second)
    timeline.setPaused(false, at: second + second + second)
    try requireAnnotation(timeline.elapsed(at: second + second + second) == second + second, "duplicate resume offset")
    var result: RecordResult?
    RecordConfig.current = RecordConfig(directory: dir.path, countdown: 0)
    let fixture = try recordFrame()
    let controller = RecordSessionController(request: try recordingRequest(.mp4), callbacks: RecordSessionCallbacks(
        pasteboard: board, onState: { _ in }, onEnd: { result = $0 }, showMessage: { _ in })) { engine in
        engine.setPaused(true)
        engine.video.sync { engine.receive(fixture, at: RecordCaptureEngine.now) }
        try requireAnnotation(!engine.hasFrame, "paused first frame must stay pending")
        engine.setPaused(false)
    }
    controller.start()
    controller.perform(.start)
    try await waitRecord("s6c static first frame") { controller.engine?.hasFrame == true || controller.ended }
    try requireAnnotation(controller.engine?.hasFrame == true, "resume emits the single pending frame")
    controller.stop()
    try await waitRecord("s6c synthetic session") { controller.ended }
    guard let result else { throw AnnotationFailure(check: "s6c missing movie") }
    let image = try await playableMovie(result.url)
    try requireAnnotation(image.width == 192 && image.height == 108 && controller.engine == nil &&
                          controller.keys.isEmpty && !controller.isBarVisible && !controller.isFrameVisible, "s6c cleanup")
    print("PASS S6C idempotent pause/resume, pause before first frame, static frame playable, released=YES")
}

@MainActor func checkS6(suite: String, desktop: Bool) async throws {
    try await checkS6A(suite: suite)
    try await checkS6B(suite: suite)
    try await checkS6C(suite: suite, desktop: desktop)
}

@MainActor func measureS6(_ mode: String, host: AppDelegate? = nil,
                          afterSettings: (() async throws -> Void)? = nil) async throws {
    func sample(_ phase: String) async throws {
        print("PHASE=\(phase) pid=\(getpid())")
        fflush(stdout)
        let ack = await withCheckedContinuation { continuation in
            DispatchQueue.global().async { continuation.resume(returning: readLine()) }
        }
        try requireAnnotation(ack == "sampled", "S6 sampling handshake \(phase)")
    }

    switch mode {
    case "record-stress", "record-only-stress":
        try await Task.sleep(for: .seconds(10))
        try await sample("BASELINE")
        let includeSettings = mode == "record-stress"
        let dir = FileManager.default.temporaryDirectory.appending(path: UUID().uuidString, directoryHint: .isDirectory)
        try FileManager.default.createDirectory(at: dir, withIntermediateDirectories: true)
        defer { try? FileManager.default.removeItem(at: dir) }
        for round in 1...20 {
            for fps in RecordConfig.videoRates {
                try await produceRecordMP4(in: dir, fps: fps)
            }
            for fps in RecordConfig.gifRates {
                try autoreleasepool { try produceRecordGIF(in: dir, fps: fps) }
            }
            RecordSessionController.releaseRecordingBuffers()
            if includeSettings {
                try autoreleasepool { try exerciseRecordSettings(allPages: args.contains("--measure-s8") || args.contains("--measure-s9")) }
                try await afterSettings?()
            }
            print("ROUND=\(round) mp4=15/30/60 audio=48k pause=PASS ripple=PASS gif=10/15 settings=\(includeSettings ? "PASS" : "SKIP")")
            fflush(stdout)
            if includeSettings && round == 1 { try await sample("ROUND1") }
        }
        try await sample("PEAK")
        let end = ContinuousClock.now
        try await Task.sleep(until: end + .seconds(6), clock: .continuous)
        try await sample("IDLE_6S")
        try await Task.sleep(until: end + .seconds(30), clock: .continuous)
        try await sample("IDLE_30S")
        print("S6_RECORD_STRESS_OK")
    case "latency":
        throw AnnotationFailure(check: "latency is dispatched through measureEditing")
    case "cpu":
        let savedHotkeysDisabled = host?.hotkeys.isTemporarilyDisabled ?? false
        host?.hotkeys.isTemporarilyDisabled = true
        defer { host?.hotkeys.isTemporarilyDisabled = savedHotkeysDisabled }
        try await checkS6DesktopRecording(AppConfig.defaultsSuite!)
        try await Task.sleep(for: .seconds(5))
        try await sample("CPU_START")
        try await Task.sleep(for: .seconds(10))
        try await sample("CPU_END")
    default:
        throw AnnotationFailure(check: "unknown S6 measurement \(mode)")
    }
}
#endif
