import MicaCore

final class OwnedAnno {
    var raw = OvAnno()
    var fontName = ""

    static let bold: Int32 = 1
    static let italic: Int32 = 2
    static let underline: Int32 = 4

    var text: String {
        get { String(decoding: UnsafeBufferPointer(start: raw.text, count: Int(raw.ntext)), as: UTF16.self) }
        set {
            let units = Array(newValue.utf16)
            let length = Int32(units.count)
            let copy = units.isEmpty ? nil : u16_dup(units, length)!
            mem_free(raw.text)
            raw.text = copy
            raw.ntext = length
        }
    }

    var textStyle: Int32 {
        get { raw.tool == T_NUMBER ? (raw.radius >> 1) & 7 : raw.style & 7 }
        set {
            if raw.tool == T_NUMBER {
                raw.radius = (raw.radius & ~0x0e) | (newValue << 1)
                return
            }
            raw.style = (raw.style & ~7) | newValue
        }
    }

    var number: Int32 {
        get { raw.num & 0xffff }
        set { raw.num = (raw.num & ~0xffff) | newValue }
    }

    var numberStyle: Int32 {
        if raw.npt == 1 { return NUM_STYLE_PLAIN }
        return raw.radius & 1 == 0 ? NUM_STYLE_OUTLINE : NUM_STYLE_CARD
    }

    var numberTextColor: UInt32? {
        get { raw.radius & 0x10 == 0 ? nil : UInt32(bitPattern: raw.radius) >> 8 }
        set {
            let bits = newValue.map { ($0 << 8) | 0x10 } ?? 0
            raw.radius = (raw.radius & 0x0f) | Int32(bitPattern: bits)
        }
    }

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
        copy.fontName = fontName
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
