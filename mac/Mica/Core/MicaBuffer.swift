import MicaCore

final class MicaBuffer<Element: BitwiseCopyable> {
    let baseAddress: UnsafeMutablePointer<Element>
    private let count: Int

    init?(count: Int) {
        let (bytes, overflow) = count.multipliedReportingOverflow(by: MemoryLayout<Element>.stride)
        guard count > 0, !overflow, let ptr = mem_alloc(bytes) else { return nil }
        self.count = count
        baseAddress = ptr.bindMemory(to: Element.self, capacity: count)
    }

    subscript(index: Int) -> Element {
        get {
            precondition(0..<count ~= index)
            return baseAddress[index]
        }
        set {
            precondition(0..<count ~= index)
            baseAddress[index] = newValue
        }
    }

    deinit { mem_free(baseAddress) }
}
