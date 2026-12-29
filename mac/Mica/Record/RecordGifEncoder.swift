import CoreMedia
import CoreVideo
import Foundation

final class RecordGifEncoder {
    private struct Palette {
        let colors: [UInt32]
        let lookup: [UInt32: UInt8]
        var bits: Int { max(1, Int.bitWidth - min(255, colors.count).leadingZeroBitCount) }
        var data: [UInt8] {
            var bytes = [UInt8](repeating: 0, count: (1 << bits) * 3)
            for (i, color) in colors.enumerated() {
                bytes[i * 3] = UInt8(color >> 16)
                bytes[i * 3 + 1] = UInt8(truncatingIfNeeded: color >> 8)
                bytes[i * 3 + 2] = UInt8(truncatingIfNeeded: color)
            }
            return bytes
        }
    }

    private struct Patch {
        let start: Int64
        let x, y, width, height: Int
        let local: Palette?
        let transparent: UInt8?
        let indices: [UInt8]
    }

    private let url: URL
    private let file: FileHandle
    private let width, height: Int
    private let fps: Int32
    private let queue = DispatchQueue(label: "RecordGifQueue", qos: .userInitiated)
    private let slots = DispatchSemaphore(value: 2)
    private var global: Palette?
    private var previous: OwnedImg?
    private var pending: Patch?
    private var failure: Error?
    private var lastTick: Int64 = -1
    private(set) var timeline = RecordTimeline()
    private(set) var dropped = 0

    init(url: URL, width: Int, height: Int, fps: Int) throws {
        self.url = url
        self.width = width
        self.height = height
        self.fps = Int32(fps)
        try Data().write(to: url, options: .withoutOverwriting)
        file = try FileHandle(forWritingTo: url)
    }

    func setPaused(_ value: Bool, at time: CMTime) {
        timeline.setPaused(value, at: time)
    }

    private func tick(at time: CMTime) -> Int64 {
        timeline.elapsed(at: time).convertScale(fps, method: .roundHalfAwayFromZero).value
    }

    private func centiseconds(_ tick: Int64) -> Int64 {
        (tick * 100 + Int64(fps / 2)) / Int64(fps)
    }

    @discardableResult
    func submit(_ buffer: CVPixelBuffer, at time: CMTime, ripples: RecordClickRipple = .init()) -> Bool {
        guard !timeline.paused, time.isNumeric, CVPixelBufferGetWidth(buffer) == width,
              CVPixelBufferGetHeight(buffer) == height else { return false }
        let tick = tick(at: time)
        guard tick > lastTick else { return false }
        guard slots.wait(timeout: .now()) == .success else {
            dropped += 1
            return false
        }
        guard let frame = MicaSurface.copyFromBGRA(pixelBuffer: buffer) else {
            slots.signal()
            return false
        }
        if !timeline.started { timeline.begin(at: time) }
        lastTick = tick
        queue.async { [self] in
            defer { slots.signal() }
            autoreleasepool {
                guard failure == nil else { return }
                if ripples.active { DrawQueue.sync { frame.withSurf { ripples.draw(on: &$0, at: time) } } }
                do {
                    try encode(frame, at: centiseconds(tick))
                } catch {
                    failure = error
                }
            }
        }
        return true
    }

    func cancel() {
        queue.sync {
            pending = nil
            previous = nil
            try? file.close()
            try? FileManager.default.removeItem(at: url)
        }
    }

    func close(at time: CMTime) throws -> RecordResult? {
        let end = centiseconds(max(lastTick + 1, tick(at: time)))
        return try queue.sync {
            var saved = false
            defer {
                pending = nil
                previous = nil
                if !saved {
                    try? file.close()
                    try? FileManager.default.removeItem(at: url)
                }
            }
            if let failure { throw failure }
            guard let pending else { return nil }
            try flush(pending, until: end)
            try file.write(contentsOf: [0x3b] as [UInt8])
            try file.close()
            saved = true
            return RecordResult(url: url, duration: Double(end) / 100,
                                bytes: try url.resourceValues(forKeys: [.fileSizeKey]).fileSize!)
        }
    }

    private func encode(_ frame: OwnedImg, at start: Int64) throws {
        dispatchPrecondition(condition: .onQueue(queue))
        let src = frame.raw.px!, old = previous?.raw.px
        var left = width, top = height, right = 0, bottom = 0
        if let old {
            for y in 0..<height {
                for x in 0..<width {
                    let i = y * width + x
                    if (src[i] ^ old[i]) & 0xffffff == 0 { continue }
                    left = min(x, left)
                    top = min(y, top)
                    right = max(x + 1, right)
                    bottom = y + 1
                }
            }
            guard right > left else { return }
        }
        if old == nil { (left, top, right, bottom) = (0, 0, width, height) }
        if let pending { try flush(pending, until: start) }
        let w = right - left, h = bottom - top
        var pixels = [UInt32](repeating: .max, count: w * h)
        var holes = false
        var colors = [UInt32]()
        var map = [UInt32: UInt8]()
        for y in 0..<h {
            for x in 0..<w {
                let i = (top + y) * width + left + x
                let rgb = src[i] & 0xffffff
                if let old, old[i] & 0xffffff == rgb {
                    holes = true
                    continue
                }
                pixels[y * w + x] = rgb
                if colors.count <= 256, map[rgb] == nil {
                    if colors.count < 256 { map[rgb] = UInt8(colors.count) }
                    colors.append(rgb)
                }
            }
        }
        let limit = holes ? 255 : 256
        let quantized = colors.count > limit
        let result = quantized ? Self.quantize(pixels, width: w, limit: limit)
            : (colors, pixels.map { $0 == .max ? 255 : map[$0]! })
        if quantized {
            map.removeAll()
            for (i, rgb) in result.0.enumerated() { map[rgb] = UInt8(i) }
        }
        var indices = result.1
        let local = try localTable(Palette(colors: result.0, lookup: map), holes: holes, indices: &indices)
        let transparent = holes ? UInt8((local ?? global!).colors.count) : nil
        if let transparent {
            for i in indices.indices where pixels[i] == .max { indices[i] = transparent }
        }
        pending = Patch(start: start, x: left, y: top, width: w, height: h, local: local,
                        transparent: transparent, indices: indices)
        previous = frame
    }

    private func localTable(_ table: Palette, holes: Bool, indices: inout [UInt8]) throws -> Palette? {
        guard let global else {
            self.global = table
            try header(table)
            return nil
        }
        guard !holes || global.colors.count < 256,
              table.colors.allSatisfy({ global.lookup[$0] != nil }) else { return table }
        let remap = table.colors.map { global.lookup[$0]! }
        for i in indices.indices where !holes || indices[i] != 255 {
            indices[i] = remap[Int(indices[i])]
        }
        return nil
    }

    private static func rgb(_ value: UInt32) -> SIMD3<Float> {
        SIMD3(Float(value >> 16), Float(value >> 8 & 255), Float(value & 255))
    }

    private struct Box {
        let bins: [SIMD4<Int>]
        let weight: Int
        let axis: Int
        let score: Int

        init(_ bins: [SIMD4<Int>]) {
            self.bins = bins
            var low = SIMD4<Int>(repeating: 255), high = SIMD4<Int>.zero
            var weight = 0
            for bin in bins {
                let color = bin / bin.w
                low = pointwiseMin(low, color)
                high = pointwiseMax(high, color)
                weight += bin.w
            }
            let spans = high &- low
            self.weight = weight
            axis = spans.x >= max(spans.y, spans.z) ? 0 : (spans.y >= spans.z ? 1 : 2)
            score = spans[axis] * weight
        }

        func split() -> (Self, Self) {
            let sorted = bins.sorted { $0[axis] / $0.w < $1[axis] / $1.w }
            var i = 0, total = 0
            while i < sorted.count - 1 && total * 2 < weight {
                total += sorted[i].w
                i += 1
            }
            return (Self(Array(sorted[..<i])), Self(Array(sorted[i...])))
        }

        var color: UInt32 {
            let mean = bins.reduce(.zero, &+) / weight
            return UInt32((mean.x << 16) | (mean.y << 8) | mean.z)
        }
    }

    private static func quantize(_ pixels: [UInt32], width: Int, limit: Int) -> ([UInt32], [UInt8]) {
        var bins = [SIMD4<Int>](repeating: .zero, count: 32768)
        for pixel in pixels where pixel != .max {
            let r = Int(pixel >> 16), g = Int(pixel >> 8 & 255), b = Int(pixel & 255)
            bins[(r >> 3) << 10 | (g >> 3) << 5 | (b >> 3)] &+= SIMD4(r, g, b, 1)
        }
        var boxes = [Box(bins.filter { $0.w > 0 })]
        while boxes.count < limit {
            let i = boxes.indices.max { boxes[$0].score < boxes[$1].score }!
            guard boxes[i].score > 0 else { break }
            let (a, b) = boxes[i].split()
            boxes[i] = a
            boxes.append(b)
        }
        let colors = boxes.map(\.color)
        let palette = colors.map(rgb)
        var cache = [Int](repeating: -1, count: 32768)
        var row = [SIMD3<Float>](repeating: .zero, count: width + 2)
        var next = row
        var indices = [UInt8](repeating: 255, count: pixels.count)
        for base in stride(from: 0, to: pixels.count, by: width) {
            for x in 0..<width {
                let pixel = pixels[base + x]
                if pixel == .max { continue }
                let color = pointwiseMin(pointwiseMax(rgb(pixel) + row[x + 1], .zero), SIMD3(repeating: 255))
                let key = (Int(color.x) >> 3) << 10 | (Int(color.y) >> 3) << 5 | (Int(color.z) >> 3)
                if cache[key] < 0 {
                    var best = Float.infinity
                    for i in palette.indices {
                        let diff = color - palette[i]
                        let distance = (diff * diff).sum()
                        if distance < best {
                            cache[key] = i
                            best = distance
                        }
                    }
                }
                let index = cache[key]
                indices[base + x] = UInt8(index)
                let error = (color - palette[index]) / 16
                row[x + 2] += error * 7
                next[x] += error * 3
                next[x + 1] += error * 5
                next[x + 2] += error
            }
            swap(&row, &next)
            for x in next.indices { next[x] = .zero }
        }
        return (colors, indices)
    }

    private func word(_ value: Int) -> [UInt8] {
        [UInt8(truncatingIfNeeded: value), UInt8(value >> 8)]
    }

    private func header(_ palette: Palette) throws {
        var data = Array("GIF89a".utf8) + word(width) + word(height)
        data += [0xf0 | UInt8(palette.bits - 1), 0, 0]
        data += palette.data
        data += [0x21, 0xff, 11] + Array("NETSCAPE2.0".utf8) + [3, 1, 0, 0, 0]
        try file.write(contentsOf: data)
    }

    private func flush(_ patch: Patch, until end: Int64) throws {
        var remaining = Int(end - patch.start)
        while remaining > 0 {
            let delay = remaining == 65536 ? 65534 : min(remaining, 65535)
            remaining -= delay
            var data: [UInt8] = [0x21, 0xf9, 4, patch.transparent == nil ? 4 : 5]
            data += word(delay) + [patch.transparent ?? 0, 0, 0x2c]
            data += word(patch.x) + word(patch.y) + word(patch.width) + word(patch.height)
            data.append(patch.local.map { 0x80 | UInt8($0.bits - 1) } ?? 0)
            if let local = patch.local { data += local.data }
            let bits = max(2, (patch.local ?? global!).bits)
            data.append(UInt8(bits))
            try file.write(contentsOf: data)
            try lzw(patch.indices, bits: bits)
        }
    }

    private func lzw(_ indices: [UInt8], bits: Int) throws {
        let clear = 1 << bits
        var size = bits + 1, next = clear + 2
        var dictionary = [Int: Int](minimumCapacity: 4096)
        var block: [UInt8] = [255]
        var pendingBits = 0, count = 0
        func emit(_ code: Int) throws {
            pendingBits |= code << count
            count += size
            while count >= 8 {
                block.append(UInt8(truncatingIfNeeded: pendingBits))
                pendingBits >>= 8
                count -= 8
                if block.count == 256 {
                    try file.write(contentsOf: block)
                    block.removeAll(keepingCapacity: true)
                    block.append(255)
                }
            }
            // The decoder adds a dictionary entry one code later than the encoder.
            if next == 1 << size, size < 12 { size += 1 }
        }
        try emit(clear)
        var prefix = Int(indices[0])
        for byte in indices.dropFirst() {
            let key = prefix << 8 | Int(byte)
            if let combined = dictionary[key] {
                prefix = combined
                continue
            }
            try emit(prefix)
            prefix = Int(byte)
            if next == 4096 {
                try emit(clear)
                dictionary.removeAll(keepingCapacity: true)
                next = clear + 2
                size = bits + 1
                continue
            }
            dictionary[key] = next
            next += 1
        }
        try emit(prefix)
        try emit(clear + 1)
        if count > 0 { block.append(UInt8(pendingBits)) }
        block[0] = UInt8(block.count - 1)
        if block.count > 1 { block.append(0) }
        try file.write(contentsOf: block)
    }
}
