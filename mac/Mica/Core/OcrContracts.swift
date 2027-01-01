import AppKit
import MicaCore
import MicaOCRProtocol

final class OwnedOcrOut {
    var raw = OcrOut()

    init() {}

    init(frame: Data, width: Int32, height: Int32) throws {
        let lines = try MicaOCRLine.decode(frame)
        if lines.isEmpty { return }
        let size = MemoryLayout<OcrLine>.stride
        guard let storage = mem_alloc(lines.count * size) else { throw CocoaError(.fileReadTooLarge) }
        raw.line = storage.bindMemory(to: OcrLine.self, capacity: lines.count)
        for source in lines {
            let points = source.corners.map { corner in
                POINT(x: Int32((min(1, max(0, corner.x)) * CGFloat(width)).rounded()),
                      y: Int32((min(1, max(0, 1 - corner.y)) * CGFloat(height)).rounded()))
            }
            let xs = points.map(\.x), ys = points.map(\.y)
            var line = OcrLine()
            let left = min(xs.min()!, width - 1), top = min(ys.min()!, height - 1)
            line.rc = RECT(left: left, top: top, right: max(left + 1, xs.max()!), bottom: max(top + 1, ys.max()!))
            let dx = Int64(xs[1] - xs[0]), dy = Int64(ys[1] - ys[0])
            let cross = dx * Int64(ys[3] - ys[0]) - dy * Int64(xs[3] - xs[0])
            line.quad = (points[0], points[1], points[2], points[3])
            line.direction = Int32(OCR_SLANTED)
            if cross == 0 || (dx > 0 && ys[3] > ys[0] && abs(dy) <= max(1, dx / 100)) {
                ocr_horizontal_quad(&line)
            }
            line.score = source.score
            line.len = Int32(source.units.count)
            guard ocr_take_text(&raw, &line, source.units, source.centers) else { throw CocoaError(.fileReadTooLarge) }
            raw.line[Int(raw.n)] = line
            raw.n += 1
        }
        guard ocr_arrange(&raw) else { throw CocoaError(.fileReadTooLarge) }
    }

    deinit { ocr_free(&raw) }
}

struct OcrTextOutput {
    let plain: String
    let tableTSV: String?
    let markdown: String?
}

protocol OcrServiceProviding {
    func recognize(_ image: OwnedImg, space: CGColorSpace, background: Bool) async throws -> (OwnedOcrOut, OcrTextOutput)
}

@MainActor protocol OcrPanelControlling: AnyObject {
    var hasFocus: Bool { get }
    var isVisible: Bool { get }
    func makeKey()
    var onFocusChange: ((Bool) -> Void)? { get set }
    var onClose: ((Bool) -> Void)? { get set }
    var onTranslate: ((OwnedImg, CGColorSpace, [TranslateOcrLine], CGRect) -> Void)? { get set }
    func show(_ image: OwnedImg?, space: CGColorSpace, beside frame: CGRect, pasteboard: NSPasteboard, direct: Bool)
    func suspend()
    func close()
}

protocol PinTextHandoff: AnyObject {
    var handle: OpaquePointer { get }
    var pixelSize: CGSize { get }
}

typealias CapturePinHandler = (OwnedImg, CGColorSpace, CGFloat, CGRect, PinTextHandoff?, [QrDecodedItem]?) -> Bool

struct QrDecodedItem {
    let kind: QrKind
    let isBarcode: Bool
    let payload: String
    let preview: String
    let openURL: URL?

    var copiedKey: String { isBarcode ? "PIN_COPIED" : "QR_COPIED" }

    @MainActor func copy(to pasteboard: NSPasteboard) -> String {
        pasteboard.clearContents()
        return pasteboard.setString(payload, forType: .string) ? copiedKey : "COPY_FAILED"
    }
}

typealias QrScan = @MainActor (OwnedImg) async -> [QrDecodedItem]
typealias QrCapsuleFactory = ([QrDecodedItem], NSPasteboard, CGFloat, @escaping (URL?) -> Void) -> NSView

struct PrivacyMask {
    let rect: RECT
    let block: Int32
}

typealias PrivacyDetection = (OwnedImg, CGColorSpace) async throws -> [PrivacyMask]

extension AnnotationSessionControlling {
    func applyPrivacy(_ masks: [PrivacyMask]?) -> String {
        guard let masks else { return "OCR_FAILED" }
        if masks.isEmpty { return "PRIVACY_NONE" }
        return addPrivacyMasks(masks) ? "PRIVACY_REVIEW" : "OCR_FAILED"
    }
}

@MainActor protocol MarkerTextSnapping: AnyObject {
    func locatePad(_ point: CGPoint, padX: Float, padY: Float, snap: Bool) -> PinPos?
    func rangeQuads(_ anchor: PinPos, _ focus: PinPos, padX: Float, padY: Float) -> [POINT]
}

@MainActor protocol LiveTextControlling: MarkerTextSnapping {
    var service: OcrServiceProviding { get }
    var text: PinTextHandoff? { get set }
    var hasSelection: Bool { get }
    func scan(after milliseconds: Int, source: @escaping () -> (OwnedImg, CGColorSpace)?, ready: @escaping () -> Void)
    func cancelScan()
    func hit(_ point: CGPoint) -> Bool
    func beginSelection(at point: CGPoint, word: Bool) -> Bool
    func extendSelection(to point: CGPoint)
    func selectAll()
    func clearSelection()
    func copySelection() -> String?
    func highlight(_ layer: CAShapeLayer?, frame: CGRect, scale: CGFloat) -> CAShapeLayer
}

extension LiveTextControlling {
    func copySelection(to board: NSPasteboard) -> String {
        guard let text = copySelection() else { return "COPY_FAILED" }
        board.clearContents()
        return board.setString(text, forType: .string) ? "PIN_TEXT_COPIED" : "COPY_FAILED"
    }
}
