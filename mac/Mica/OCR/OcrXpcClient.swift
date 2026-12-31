import CoreGraphics
import Foundation
import IOSurface
import MicaCore
import MicaOCRProtocol

actor OcrXpcClient: OcrServiceProviding, OcrEngineProvider {
    static let shared = OcrXpcClient()
    private let idleTimeoutMs: Int
    private var generation = 0
    private(set) var nextRequestID: UInt64 = 1
    private var connection: NSXPCConnection?
    private var idleTask: Task<Void, Never>?
    private var pending = [UInt64: (Error) -> Void]()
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
        for fail in pending.values { fail(CocoaError(.xpcConnectionInterrupted)) }
        pending.removeAll()
        MemoryReclaim.flushDeferred()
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
        // A launchd restart after an interrupted request can itself take ten seconds.
        try await send(deadline: .now + .seconds(15)) { proxy, _, reply in
            proxy.ping { reply(.success($0)) }
        }
    }

    private func cancel(_ id: UInt64, error: Error) {
        guard let fail = pending.removeValue(forKey: id) else { return }
        (connection?.remoteObjectProxy as? MicaOCRServiceProtocol)?.cancel(requestID: id)
        fail(error)
        releaseIfIdle()
    }

    private func finish<T>(_ id: UInt64, _ continuation: CheckedContinuation<T, Error>, _ result: Result<T, Error>) {
        guard pending.removeValue(forKey: id) != nil else { return }
        continuation.resume(with: result)
        releaseIfIdle()
    }

    private func send<T>(deadline: ContinuousClock.Instant,
                         request: (MicaOCRServiceProtocol, UInt64, @escaping (Result<T, Error>) -> Void) -> Void)
        async throws -> T {
        var retried = false
        while true {
            try Task.checkCancellation()
            guard ContinuousClock.now < deadline else { throw URLError(.timedOut) }
            let id = nextRequestID
            nextRequestID += 1
            let link = connect()
            let attempt = generation
            let timeout = Task {
                try await Task.sleep(until: deadline, clock: .continuous)
                cancel(id, error: URLError(.timedOut))
            }
            defer { timeout.cancel() }
            do {
                return try await withTaskCancellationHandler {
                    try await withCheckedThrowingContinuation { continuation in
                        pending[id] = { continuation.resume(throwing: $0) }
                        let reply: @Sendable (Result<T, Error>) -> Void = { result in
                            Task { await self.finish(id, continuation, result) }
                        }
                        let proxy = link.remoteObjectProxyWithErrorHandler { reply(.failure($0)) }
                        request(proxy as! MicaOCRServiceProtocol, id, reply)
                    }
                } onCancel: {
                    Task { await self.cancel(id, error: CancellationError()) }
                }
            } catch let error as CocoaError where error.code == .xpcConnectionInterrupted || error.code == .xpcConnectionInvalid {
                // An idle exit can race a send. Other callers may already be on a new connection.
                disconnect(attempt)
                guard !retried else { throw error }
                retried = true
            }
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
            let data: Data = try await send(deadline: deadline) { proxy, id, reply in
                proxy.recognize(requestID: id, surface: surface, width: Int(width), height: Int(rows),
                                languages: MicaOCRInterface.languages, idleTimeoutMs: idleTimeoutMs) { data, reason in
                    let error = CocoaError(.coderReadCorrupt, userInfo: [NSLocalizedDescriptionKey: reason ?? "OCR"])
                    reply(data.map(Result.success) ?? .failure(error))
                }
            }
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

    nonisolated func recognize(_ image: CGImage) async throws -> [TranslateOcrLine] {
        guard let owned = MicaSurface.copyToOwnedImg(image) else { throw CocoaError(.fileReadUnknown) }
        let (output, _) = try await recognize(owned.img, space: owned.colorSpace)
        return Self.translationLines(output.raw)
    }

    nonisolated static func translationLines(_ output: OcrOut) -> [TranslateOcrLine] {
        (0..<Int(exactly: output.n)!).map { index in
            let line = output.line[index]
            let characters = UnsafeBufferPointer(start: output.chars.p + Int(line.text), count: Int(line.len))
            let (topLeft, topRight, bottomRight, bottomLeft) = line.quad
            let angle = atan2(CGFloat(topRight.y - topLeft.y), CGFloat(topRight.x - topLeft.x))
            func distance(_ a: POINT, _ b: POINT) -> CGFloat {
                hypot(CGFloat(b.x - a.x), CGFloat(b.y - a.y))
            }
            let size = CGSize(width: (distance(topLeft, topRight) + distance(bottomLeft, bottomRight)) / 2,
                              height: (distance(topLeft, bottomLeft) + distance(topRight, bottomRight)) / 2)
            let left = CGFloat(line.rc.left)
            let top = CGFloat(line.rc.top)
            return TranslateOcrLine(
                text: String(decoding: characters, as: UTF16.self),
                bounds: CGRect(x: left, y: top,
                               width: CGFloat(line.rc.right) - left, height: CGFloat(line.rc.bottom) - top),
                angle: angle,
                confidence: line.score, orientedSize: size
            )
        }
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
