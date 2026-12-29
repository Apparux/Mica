import Foundation
import MicaCore
import ScreenCaptureKit

enum ScrollQueue {
    static let shared = DispatchQueue(label: "io.github.dark-hxx.Mica.scroll", qos: .userInitiated)
}

struct ScrollPreview {
    let image: CGImage
    let card: CGRect
    let mark: CGRect
    let faded: Bool
}

struct ScrollUpdate {
    let preview: ScrollPreview?
    let ready: Bool
    let locked: Bool
    let across: Bool
    let automatic: Bool
    let lost: Bool
    let message: String
    let width: Int
    let height: Int
}

// The stream, fallback timer and synchronous export operations share the stitcher's single queue.
final class ScrollStitchEngine: NSObject, SCStreamOutput, SCStreamDelegate, @unchecked Sendable {
    let request: ScrollCaptureRequest
    private let work: RECT
    private let bar: RECT
    private let monitor: RECT
    private let windows: () -> [WindowCandidate]
    private var layout = ScrollViewLayout()
    private var timer: DispatchSourceTimer?
    private var pending: DispatchWorkItem?
    private var lastPreview: DispatchTime?
    private var driver: ScrollAutoDriver
    private(set) var locked = false
    private(set) var suspended = false
    private(set) var source = RECT()
    var onUpdate: (@MainActor (ScrollUpdate) -> Void)?
    var onError: (@MainActor (Error) -> Void)?

    init(request: ScrollCaptureRequest, work: CGRect, bar: CGRect,
         windows: @escaping () -> [WindowCandidate]) {
        self.request = request
        self.windows = windows
        func pixels(_ rect: CGRect) -> RECT {
            let display = request.display
            return MicaSurface.pixelRect(rect.offsetBy(dx: -display.minX, dy: -display.minY), scale: request.scale)
        }
        monitor = pixels(request.display)
        self.work = pixels(work)
        self.bar = pixels(bar)
        driver = ScrollAutoDriver(region: request.selection)
        driver.hand = request.hand
    }

    func open(sideways: Bool = false) throws {
        dispatchPrecondition(condition: .onQueue(ScrollQueue.shared))
        let region = request.pixels
        scroll_state.rc = region
        scroll_state.s = Float(request.scale)
        guard scroll_stitch_start(region.right - region.left, region.bottom - region.top) else {
            release()
            throw CocoaError(.fileReadTooLarge)
        }
        let area = rect_isect(scroll_track_area(), monitor)
        let clipped = request.window.map { window -> RECT in
            let local = window.quartzBounds.offsetBy(dx: -request.display.minX, dy: -request.display.minY)
            let limit = MicaSurface.pixelRect(local, scale: request.scale)
            return rect_union(region, rect_isect(area, limit))
        }
        scroll_track_open(clipped ?? area)
        if sideways && !scroll_stitch_across() {
            release()
            throw CocoaError(.fileReadTooLarge)
        }
        _ = scroll_frame(&source)
        layoutPreview()
    }

    private func layoutPreview() {
        mem_free(scroll_state.thumb)
        scroll_state.thumb = nil
        scroll_state.tw = 0
        scroll_state.trows = 0
        scroll_state.tcap = 0
        let scale = scroll_state.s
        let arrange = scroll_state.across ? scroll_view_layout_across : scroll_view_layout
        guard arrange(scroll_state.rc, monitor, work, bar, scroll_px_s(2, scale), scale, &layout) else { return }
        let width = Int(layout.tw)
        let rows = Int(scroll_state.max_rows) * width / Int(scroll_state.w) + 1
        guard let pixels = mem_alloc(width * rows * 4) else { return }
        scroll_state.thumb = pixels.bindMemory(to: UInt32.self, capacity: width * rows)
        scroll_state.tw = layout.tw
        scroll_state.tcap = Int32(rows)
    }

    func configuration() -> SCStreamConfiguration {
        let config = SCStreamConfiguration()
        config.sourceRect = request.quartz(source).offsetBy(dx: -request.display.minX, dy: -request.display.minY)
        config.width = Int(source.right - source.left)
        config.height = Int(source.bottom - source.top)
        config.pixelFormat = kCVPixelFormatType_32BGRA
        if let name = request.colorSpace.name { config.colorSpaceName = name }
        config.showsCursor = false
        config.queueDepth = 3
        config.minimumFrameInterval = CMTime(value: 1, timescale: 60)
        return config
    }

    func stream(_ stream: SCStream, didStopWithError error: Error) {
        DispatchQueue.main.async { [weak self] in self?.onError?(error) }
    }

    func stream(_ stream: SCStream, didOutputSampleBuffer sampleBuffer: CMSampleBuffer, of type: SCStreamOutputType) {
        guard !suspended, type == .screen, sampleBuffer.isValid,
              let info = CMSampleBufferGetSampleAttachmentsArray(sampleBuffer, createIfNecessary: false)
                as? [[SCStreamFrameInfo: Any]],
              info.first?[.status] as? Int == SCFrameStatus.complete.rawValue,
              let buffer = sampleBuffer.imageBuffer,
              CVPixelBufferGetPixelFormatType(buffer) == kCVPixelFormatType_32BGRA,
              CVPixelBufferLockBaseAddress(buffer, .readOnly) == kCVReturnSuccess else { return }
        defer { CVPixelBufferUnlockBaseAddress(buffer, .readOnly) }
        guard let data = CVPixelBufferGetBaseAddress(buffer) else { return }
        _ = ingest(data, width: CVPixelBufferGetWidth(buffer), height: CVPixelBufferGetHeight(buffer),
                   pitch: CVPixelBufferGetBytesPerRow(buffer))
    }

    @discardableResult
    func ingest(_ data: UnsafeRawPointer, width: Int, height: Int, pitch: Int) -> Bool {
        dispatchPrecondition(condition: .onQueue(ScrollQueue.shared))
        var at = RECT()
        let frame = scroll_frame(&at)!.pointee
        guard frame.w == width, frame.h == height, pitch >= width * 4 else { return false }
        for y in 0..<height { memcpy(frame.px + y * width, data + y * pitch, width * 4) }
        scroll_frame_done()
        let across = scroll_state.across
        let changed = scroll_stitch_frame()
        if changed {
            if across != scroll_state.across { layoutPreview() }
            scroll_thumb_update()
            if scroll_state.rows > scroll_state.h {
                locked = true
                if !driver.run.on, let point = CGEvent(source: nil)?.location { driver.manual(at: point) }
            }
        }
        if driver.run.on { tick(changed: changed) }
        if changed { publish() }
        return changed
    }

    func preview() -> ScrollPreview? {
        let state = scroll_state
        guard state.rows > state.h, let thumb = state.thumb, state.trows > 0 else { return nil }
        let pad = scroll_view_pad(state.s)
        var card = layout.rc
        let extent = state.across ? card.right - card.left : card.bottom - card.top
        let shown = min(state.trows, extent - 2 * pad)
        let from = state.trows - shown
        let w = Int(state.across ? shown : state.tw), h = Int(state.across ? state.tw : shown)
        guard let image = MmapImageBuffer(width: w, height: h) else { return nil }
        let first = thumb + Int(from * state.tw)
        if state.across {
            card.left = card.right - shown - 2 * pad
            for x in 0..<w {
                for y in 0..<h { image.pixels[y * w + x] = first[x * h + y] }
            }
        }
        if !state.across {
            card.top = card.bottom - shown - 2 * pad
            memcpy(image.pixels, first, w * h * 4)
        }
        let m0 = max(0, state.pos * state.tw / state.w - from)
        let m1 = min(shown, (state.pos + state.h) * state.tw / state.w - from)
        let start = CGFloat(m0 + pad) / request.scale
        let length = CGFloat(max(0, m1 - m0)) / request.scale
        let mark = state.across ? CGRect(x: start, y: CGFloat(h) / request.scale + 8, width: length, height: 2) :
            CGRect(x: 2, y: start, width: 2, height: length)
        guard let cg = image.image(space: request.colorSpace) else { return nil }
        return ScrollPreview(image: cg, card: request.quartz(card), mark: mark, faded: from > 0)
    }

    private func publish() {
        guard onUpdate != nil, pending == nil, !suspended else { return }
        if let lastPreview, lastPreview + .milliseconds(48) > .now() {
            let work = DispatchWorkItem { [weak self] in
                self?.pending = nil
                self?.publish()
            }
            pending = work
            ScrollQueue.shared.asyncAfter(deadline: lastPreview + .milliseconds(48), execute: work)
            return
        }
        lastPreview = .now()
        let state = scroll_state
        let lost = state.lost && !driver.run.on
        let hint = lost ? (state.across ? "LONG_LOST_ACROSS" : "LONG_LOST") : "LONG_HINT"
        let manual = state.rows >= state.max_rows ? "LONG_FULL" : hint
        let message = driver.warning ?? (lost ? hint : driver.status ?? manual)
        let update = ScrollUpdate(preview: preview(), ready: !state.first, locked: locked,
                                  across: state.across || driver.run.on && driver.run.across, automatic: driver.run.on,
                                  lost: lost, message: message, width: Int(state.across ? state.rows : state.w),
                                  height: Int(state.across ? state.w : state.rows))
        DispatchQueue.main.async { [weak self] in self?.onUpdate?(update) }
    }

    @discardableResult
    func autoScroll(authorized: Bool, sideways: Bool) -> ScrollAutoDriver.Start {
        let result = driver.start(authorized: authorized, sideways: sideways, windows: windows())
        if result == .started {
            let clock = DispatchSource.makeTimerSource(queue: ScrollQueue.shared)
            clock.schedule(deadline: .now(), repeating: 1.0 / 30)
            clock.setEventHandler { [weak self] in self?.tick(changed: false) }
            timer = clock
            clock.resume()
        }
        publish()
        return result
    }

    private func tick(changed: Bool) {
        guard !suspended, driver.run.on else { return }
        let before = driver.status
        driver.step(now: UInt32(truncatingIfNeeded: UInt64(now_ms())), changed: changed,
                    input: { .current(windows()) }, send: { $0.post(tap: .cghidEventTap) })
        if !driver.run.on { cancelTimer() }
        if before != driver.status { publish() }
    }

    private func cancelTimer() {
        timer?.cancel()
        timer = nil
    }

    @discardableResult
    func pauseAuto() -> Bool {
        guard driver.run.on else { return false }
        driver.pause()
        cancelTimer()
        publish()
        return true
    }

    func suspend(_ value: Bool) {
        suspended = value
        if !value { publish() }
    }

    func picture(detach: Bool) -> MmapImageBuffer? {
        dispatchPrecondition(condition: .onQueue(ScrollQueue.shared))
        guard !scroll_state.first else { return nil }
        let rows = scroll_state.rows
        scroll_stitch_finish()
        defer {
            scroll_state.rows = rows
            scroll_state.trows = min(scroll_state.trows, rows * scroll_state.tw / scroll_state.w)
        }
        var w: Int32 = 0, h: Int32 = 0
        guard let pixels = scroll_picture(&w, &h) else { return nil }
        let width = Int(w), height = Int(h)
        if scroll_state.across {
            return MmapImageBuffer(taking: pixels, width: width, height: height, reservedBytes: width * height * 4)
        }
        if detach {
            scroll_state.canvas = nil
            return MmapImageBuffer(taking: pixels, width: width, height: height, reservedBytes: Int(scroll_state.max_cells) * 4)
        }
        guard let copy = MmapImageBuffer(width: width, height: height) else { return nil }
        memcpy(copy.pixels, pixels, width * height * 4)
        return copy
    }

    func release() {
        dispatchPrecondition(condition: .onQueue(ScrollQueue.shared))
        suspended = true
        cancelTimer()
        pending?.cancel()
        pending = nil
        mem_free(scroll_state.thumb)
        scroll_state.thumb = nil
        scroll_stitch_free()
        scroll_state = ScrollState()
        DrawQueue.sync { DrawQueue.releaseScratch() }
        MemoryReclaim.flushDeferred()
    }
}
