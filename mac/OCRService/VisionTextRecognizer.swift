import CoreVideo
import Foundation
import IOSurface
import MicaOCRProtocol
import Vision

enum VisionTextRecognizer {
    static func read(_ request: VNRecognizeTextRequest, _ surface: IOSurface, _ width: Int,
                     _ height: Int, _ languages: [String]) throws -> Data {
        var buffer: Unmanaged<CVPixelBuffer>?
        guard IOSurfaceGetWidth(surface) == width, IOSurfaceGetHeight(surface) == height,
              IOSurfaceGetPixelFormat(surface) == kCVPixelFormatType_32BGRA,
              CVPixelBufferCreateWithIOSurface(kCFAllocatorDefault, surface, nil, &buffer) == kCVReturnSuccess,
              let buffer = buffer?.takeRetainedValue() else { throw CocoaError(.fileReadCorruptFile) }
        request.revision = VNRecognizeTextRequestRevision3
        request.recognitionLevel = .accurate
        request.usesLanguageCorrection = true
        request.automaticallyDetectsLanguage = true
        let supported = try request.supportedRecognitionLanguages()
        request.recognitionLanguages = languages.filter(supported.contains)
        let handler = VNImageRequestHandler(cvPixelBuffer: buffer, orientation: .up, options: [:])
        try handler.perform([request])
        let lines = (request.results ?? []).compactMap { observation -> MicaOCRLine? in
            guard let candidate = observation.topCandidates(1).first else { return nil }
            let corners = [observation.topLeft, observation.topRight, observation.bottomRight, observation.bottomLeft]
            let origin = corners[0]
            let dx = (corners[1].x - origin.x) * CGFloat(width)
            let dy = (corners[1].y - origin.y) * CGFloat(height)
            let lengthSquared = dx * dx + dy * dy
            func project(_ point: CGPoint) -> CGFloat {
                let x = (point.x - origin.x) * CGFloat(width)
                let y = (point.y - origin.y) * CGFloat(height)
                return (x * dx + y * dy) / lengthSquared
            }

            // Swift String exposes Unicode scalars, so a cluster can never contain an unpaired surrogate.
            let text = candidate.string
            var units = [UInt16]()
            var lengths = [Int]()
            var spans = [ClosedRange<CGFloat>?]()
            for start in text.indices where text[start] != "\0" {
                let range = start..<text.index(after: start)
                let cluster = text[range].utf16
                units.append(contentsOf: cluster)
                lengths.append(cluster.count)
                var span: ClosedRange<CGFloat>?
                if lengthSquared > 0, let box = try? candidate.boundingBox(for: range) {
                    let left = (project(box.topLeft) + project(box.bottomLeft)) / 2
                    let right = (project(box.topRight) + project(box.bottomRight)) / 2
                    if left.isFinite && right.isFinite && left < right { span = left...right }
                }
                spans.append(span)
            }
            guard !units.isEmpty else { return nil }
            let centers = projectedCenters(spans, lengths: lengths)
            return MicaOCRLine(corners: corners, score: candidate.confidence, units: units, centers: centers)
        }
        return MicaOCRLine.encode(lines)
    }

    private static func projectedCenters(_ spans: [ClosedRange<CGFloat>?], lengths: [Int]) -> [UInt16] {
        // Accurate recognition can return a single word box for several characters.
        var positions = [CGFloat?](repeating: nil, count: spans.count)
        var first = 0
        while first < spans.count {
            var end = first + 1
            while end < spans.count && spans[end] == spans[first] { end += 1 }
            if let span = spans[first] {
                let step = (span.upperBound - span.lowerBound) / CGFloat(end - first)
                for index in first..<end {
                    let midpoint = span.lowerBound + (CGFloat(index - first) + 0.5) * step
                    positions[index] = min(1, max(0, midpoint))
                }
            }
            first = end
        }
        // Interpolate missing boxes between neighbors, using the line edges for open ends.
        var previous = -1
        for index in 0...positions.count {
            if index < positions.count && positions[index] == nil { continue }
            let left = previous < 0 ? 0 : positions[previous]!
            let right = index == positions.count ? 1 : positions[index]!
            let start = previous < 0 ? -0.5 : CGFloat(previous)
            let end = index == positions.count ? CGFloat(index) - 0.5 : CGFloat(index)
            for gap in (previous + 1)..<index {
                positions[gap] = left + (right - left) * (CGFloat(gap) - start) / (end - start)
            }
            previous = index
        }
        return positions.indices.flatMap { index in
            repeatElement(UInt16((positions[index]! * 65535).rounded()), count: lengths[index])
        }
    }
}
