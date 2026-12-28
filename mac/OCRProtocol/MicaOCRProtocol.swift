import Foundation
import IOSurface

@objc(MicaOCRServiceProtocol) public protocol MicaOCRServiceProtocol {
    func recognize(requestID: UInt64, surface: IOSurface, width: Int, height: Int,
                   languages: [String], idleTimeoutMs: Int, reply: @escaping (Data?, String?) -> Void)
    func cancel(requestID: UInt64)
    func ping(reply: @escaping (Int32) -> Void)
}

public enum MicaOCRInterface {
    public static let name = "io.github.dark-hxx.Mica.OCRService"
    public static let idleTimeoutMs = 4000
    public static let languages = ["zh-Hans", "zh-Hant", "en-US", "ja-JP", "ko-KR", "fr-FR", "de-DE", "es-ES"]

    public static func make() -> NSXPCInterface {
        let interface = NSXPCInterface(with: MicaOCRServiceProtocol.self)
        let selector = #selector(MicaOCRServiceProtocol.recognize)
        func allow(_ types: [AnyClass], at index: Int, reply: Bool = false) {
            interface.setClasses(NSSet(array: types) as! Set<AnyHashable>, for: selector,
                                 argumentIndex: index, ofReply: reply)
        }
        allow([IOSurface.self], at: 1)
        allow([NSArray.self, NSString.self], at: 4)
        allow([NSData.self], at: 0, reply: true)
        allow([NSString.self], at: 1, reply: true)
        return interface
    }
}

public struct MicaOCRLine {
    public let corners: [CGPoint]
    public let score: Float
    public let units: [UInt16]
    public let centers: [UInt16]

    public init(corners: [CGPoint], score: Float, units: [UInt16], centers: [UInt16]) {
        self.corners = corners
        self.score = score
        self.units = units
        self.centers = centers
    }

    private static let magic: UInt32 = 0x52434f4d // MOCR
    private static let version: UInt32 = 1

    public static func encode(_ lines: [Self]) -> Data {
        var data = Data()
        func write<T: FixedWidthInteger>(_ value: T) {
            withUnsafeBytes(of: value.littleEndian) { data.append(contentsOf: $0) }
        }
        write(magic)
        write(version)
        write(UInt32(lines.count))
        for line in lines {
            for point in line.corners {
                write(Float(point.x).bitPattern)
                write(Float(point.y).bitPattern)
            }
            write(line.score.bitPattern)
            write(UInt32(line.units.count))
            for unit in line.units { write(unit) }
            for center in line.centers { write(center) }
        }
        return data
    }

    public static func decode(_ data: Data) throws -> [Self] {
        try data.withUnsafeBytes { bytes in
            var offset = 0
            func read<T: FixedWidthInteger>(_ type: T.Type) -> T {
                defer { offset += MemoryLayout<T>.size }
                return T(littleEndian: bytes.loadUnaligned(fromByteOffset: offset, as: type))
            }
            let invalid = CocoaError(.coderReadCorrupt)
            guard bytes.count >= 12, read(UInt32.self) == magic, read(UInt32.self) == version else { throw invalid }
            let count = Int(read(UInt32.self))
            var lines = [Self]()
            for _ in 0..<count {
                guard bytes.count - offset >= 40 else { throw invalid }
                var corners = [CGPoint]()
                for _ in 0..<4 {
                    let x = Float(bitPattern: read(UInt32.self))
                    let y = Float(bitPattern: read(UInt32.self))
                    guard x.isFinite, y.isFinite else { throw invalid }
                    corners.append(CGPoint(x: CGFloat(x), y: CGFloat(y)))
                }
                let score = Float(bitPattern: read(UInt32.self))
                let length = Int(read(UInt32.self))
                guard (0...1).contains(score), length > 0, length <= (bytes.count - offset) / 4,
                      length <= Int(Int32.max) else { throw invalid }
                let units = (0..<length).map { _ in read(UInt16.self) }
                guard !units.contains(0), String(decoding: units, as: UTF16.self).utf16.elementsEqual(units)
                else { throw invalid }
                let centers = (0..<length).map { _ in read(UInt16.self) }
                lines.append(Self(corners: corners, score: score, units: units, centers: centers))
            }
            guard offset == bytes.count else { throw invalid }
            return lines
        }
    }
}
