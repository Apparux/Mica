import CoreGraphics
import Foundation
import MicaCore

enum PrivacyRedactor {
    static func detect(_ image: OwnedImg, space: CGColorSpace) async throws -> [PrivacyMask] {
        let wholeLine = await OcrConfig.shared.privacyWholeLine
        let (ocr, _) = try await OcrXpcClient.shared.recognize(image, space: space)
        try Task.checkCancellation()
        return try detect(image, ocr: ocr, wholeLine: wholeLine)
    }

    static func detect(_ image: OwnedImg, ocr: OwnedOcrOut, wholeLine: Bool) throws -> [PrivacyMask] {
        let masks = UnsafeMutablePointer<PrivacyMasks>.allocate(capacity: 1)
        defer { masks.deallocate() }
        var source = image.raw
        let count = withExtendedLifetime(image) {
            privacy_detect(&source, &ocr.raw, wholeLine, masks)
        }
        guard count >= 0 else { throw CocoaError(.fileReadTooLarge) }
        return withUnsafeBytes(of: &masks.pointee.rect) { bytes in
            bytes.bindMemory(to: RECT.self).prefix(Int(count)).map {
                PrivacyMask(rect: $0, block: privacy_block($0))
            }
        }
    }
}
