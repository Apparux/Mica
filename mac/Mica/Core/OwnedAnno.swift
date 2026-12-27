import MicaCore

final class OwnedAnno {
    var raw = OvAnno()
    var fontName = ""

    static let bold: Int32 = 1
    static let italic: Int32 = 2
    static let underline: Int32 = 4

    private let grow: (UnsafeMutableRawPointer?, Int) -> UnsafeMutableRawPointer?
    private let duplicate: (UnsafePointer<UInt16>?, Int32) -> UnsafeMutablePointer<UInt16>?

    init(grow: @escaping (UnsafeMutableRawPointer?, Int) -> UnsafeMutableRawPointer? = mem_grow,
         duplicate: @escaping (UnsafePointer<UInt16>?, Int32) -> UnsafeMutablePointer<UInt16>? = u16_dup) {
        self.grow = grow
        self.duplicate = duplicate
    }

    var text: String {
        String(decoding: UnsafeBufferPointer(start: raw.text, count: Int(raw.ntext)), as: UTF16.self)
    }

    func clearText() {
        mem_free(raw.text)
        raw.text = nil
        raw.ntext = 0
    }

    func setText(_ value: String) -> Bool {
        if value.isEmpty {
            clearText()
            return true
        }
        let units = Array(value.utf16)
        guard let count = Int32(exactly: units.count),
              let copy = units.withUnsafeBufferPointer({ duplicate($0.baseAddress, count) }) else { return false }
        mem_free(raw.text)
        raw.text = copy
        raw.ntext = count
        return true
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

    private func ensurePointCapacity(_ count: Int32) -> Bool {
        if count <= raw.cap { return true }
        let capacity = raw.tool == T_ARROW ? count : max(count, 16, raw.cap * 2)
        let bytes = Int(capacity) * MemoryLayout<POINT>.stride
        guard let storage = grow(raw.pt, bytes) else { return false }
        raw.pt = storage.bindMemory(to: POINT.self, capacity: Int(capacity))
        raw.cap = capacity
        return true
    }

    func appendPoint(_ point: POINT) -> Bool {
        guard ensurePointCapacity(raw.npt + 1) else { return false }
        raw.pt[Int(raw.npt)] = point
        raw.npt += 1
        return true
    }

    func setPoints(_ points: [POINT]) -> Bool {
        guard let count = Int32(exactly: points.count), ensurePointCapacity(count) else { return false }
        if count > 0 { raw.pt.update(from: points, count: points.count) }
        raw.npt = count
        return true
    }

    func clone() -> OwnedAnno? {
        let copy = OwnedAnno(grow: grow, duplicate: duplicate)
        copy.raw.tool = raw.tool
        guard copy.ensurePointCapacity(raw.npt) else { return nil }
        var snapshot = raw
        snapshot.pt = copy.raw.pt
        snapshot.cap = copy.raw.cap
        if raw.npt > 0 { snapshot.pt.update(from: raw.pt, count: Int(raw.npt)) }
        if let text = raw.text {
            guard let buffer = duplicate(text, raw.ntext) else { return nil }
            snapshot.text = buffer
        }
        copy.raw = snapshot
        copy.fontName = fontName
        return copy
    }
}
