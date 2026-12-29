import CoreGraphics
import Foundation
import MicaCore

final class OverlayPanelDetector: @unchecked Sendable {
    struct Panels {
        let boxes: [CGRect]
        let groupStart: Int
        let rowStart: Int
    }

    private let lock = UnsafeMutablePointer<pthread_rwlock_t>.allocate(capacity: 1)
    private var stopped = false
    private var pixels: OwnedImg?
    let frame: CGRect
    let scale: CGFloat

    init(frame: CGRect, scale: CGFloat) {
        self.frame = frame
        self.scale = scale
        pthread_rwlock_init(lock, nil)
    }

    deinit {
        pthread_rwlock_destroy(lock)
        lock.deallocate()
    }

    private func borrow() -> Bool {
        pthread_rwlock_rdlock(lock)
        if !stopped { return true }
        pthread_rwlock_unlock(lock)
        return false
    }

    private func giveBack() { pthread_rwlock_unlock(lock) }

    func stop() {
        pthread_rwlock_wrlock(lock)
        stopped = true
        pixels = nil
        pthread_rwlock_unlock(lock)
    }

    func detect(_ image: CGImage) -> Panels? {
        guard borrow() else { return nil }
        let copy = MicaSurface.copyToOwnedImg(image)?.img
        giveBack()
        guard let copy else { return nil }
        pthread_rwlock_wrlock(lock)
        if stopped {
            pthread_rwlock_unlock(lock)
            return nil
        }
        pixels = copy
        pthread_rwlock_unlock(lock)

        var tile = PanelTile()
        tile.bits = UnsafeRawPointer(copy.raw.px).assumingMemoryBound(to: UInt8.self)
        tile.pitch = copy.raw.w * 4
        tile.width = copy.raw.w
        tile.height = copy.raw.h
        tile.arg = Unmanaged.passUnretained(self).toOpaque()
        tile.borrow = { Unmanaged<OverlayPanelDetector>.fromOpaque($0!).takeUnretainedValue().borrow() }
        tile.give_back = { Unmanaged<OverlayPanelDetector>.fromOpaque($0!).takeUnretainedValue().giveBack() }
        withExtendedLifetime(copy) { panel_detect(&tile) }
        guard borrow() else { return nil }
        defer { giveBack() }
        let count = Int(tile.list.count)
        let boxes = withUnsafeBytes(of: &tile.list.boxes) { bytes in
            bytes.bindMemory(to: RECT.self).prefix(count).map { rect in
                CGRect(x: frame.minX + CGFloat(rect.left) / scale, y: frame.minY + CGFloat(rect.top) / scale,
                       width: CGFloat(rect.right - rect.left) / scale, height: CGFloat(rect.bottom - rect.top) / scale)
            }
        }
        return Panels(boxes: boxes, groupStart: Int(tile.list.group_start), rowStart: Int(tile.list.row_start))
    }

    func cuts(_ box: CGRect, covers: [CGRect]) -> Bool? {
        guard borrow() else { return nil }
        defer { giveBack() }
        guard let pixels else { return nil }
        func local(_ rect: CGRect) -> RECT {
            MicaSurface.pixelRect(rect.offsetBy(dx: -frame.minX, dy: -frame.minY), scale: scale)
        }
        let margin = -1 / scale
        let border = box.insetBy(dx: margin, dy: margin)
        let occluded = covers.map { $0.insetBy(dx: margin, dy: margin).intersection(border) }
            .filter { !$0.isEmpty }.prefix(32).map(local)
        let bits = UnsafeRawPointer(pixels.raw.px).assumingMemoryBound(to: UInt8.self)
        var source = PanelPixels(bits: bits, pitch: pixels.raw.w * 4, width: pixels.raw.w, height: pixels.raw.h)
        return panel_cuts(&source, local(box), occluded, Int32(occluded.count))
    }
}
