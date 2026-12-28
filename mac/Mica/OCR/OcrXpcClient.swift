import CoreGraphics
import Foundation
import IOSurface
import MicaCore
import MicaOCRProtocol

actor OcrXpcClient: OcrServiceProviding {
    static let shared = OcrXpcClient()
    private let idleTimeoutMs: Int
    private var generation = 0
    private var connection: NSXPCConnection?
    private var idleTask: Task<Void, Never>?
    private var pending = [UInt64: CheckedContinuation<Data, Error>]()
    var hasPendingRequest: Bool { !pending.isEmpty }

    init(idleTimeoutMs: Int = MicaOCRInterface.idleTimeoutMs) {
        self.idleTimeoutMs = idleTimeoutMs
    }

    private func connect() -> NSXPCConnection {
        idleTask?.cancel()
        if let connection { return connection }
        let link = NSXPCConnection(serviceName: MicaOCRInterface.name)
        link.remoteObjectInterface = MicaOCRInterface.make()
        generation += 1
        let disconnected: @Sendable () -> Void = { [weak self, generation] in
            Task { await self?.disconnect(generation) }
        }
        link.interruptionHandler = disconnected
        link.invalidationHandler = disconnected
        connection = link
        link.resume()
        return link
    }

    private func disconnect(_ id: Int) {
        guard generation == id, let link = connection else { return }
        idleTask?.cancel()
        idleTask = nil
        connection = nil
        link.invalidate()
        for continuation in pending.values { continuation.resume(throwing: CocoaError(.xpcConnectionInterrupted)) }
        pending.removeAll()
    }

    private func releaseIfIdle() {
        guard pending.isEmpty, connection != nil else { return }
        idleTask?.cancel()
        idleTask = Task {
            try? await Task.sleep(for: .milliseconds(idleTimeoutMs + 500))
            guard !Task.isCancelled else { return }
            disconnect(generation)
        }
    }

    func ping() async throws -> Int32 {
        let link = connect()
        defer { releaseIfIdle() }
        return try await withCheckedThrowingContinuation { continuation in
            let proxy = link.remoteObjectProxyWithErrorHandler { continuation.resume(throwing: $0) }
            (proxy as! MicaOCRServiceProtocol).ping { continuation.resume(returning: $0) }
        }
    }

    private func cancel(_ id: UInt64, error: Error) {
        guard let continuation = pending.removeValue(forKey: id) else { return }
        (connection?.remoteObjectProxy as? MicaOCRServiceProtocol)?.cancel(requestID: id)
        continuation.resume(throwing: error)
        releaseIfIdle()
    }

    private func finish(_ id: UInt64, result: Result<Data, Error>) {
        guard let continuation = pending.removeValue(forKey: id) else { return }
        continuation.resume(with: result)
        releaseIfIdle()
    }

    private func send(_ surface: IOSurface, deadline: ContinuousClock.Instant) async throws -> Data {
        let id = UInt64.random(in: 1...UInt64.max)
        let timeout = Task {
            try await Task.sleep(until: deadline, clock: .continuous)
            cancel(id, error: URLError(.timedOut))
        }
        defer { timeout.cancel() }
        return try await withTaskCancellationHandler {
            try Task.checkCancellation()
            return try await withCheckedThrowingContinuation { continuation in
                pending[id] = continuation
                let proxy = connect().remoteObjectProxyWithErrorHandler { error in
                    Task { self.finish(id, result: .failure(error)) }
                } as! MicaOCRServiceProtocol
                proxy.recognize(requestID: id, surface: surface, width: IOSurfaceGetWidth(surface),
                                height: IOSurfaceGetHeight(surface), languages: MicaOCRInterface.languages,
                                idleTimeoutMs: idleTimeoutMs) { data, reason in
                    let error = CocoaError(.coderReadCorrupt, userInfo: [NSLocalizedDescriptionKey: reason ?? "OCR"])
                    Task { self.finish(id, result: data.map(Result.success) ?? .failure(error)) }
                }
            }
        } onCancel: {
            Task { await self.cancel(id, error: CancellationError()) }
        }
    }

    nonisolated func recognize(_ image: OwnedImg, space: CGColorSpace, background: Bool = false)
        async throws -> (OwnedOcrOut, OcrTextOutput) {
        let deadline = ContinuousClock.now + .seconds(background ? 10 : 15)
        let width = image.raw.w, height = image.raw.h
        var band = OcrBand(), index: Int32 = 0, capacity: Int32 = 0
        let combined = OwnedOcrOut()
        repeat {
            try Task.checkCancellation()
            index = ocr_bands(width, height, index, &band)
            let rows = band.y1 - band.y0
            guard let surface = MicaSurface.makeDisplayIOSurface(width: Int(width), height: Int(rows), colorSpace: space),
                  IOSurfaceLock(surface, [], nil) == 0 else { throw CocoaError(.fileReadTooLarge) }
            let base = IOSurfaceGetBaseAddress(surface)
            let stride = IOSurfaceGetBytesPerRow(surface)
            for row in 0..<Int(rows) {
                memcpy(base + row * stride, image.raw.px + (Int(band.y0) + row) * Int(width), Int(width) * 4)
            }
            guard IOSurfaceUnlock(surface, [], nil) == 0 else { throw CocoaError(.fileReadUnknown) }
            let data = try await send(surface, deadline: deadline)
            try Task.checkCancellation()
            let part = try OwnedOcrOut(frame: data, width: width, height: rows)
            if rows == height { return (part, Self.output(part, image: image)) }
            guard ocr_add_band(&combined.raw, &capacity, &band, &part.raw, true) else {
                throw CocoaError(.fileReadTooLarge)
            }
        } while index >= 0
        guard ocr_arrange(&combined.raw) else { throw CocoaError(.fileReadTooLarge) }
        return (combined, Self.output(combined, image: image))
    }

    private static func output(_ out: OwnedOcrOut, image: OwnedImg) -> OcrTextOutput {
        func string(_ value: Str) -> String {
            String(decoding: UnsafeBufferPointer(start: value.p, count: Int(value.n)), as: UTF16.self)
        }
        var plain = Str(), table = Str()
        defer {
            str_free(&plain)
            str_free(&table)
        }
        ocr_text(&out.raw, 32, &plain)
        let found = withExtendedLifetime(image) {
            ocr_table(&out.raw, image.raw.px, image.raw.w, image.raw.w, image.raw.h, &table)
        }
        let tsv = found ? string(table) : nil
        return OcrTextOutput(plain: string(plain), tableTSV: tsv, markdown: tsv.map(markdown))
    }

    static func markdown(_ tsv: String) -> String {
        let rows = tsv.split(whereSeparator: \.isNewline).map { $0.components(separatedBy: "\t") }
        let width = rows.map(\.count).max() ?? 0
        var result = [String]()
        for row in rows {
            let cells = row.map { $0.replacingOccurrences(of: "|", with: "\\|") } + Array(repeating: "", count: width - row.count)
            result.append("| " + cells.joined(separator: " | ") + " |")
            if result.count == 1 { result.append("|" + String(repeating: " --- |", count: width)) }
        }
        return result.joined(separator: "\r\n")
    }
}
