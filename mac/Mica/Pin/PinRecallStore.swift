import AppKit
import Darwin
import Foundation

enum PinRecallGroup: Hashable { case capture, closed }

struct PinRecallImage {
    let id: UInt64
    let image: OwnedImg
    let colorSpace: CGColorSpace
    let frame: CGRect
    let originScale: CGFloat
    let zoom: Float
    let sourceText: String?
    let group: PinRecallGroup
    let ordinal: Int
    let total: Int
}

@MainActor final class PinRecallStore {
    static let shared = PinRecallStore()
    private static let memoryLimit = 64 * 1024 * 1024
    private static let diskLimit = 1024 * 1024 * 1024
    private static let headerSize = MemoryLayout<UInt64>.size

    private final class TemporaryFile: @unchecked Sendable {
        let pointer: UnsafeMutablePointer<FILE>
        init(_ pointer: UnsafeMutablePointer<FILE>) { self.pointer = pointer }
    }

    private final class Entry: @unchecked Sendable {
        let id: UInt64
        let group: PinRecallGroup
        let ordinal: Int
        let colorSpace: CGColorSpace
        let frame: CGRect
        let originScale: CGFloat
        let zoom: Float
        let width: Int
        let height: Int
        let hdr: Bool
        let pixelBytes: Int
        let byteCount: Int
        var memory: Data?
        var file: TemporaryFile?
        var isWriting: Bool
        var restored = false

        init(id: UInt64, group: PinRecallGroup, ordinal: Int, image: OwnedImg, colorSpace: CGColorSpace,
             frame: CGRect, originScale: CGFloat, zoom: Float, memory: Data, file: TemporaryFile?) {
            self.id = id
            self.group = group
            self.ordinal = ordinal
            self.colorSpace = colorSpace
            self.frame = frame
            self.originScale = originScale
            self.zoom = zoom
            width = Int(image.raw.w)
            height = Int(image.raw.h)
            hdr = image.hdrCGImage != nil
            pixelBytes = width * height * (hdr ? 8 : 4)
            self.memory = memory
            self.file = file
            byteCount = memory.count
            isWriting = file != nil
        }
    }

    private let queue = DispatchQueue(label: "io.github.dark-hxx.Mica.pin-recall", qos: .utility)
    private var entries = [Entry]()
    private var nextID: UInt64 = 0
    private var groupCount: [PinRecallGroup: Int] = [:]
    private var restoring = false
    private var memoryBytes = 0
    private var diskBytes = 0
#if MICA_SELF_TEST
    private(set) var openTemporaryFiles = 0
    var count: Int { entries.count }
    var memoryByteUsage: Int { memoryBytes }
    var diskByteUsage: Int { diskBytes }

    func drain() async {
        await withCheckedContinuation { continuation in
            queue.async { DispatchQueue.main.async { continuation.resume() } }
        }
    }

    func descriptors() async -> [Int32] {
        let files = entries.compactMap(\.file)
        return await withCheckedContinuation { continuation in
            queue.async {
                let handles = files.compactMap { file -> Int32? in
                    let fd = fileno(file.pointer)
                    var value = stat()
                    guard fd >= 0, fcntl(fd, F_GETFD) == FD_CLOEXEC,
                          fstat(fd, &value) == 0, value.st_nlink == 0 else { return nil }
                    return fd
                }
                DispatchQueue.main.async { continuation.resume(returning: handles) }
            }
        }
    }
#endif
    var hasClosedEntries: Bool { PinConfig.shared.pinRecall && entries.contains { $0.group == .closed && !$0.restored } }

    private init() {}

    @discardableResult
    func record(_ image: OwnedImg, colorSpace: CGColorSpace, frame: CGRect, originScale: CGFloat,
                zoom: Float, sourceText: String?, group: PinRecallGroup) -> UInt64? {
        guard PinConfig.shared.pinRecall else { return nil }
        let pixelBytes = Int(image.raw.w) * Int(image.raw.h) * (image.hdrCGImage == nil ? 4 : 8)
        let textBytes = sourceText?.utf8.count ?? 0
        let bytes = Self.headerSize + pixelBytes + textBytes
        guard bytes <= Self.memoryLimit else { return nil }
        while memoryBytes + bytes > Self.memoryLimit,
              let oldest = entries.last(where: { $0.memory != nil && !$0.isWriting }) {
            remove(oldest)
        }
        guard memoryBytes + bytes <= Self.memoryLimit else { return nil }

        let linear: CGContext?
        if let hdr = image.hdrCGImage {
            guard let canvas = MicaSurface.linearCanvas(hdr.width, hdr.height) else { return nil }
            canvas.draw(hdr, in: CGRect(x: 0, y: 0, width: hdr.width, height: hdr.height))
            linear = canvas
        } else {
            linear = nil
        }
        var data = Data(count: bytes)
        var textLength = (sourceText == nil ? UInt64.max : UInt64(textBytes)).littleEndian
        data.withUnsafeMutableBytes { buffer in
            let destination = buffer.baseAddress!
            memcpy(destination, &textLength, Self.headerSize)
            withExtendedLifetime(linear) {
                _ = memcpy(destination.advanced(by: Self.headerSize), linear?.data ?? UnsafeMutableRawPointer(image.raw.px), pixelBytes)
            }
            if let sourceText, !sourceText.isEmpty {
                let text = UnsafeMutableBufferPointer<UInt8>(start: destination.advanced(by: Self.headerSize + pixelBytes)
                    .assumingMemoryBound(to: UInt8.self), count: textBytes)
                _ = text.initialize(from: sourceText.utf8)
            }
        }
        let file = tmpfile().flatMap { pointer -> TemporaryFile? in
            let file = TemporaryFile(pointer)
            if fcntl(fileno(pointer), F_SETFD, FD_CLOEXEC) == 0 { return file }
            queue.async { fclose(file.pointer) }
            return nil
        }
        if file != nil {
            while diskBytes + bytes > Self.diskLimit, let oldest = entries.last(where: { $0.file != nil }) { remove(oldest) }
            diskBytes += bytes
#if MICA_SELF_TEST
            openTemporaryFiles += 1
#endif
        }
        nextID += 1
        groupCount[group, default: 0] += 1
        let entry = Entry(id: nextID, group: group, ordinal: groupCount[group]!, image: image, colorSpace: colorSpace,
                          frame: frame, originScale: originScale, zoom: zoom, memory: data, file: file)
        entries.insert(entry, at: 0)
        memoryBytes += bytes
        if entries.count > 24 { remove(entries.last!) }
        guard let file else { return entry.id }
        queue.async { [data] in
            let wrote = data.withUnsafeBytes { buffer in
                fwrite(buffer.baseAddress, 1, buffer.count, file.pointer) == buffer.count && fflush(file.pointer) == 0
            }
            DispatchQueue.main.async {
                entry.isWriting = false
                if wrote || entry.file == nil { self.releaseMemory(entry) }
                if !wrote { self.close(entry) }
            }
        }
        return entry.id
    }

    func rememberCapturePin(_ pin: PinWindowController) {
        pin.recallID = record(pin.img, colorSpace: pin.colorSpace, frame: pin.imageFrame,
                              originScale: pin.originScale, zoom: pin.zoom, sourceText: pin.sourceText, group: .capture)
    }

    func rememberClosedPin(_ pin: PinWindowController) {
        _ = record(pin.img, colorSpace: pin.colorSpace, frame: pin.expandedState?.frame ?? pin.imageFrame,
                   originScale: pin.originScale, zoom: pin.expandedState?.zoom ?? pin.zoom,
                   sourceText: pin.sourceText, group: .closed)
    }

    func adjacent(to id: UInt64?, in group: PinRecallGroup = .capture, older: Bool,
                  completion: @escaping (PinRecallImage?) -> Void) {
        let boundary = id ?? UInt64.max
        let entry = older ? entries.first { $0.group == group && $0.id < boundary } :
            entries.last { $0.group == group && $0.id > boundary }
        guard let entry else { completion(nil); return }
        load(entry, completion: completion)
    }

    func restoreLastClosed(into manager: PinManager, completion: ((PinWindowController?) -> Void)? = nil) {
        guard PinConfig.shared.pinRecall, !restoring,
              let entry = entries.first(where: { $0.group == .closed && !$0.restored }) else {
            NSSound.beep()
            completion?(nil)
            return
        }
        restoring = true
        load(entry) { [weak manager] image in
            self.restoring = false
            guard let manager, let image else {
                NSSound.beep()
                completion?(nil)
                return
            }
            let pin = manager.addCapturePin(img: image.image, colorSpace: image.colorSpace, originScale: image.originScale,
                                            frame: image.frame, initialZoom: image.zoom, sourceText: image.sourceText,
                                            recordRecall: false)
            if let pin {
                entry.restored = true
                pin.recallID = image.id
                pin.recallGroup = .closed
            }
            completion?(pin)
        }
    }

    func clear() {
        for entry in entries {
            if !entry.isWriting { releaseMemory(entry) }
            close(entry)
        }
        entries.removeAll()
    }

    func finish() {
        clear()
        queue.sync {}
    }

    private func load(_ entry: Entry, completion: @escaping (PinRecallImage?) -> Void) {
        let total = groupCount[entry.group]!
        if let memory = entry.memory {
            completion(makeImage(entry, data: memory, total: total))
            return
        }
        let file = entry.file!
        let byteCount = entry.byteCount
        queue.async {
            var data = Data(count: byteCount)
            let read = fseek(file.pointer, 0, SEEK_SET) == 0 && data.withUnsafeMutableBytes { bytes in
                fread(bytes.baseAddress, 1, byteCount, file.pointer) == byteCount
            }
            DispatchQueue.main.async { [data] in
                guard read, entry.file != nil else { completion(nil); return }
                completion(self.makeImage(entry, data: data, total: total))
            }
        }
    }

    private func makeImage(_ entry: Entry, data: Data, total: Int) -> PinRecallImage? {
        let image: OwnedImg
        if entry.hdr {
            guard let canvas = MicaSurface.linearCanvas(entry.width, entry.height) else { return nil }
            data.copyBytes(to: canvas.data!.assumingMemoryBound(to: UInt8.self),
                           from: Self.headerSize..<(Self.headerSize + entry.pixelBytes))
            guard let hdr = canvas.makeImage(),
                  let mapped = MicaSurface.makeToneMappedOwnedImg(hdr, targetSpace: entry.colorSpace) else { return nil }
            mapped.hdrCGImage = hdr
            image = mapped
        } else {
            guard let sdr = OwnedImg(width: entry.width, height: entry.height) else { return nil }
            data.copyBytes(to: UnsafeMutableRawPointer(sdr.raw.px).assumingMemoryBound(to: UInt8.self),
                           from: Self.headerSize..<(Self.headerSize + entry.pixelBytes))
            image = sdr
        }
        let text = data.withUnsafeBytes { bytes -> String? in
            let base = bytes.baseAddress!
            let textLength = UInt64(littleEndian: base.loadUnaligned(as: UInt64.self))
            guard textLength != UInt64.max else { return nil }
            let textBytes = base.advanced(by: Self.headerSize + entry.pixelBytes).assumingMemoryBound(to: UInt8.self)
            return String(decoding: UnsafeBufferPointer(start: textBytes, count: Int(textLength)), as: UTF8.self)
        }
        return PinRecallImage(id: entry.id, image: image, colorSpace: entry.colorSpace, frame: entry.frame,
                              originScale: entry.originScale, zoom: entry.zoom, sourceText: text, group: entry.group,
                              ordinal: entry.ordinal, total: total)
    }

    private func remove(_ entry: Entry) {
        entries.removeAll { $0 === entry }
        if !entry.isWriting { releaseMemory(entry) }
        close(entry)
    }

    private func releaseMemory(_ entry: Entry) {
        guard entry.memory != nil else { return }
        entry.memory = nil
        memoryBytes -= entry.byteCount
    }

    private func close(_ entry: Entry) {
        guard let file = entry.file else { return }
        entry.file = nil
        diskBytes -= entry.byteCount
        queue.async {
            fclose(file.pointer)
#if MICA_SELF_TEST
            DispatchQueue.main.async { self.openTemporaryFiles -= 1 }
#endif
        }
    }
}
