import MicaCore

final class OwnedAnno {
    var raw = OvAnno()

    deinit {
        mem_free(raw.pt)
        mem_free(raw.text)
    }

    func ensurePointCapacity(_ count: Int32) {
        guard count > raw.cap else { return }
        let capacity = max(count, 16, raw.cap * 2)
        let bytes = Int(capacity) * MemoryLayout<POINT>.stride
        let storage = mem_grow(raw.pt, bytes)!
        raw.pt = storage.bindMemory(to: POINT.self, capacity: Int(capacity))
        raw.cap = capacity
    }

    func appendPoint(_ point: POINT) {
        ensurePointCapacity(raw.npt + 1)
        raw.pt[Int(raw.npt)] = point
        raw.npt += 1
    }

    func setPoints(_ points: [POINT]) {
        raw.npt = 0
        ensurePointCapacity(Int32(points.count))
        for point in points { appendPoint(point) }
    }

    func clone() -> OwnedAnno {
        let copy = OwnedAnno()
        copy.raw = raw
        copy.raw.pt = nil
        copy.raw.cap = 0
        copy.raw.text = raw.text.flatMap { u16_dup($0, raw.ntext) }
        if raw.npt > 0 {
            copy.ensurePointCapacity(raw.npt)
            copy.raw.pt.update(from: raw.pt, count: Int(raw.npt))
        }
        return copy
    }
}
