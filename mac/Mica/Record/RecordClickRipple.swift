import CoreMedia
import CoreVideo
import MicaCore

struct RecordClickRipple {
    private struct Click {
        let x, y, scale: Float
        let color: UInt32
        let time: CMTime
    }
    private var clicks: [Click] = []
    var active: Bool { !clicks.isEmpty }

    mutating func add(at point: CGPoint, scale: CGFloat, right: Bool, time: CMTime) {
        if clicks.count == 8 { clicks.removeFirst() }
        clicks.append(Click(x: Float(point.x * scale), y: Float(point.y * scale), scale: Float(scale),
                            color: right ? 0xff8c24 : 0x1a8cff, time: time))
    }

    mutating func expire(at time: CMTime) {
        clicks.removeAll { (time - $0.time).seconds >= 0.36 }
    }

    func draw(on surf: inout Surf, at time: CMTime) {
        DrawQueue.assertIsolated()
        for click in clicks {
            let t = Float((time - click.time).seconds / 0.36)
            guard t >= 0, t < 1 else { continue }
            let radius = (6 + 22 * (1 - (1 - t) * (1 - t))) * click.scale
            let alpha = Int32(225 * (1 - t))
            d_disc(&surf, click.x, click.y, radius, click.color, alpha / 4)
            d_ellipse(&surf, click.x, click.y, radius, radius, 2.2 * click.scale, click.color, alpha)
        }
    }

    func copy(_ source: CVPixelBuffer, pool: CVPixelBufferPool, at time: CMTime) throws -> CVPixelBuffer {
        var buffer: CVPixelBuffer?
        guard CVPixelBufferPoolCreatePixelBuffer(nil, pool, &buffer) == kCVReturnSuccess, let buffer,
              CVPixelBufferLockBaseAddress(source, .readOnly) == kCVReturnSuccess else {
            throw CocoaError(.fileWriteUnknown)
        }
        defer { CVPixelBufferUnlockBaseAddress(source, .readOnly) }
        guard CVPixelBufferLockBaseAddress(buffer, []) == kCVReturnSuccess else { throw CocoaError(.fileWriteUnknown) }
        defer { CVPixelBufferUnlockBaseAddress(buffer, []) }
        let width = CVPixelBufferGetWidth(source), height = CVPixelBufferGetHeight(source)
        let pitch = CVPixelBufferGetBytesPerRow(source), stride = CVPixelBufferGetBytesPerRow(buffer)
        guard pitch >= width * 4, stride >= width * 4, CVPixelBufferGetHeight(buffer) >= height,
              let src = CVPixelBufferGetBaseAddress(source), let dst = CVPixelBufferGetBaseAddress(buffer)
        else { throw CocoaError(.fileWriteUnknown) }
        for y in 0..<height { memcpy(dst + y * stride, src + y * pitch, width * 4) }
        if active {
            DrawQueue.sync {
                var surf = Surf(px: dst.assumingMemoryBound(to: UInt32.self), stride: Int32(stride / 4),
                                ox: 0, oy: 0, clip: RECT(left: 0, top: 0, right: Int32(width), bottom: Int32(height)))
                draw(on: &surf, at: time)
            }
        }
        return buffer
    }
}
