import AppKit
import MicaCore

final class OwnedPinText: PinTextHandoff {
    let handle: OpaquePointer
    let pixelSize: CGSize
    let wireSize: Int

    init?(_ out: OwnedOcrOut, pixelSize: CGSize) {
        var size = 0
        guard let wire = pin_text_pack(1, &out.raw, &size) else { return nil }
        let result = pin_text_from_wire(wire, size)
        mem_free(wire)
        guard let result else { return nil }
        wireSize = size
        handle = result
        self.pixelSize = pixelSize
    }

    deinit { pin_text_free(handle) }
}

typealias TextQuad = (POINT, POINT, POINT, POINT)

@MainActor final class LiveTextSession: LiveTextControlling {
    let service: OcrServiceProviding
    var text: PinTextHandoff?
    private var timer: DispatchWorkItem?
    private var request: Task<Void, Never>?
    private var focus: PinPos?
    var hasSelection: Bool { pin_text_has_sel(text?.handle) }

    init(service: OcrServiceProviding = OcrXpcClient.shared) {
        self.service = service
    }

    nonisolated private static func recognize(_ image: OwnedImg, space: CGColorSpace,
                                             service: OcrServiceProviding) async throws -> OwnedPinText? {
        let (out, _) = try await service.recognize(image, space: space, background: true)
        try Task.checkCancellation()
        return OwnedPinText(out, pixelSize: CGSize(width: Int(image.raw.w), height: Int(image.raw.h)))
    }

    func scan(after milliseconds: Int, source: @escaping () -> (OwnedImg, CGColorSpace)?, ready: @escaping () -> Void) {
        guard text == nil, timer == nil, request == nil else { return }
        let work = DispatchWorkItem { [weak self] in
            guard let self else { return }
            self.timer = nil
            guard let (image, space) = source() else { return }
            self.request = Task(priority: .utility) { [weak self, service = self.service] in
                let result = try? await Self.recognize(image, space: space, service: service)
                guard !Task.isCancelled, let self else { return }
                self.request = nil
                self.text = result
                ready()
            }
        }
        timer = work
        DispatchQueue.main.asyncAfter(deadline: .now() + .milliseconds(milliseconds), execute: work)
    }

    func cancelScan() {
        timer?.cancel()
        timer = nil
        request?.cancel()
        request = nil
    }

    func hit(_ point: CGPoint) -> Bool {
        guard let text else { return false }
        return pin_text_hit(text.handle, Float(point.x), Float(point.y))
    }

    private func locate(_ point: CGPoint, snap: Bool) -> PinPos? {
        guard let text else { return nil }
        var pos = PinPos()
        return pin_text_locate(text.handle, Float(point.x), Float(point.y), snap, &pos) ? pos : nil
    }

    func locatePad(_ point: CGPoint, padX: Float, padY: Float, snap: Bool) -> PinPos? {
        guard let text else { return nil }
        var pos = PinPos()
        return pin_text_locate_pad(text.handle, Float(point.x), Float(point.y), padX, padY, snap, &pos) ? pos : nil
    }

    private func wordRange(_ point: CGPoint) -> (PinPos, PinPos)? {
        guard let text else { return nil }
        var start = PinPos(), end = PinPos()
        guard pin_text_word_range(text.handle, Float(point.x), Float(point.y), &start, &end) else { return nil }
        return (start, end)
    }

    func beginSelection(at point: CGPoint, word: Bool) -> Bool {
        if word {
            guard let (start, end) = wordRange(point) else { return false }
            select(start, end)
            return true
        }
        guard let pos = locate(point, snap: false) else { return false }
        select(pos, pos)
        return true
    }

    private func select(_ anchor: PinPos, _ end: PinPos) {
        focus = end
        pin_text_select(text!.handle, anchor, end)
    }

    func extendSelection(to point: CGPoint) {
        guard let next = locate(point, snap: true), next.line != focus?.line || next.ch != focus?.ch else { return }
        focus = next
        pin_text_extend(text!.handle, next)
    }

    func selectAll() {
        if let text { pin_text_select_all(text.handle) }
    }

    func clearSelection() {
        focus = nil
        if let text { pin_text_clear_sel(text.handle) }
    }

    func copySelection() -> String? {
        var str = Str()
        defer { str_free(&str) }
        guard pin_text_copy_sel(text?.handle, &str) else { return nil }
        return String(decoding: UnsafeBufferPointer(start: str.p, count: Int(str.n)), as: UTF16.self)
    }

    private func selectionQuads() -> UnsafeBufferPointer<TextQuad> {
        var quads: UnsafePointer<TextQuad>?
        let count = pin_text_sel_quads(text!.handle, &quads)
        return UnsafeBufferPointer(start: quads, count: Int(count))
    }

    func highlight(_ layer: CAShapeLayer?, frame: CGRect, scale: CGFloat) -> CAShapeLayer {
        let highlight = layer as? LiveTextHighlightLayer ?? LiveTextHighlightLayer()
        highlight.project(selectionQuads(), pixels: text!.pixelSize, frame: frame, scale: scale)
        return highlight
    }

    func rangeQuads(_ anchor: PinPos, _ focus: PinPos, padX: Float, padY: Float) -> [POINT] {
        let span = min(PIN_OCR_MAX_LINES, abs(focus.line - anchor.line) + 1)
        return [POINT](unsafeUninitializedCapacity: Int(span) * 4) { points, count in
            count = points.baseAddress!.withMemoryRebound(to: TextQuad.self, capacity: Int(span)) {
                Int(pin_text_range_quads(text!.handle, anchor, focus, $0, span, padX, padY)) * 4
            }
        }
    }
}
