import CoreText
import Foundation
import ImageIO
import Vision

enum Probe5 {
    private static func document() throws -> CGImage {
        let width = 2560, height = 1440
        guard let context = CGContext(data: nil, width: width, height: height, bitsPerComponent: 8,
                                      bytesPerRow: width * 4, space: CGColorSpace(name: CGColorSpace.sRGB)!,
                                      bitmapInfo: CGImageAlphaInfo.noneSkipLast.rawValue)
        else { throw ProbeError("Cannot create Core Text canvas") }
        context.setFillColor(CGColor(gray: 1, alpha: 1))
        context.fill(CGRect(x: 0, y: 0, width: width, height: height))
        let font = CTFontCreateWithName("PingFangSC-Regular" as CFString, 21, nil)
        let attributes = [NSAttributedString.Key(kCTFontAttributeName as String): font]
        for row in 1...44 {
            let number = String(format: "%03d", row)
            let columns = [
                (40, "\(number)   屏幕文字识别与内存测试，检查每行的识别结果。"),
                (640, "English sample \(number)   Capture and review the monthly report."),
                (1320, "日本語の文書から文字を読み取り、結果を確認します。"),
                (1930, "\(2020 + row) / 12 / 23       \(row * 136)       \(row * 87).50       \(row + 40)%")
            ]
            for (x, text) in columns {
                let value = NSAttributedString(string: text, attributes: attributes)
                context.textPosition = CGPoint(x: x, y: height - row * 32)
                CTLineDraw(CTLineCreateWithAttributedString(value), context)
            }
        }
        guard let image = context.makeImage() else { throw ProbeError("Cannot render text sample") }
        try savePNG(image, to: Options.directory.appendingPathComponent("p5_text_2560x1440.png"))
        return image
    }

    private static func load(_ path: String?) throws -> CGImage {
        guard let path else { return try document() }
        guard let source = CGImageSourceCreateWithURL(URL(fileURLWithPath: path) as CFURL, nil),
              let image = CGImageSourceCreateImageAtIndex(source, 0, nil)
        else { throw ProbeError("Cannot decode \(path)") }
        return image
    }

    static func run(_ options: Options) throws {
        let rounds = try options.positive("--rounds", default: 20)
        func phase(_ name: String) throws {
            FileHandle.standardOutput.write(Data("PHASE=\(name)\n".utf8))
            if options["--sample-ack"] != nil {
                guard readLine() == "sampled" else { throw ProbeError("Sampler disconnected") }
            } else {
                Thread.sleep(forTimeInterval: 2)
            }
        }

        Thread.sleep(forTimeInterval: 10)
        try phase("BASELINE pid=\(ProcessInfo.processInfo.processIdentifier)")
        try autoreleasepool {
            let image = try load(options["--image"])
            var minimum = Int.max, maximum = 0
            for round in 1...rounds {
                let count = try autoreleasepool {
                    let request = VNRecognizeTextRequest()
                    request.recognitionLevel = .accurate
                    request.recognitionLanguages = ["zh-Hans", "en-US", "ja-JP"]
                    let handler = VNImageRequestHandler(cgImage: image)
                    try handler.perform([request])
                    let lines = (request.results ?? []).compactMap { $0.topCandidates(1).first?.string }
                        .filter { !$0.trimmingCharacters(in: .whitespacesAndNewlines).isEmpty }
                    guard lines.count >= 20 else {
                        throw ProbeError("Vision round \(round): \(lines.count) valid lines, need >= 20")
                    }
                    return lines.count
                }
                minimum = min(minimum, count)
                maximum = max(maximum, count)
            }
            try withExtendedLifetime(image) {
                try phase("PEAK lines_min=\(minimum) lines_max=\(maximum)")
            }
        }
        let released = ProcessInfo.processInfo.systemUptime
        for seconds in [5, 30, 60] {
            let remaining = released + Double(seconds) - ProcessInfo.processInfo.systemUptime
            if remaining > 0 { Thread.sleep(forTimeInterval: remaining) }
            try phase("IDLE_\(seconds)S")
        }
    }
}
