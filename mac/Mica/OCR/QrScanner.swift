import Foundation
import MicaCore

final class QrScanner: @unchecked Sendable {
    private let cancelPtr = UnsafeMutablePointer<Int32>.allocate(capacity: 1)

    init() { cancelPtr.initialize(to: 0) }
    deinit { cancelPtr.deallocate() }

    func cancel() {
        _ = OSAtomicCompareAndSwap32Barrier(0, 1, cancelPtr)
    }

    @MainActor static func scan(_ image: OwnedImg) async -> [QrDecodedItem] {
        var snap = QrGraySnap()
        let source = image.raw
        guard withExtendedLifetime(image, {
            qr_gray_snap_bgra(source.px, source.w, source.w, source.h, &snap)
        }) else { return [] }
        let scanner = QrScanner()
        return await withTaskCancellationHandler {
            await scanner.decode(snap)
        } onCancel: {
            scanner.cancel()
        }
    }

    func decode(_ snapshot: QrGraySnap) async -> [QrDecodedItem] {
        var snap = snapshot
        var result = QrResult()
        defer {
            qr_gray_snap_free(&snap)
            qr_result_free(&result)
        }
        guard qr_scan_gray(&snap, cancelPtr, Int32(QR_MAX_ITEMS), &result) else { return [] }
        return UnsafeBufferPointer(start: result.items, count: Int(result.count)).map { item in
            let payload = String(decoding: UnsafeBufferPointer(start: item.payload, count: Int(item.payload_len)),
                                 as: UTF16.self)
            let preview = withUnsafeBytes(of: item.preview) {
                String(decoding: $0.bindMemory(to: UInt16.self).prefix { $0 != 0 }, as: UTF16.self)
            }
            var buffer = [UInt16](repeating: 0, count: Int(item.payload_len) + 9)
            let valid = qr_format_open_url(item.payload, &buffer, Int32(buffer.count))
            let url = valid ? URL(string: String(decodingCString: buffer, as: UTF16.self)) : nil
            return QrDecodedItem(kind: item.kind, isBarcode: item.is_barcode, payload: payload,
                                 preview: preview, openURL: url)
        }
    }
}
