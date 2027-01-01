import AppKit
import Foundation
import MicaCore

struct OverlayHistoryReplay {
    let id: UInt64
    let snapshots: [DisplaySnapshot]
    let selection: CGRect
    let scale: CGFloat
    let annotations: [OwnedAnno]
    let scene: Data
}

final class OverlayHistoryStore {
    static let shared = OverlayHistoryStore()

    private struct Layout {
        let screens: [HistoryScreen]
        let coordinateScale: CGFloat
        let data: Data
    }

    private let queue = DispatchQueue(label: "io.github.dark-hxx.Mica.overlay-history", qos: .utility)

    private init() {}

    static func scene(selection: CGRect, scale: CGFloat, annotations: [OwnedAnno],
                      snapshots: [DisplaySnapshot]) -> Data? {
        var scene = Blob()
        defer { blob_free(&scene) }
        let units = snapshots.map(\.scale).max()!
        var selected = RECT(left: Int32((selection.minX * units).rounded()),
                            top: Int32((selection.minY * units).rounded()),
                            right: Int32((selection.maxX * units).rounded()),
                            bottom: Int32((selection.maxY * units).rounded()))
        history_add_scene(&scene, &selected, Int32(annotations.count))
        for annotation in annotations {
            var raw = annotation.raw
            let font = Array(annotation.fontName.utf16) + [0]
            font.withUnsafeBufferPointer { history_add_anno(&scene, &raw, $0.baseAddress) }
        }
        var encodedScale = Double(scale).bitPattern.littleEndian
        blob_add(&scene, &encodedScale, MemoryLayout<UInt64>.size)
        guard !scene.bad, let bytes = scene.p else { return nil }
        return Data(bytes: bytes, count: scene.n)
    }

    func record(snapshots: [DisplaySnapshot], scene: Data, savePath: String) {
        let directory = Self.historyDirectory(savePath)
        let stamp = UInt64(Date().timeIntervalSince1970 * 1_000_000)
        queue.async {
            let ordered = Self.ordered(snapshots)
            guard let layout = Self.layout(ordered),
                  let file = Self.pack(ordered, layout: layout, scene: scene),
                  (try? FileManager.default.createDirectory(at: directory, withIntermediateDirectories: true)) != nil else { return }
            let files = Self.ownedFiles(in: directory)
            let previous = files.keys.max() ?? 0
            let id = max(stamp, previous &+ 1)
            let url = directory.appendingPathComponent(Self.name(for: id)).appendingPathExtension("mica")
            guard (try? file.write(to: url, options: .atomic)) != nil else { return }
            let retained = Set(Self.newest(Array(files.keys) + [id]))
            for (old, url) in files where !retained.contains(old) { try? FileManager.default.removeItem(at: url) }
        }
    }

    func newestIDs(savePath: String, completion: @escaping ([UInt64]) -> Void) {
        let directory = Self.historyDirectory(savePath)
        queue.async {
            let ids = Self.newest(Self.ownedFiles(in: directory).keys)
            DispatchQueue.main.async { completion(ids) }
        }
    }

    func load(ids: [UInt64], snapshots: [DisplaySnapshot], savePath: String,
              completion: @escaping (OverlayHistoryReplay?) -> Void) {
        let directory = Self.historyDirectory(savePath)
        queue.async {
            let ordered = Self.ordered(snapshots)
            let replay = Self.layout(ordered).flatMap { layout in
                ids.lazy.compactMap { id in
                    let url = directory.appendingPathComponent(Self.name(for: id)).appendingPathExtension("mica")
                    guard (try? url.resourceValues(forKeys: [.isRegularFileKey]))?.isRegularFile == true,
                          let data = try? Data(contentsOf: url, options: .mappedIfSafe) else { return nil as OverlayHistoryReplay? }
                    return Self.unpack(data, id: id, layout: layout, snapshots: ordered)
                }.first
            }
            DispatchQueue.main.async { completion(replay) }
        }
    }

    func clear(savePath: String) {
        let directory = Self.historyDirectory(savePath)
        queue.async {
            for url in Self.ownedFiles(in: directory).values { try? FileManager.default.removeItem(at: url) }
        }
    }

    private static func historyDirectory(_ savePath: String) -> URL {
        let base = savePath.isEmpty
            ? URL.downloadsDirectory.appending(path: "Mica/Screenshots", directoryHint: .isDirectory)
            : URL(filePath: savePath, directoryHint: .isDirectory)
        return base.appendingPathComponent("History", isDirectory: true)
    }

    private static func ordered(_ snapshots: [DisplaySnapshot]) -> [DisplaySnapshot] {
        snapshots.sorted {
            if $0.quartzFrame.minX != $1.quartzFrame.minX { return $0.quartzFrame.minX < $1.quartzFrame.minX }
            if $0.quartzFrame.minY != $1.quartzFrame.minY { return $0.quartzFrame.minY < $1.quartzFrame.minY }
            return $0.displayID < $1.displayID
        }
    }

    private static func layout(_ snapshots: [DisplaySnapshot]) -> Layout? {
        guard let units = snapshots.map(\.scale).max() else { return nil }
        let bounds = snapshots.reduce(CGRect.null) { $0.union($1.quartzFrame) }
        let area = [bounds.minX, bounds.minY, bounds.width, bounds.height].map { Int32(($0 * units).rounded()) }
        let screens = snapshots.map { snapshot in
            let x = Int32(((snapshot.quartzFrame.minX - bounds.minX) * units).rounded())
            let y = Int32(((snapshot.quartzFrame.minY - bounds.minY) * units).rounded())
            return HistoryScreen(rc: RECT(left: x, top: y, right: x + Int32(snapshot.cgImage.width),
                                         bottom: y + Int32(snapshot.cgImage.height)), scale: Float(snapshot.scale))
        }
        var blob = Blob()
        defer { blob_free(&blob) }
        area.withUnsafeBufferPointer { areaBuffer in
            screens.withUnsafeBufferPointer {
                history_add_layout(&blob, areaBuffer.baseAddress, $0.baseAddress, Int32(screens.count))
            }
        }
        guard !blob.bad, let bytes = blob.p else { return nil }
        return Layout(screens: screens, coordinateScale: units, data: Data(bytes: bytes, count: blob.n))
    }

    private static func pack(_ snapshots: [DisplaySnapshot], layout: Layout, scene: Data) -> Data? {
        var images = [OwnedImg]()
        for snapshot in snapshots {
            guard let image = MicaSurface.copyToOwnedImg(snapshot.cgImage) else { return nil }
            images.append(image.img)
        }
        let pixels = images.map { HistoryPx(px: $0.raw.px, w: $0.raw.w, h: $0.raw.h) }
        var meta = Blob()
        var output = Blob()
        defer {
            blob_free(&meta)
            blob_free(&output)
        }
        layout.data.withUnsafeBytes { blob_add(&meta, $0.baseAddress, $0.count) }
        scene.withUnsafeBytes { blob_add(&meta, $0.baseAddress, $0.count) }
        let packed = withExtendedLifetime(images) {
            pixels.withUnsafeBufferPointer { history_pack(&meta, $0.baseAddress, Int32($0.count), &output) }
        }
        guard packed, let bytes = output.p else { return nil }
        return Data(bytes: bytes, count: output.n)
    }

    private static func unpack(_ file: Data, id: UInt64, layout: Layout,
                               snapshots: [DisplaySnapshot]) -> OverlayHistoryReplay? {
        var meta = Blob()
        var images = layout.screens.map { screen -> Img in
            var image = Img()
            image.w = screen.rc.right - screen.rc.left
            image.h = screen.rc.bottom - screen.rc.top
            return image
        }
        defer {
            blob_free(&meta)
            for index in images.indices { img_destroy(&images[index]) }
        }
        let ok = file.withUnsafeBytes { fileBytes in
            layout.data.withUnsafeBytes { layoutBytes in
                images.withUnsafeMutableBufferPointer {
                    history_unpack(fileBytes.bindMemory(to: UInt8.self).baseAddress, file.count,
                                   layoutBytes.baseAddress, layout.data.count, &meta, $0.baseAddress, Int32($0.count))
                }
            }
        }
        guard ok else { return nil }
        var offset = layout.data.count
        var selection = RECT()
        var count: Int32 = 0
        guard history_take_scene(&meta, &offset, &selection, &count), count <= 4096 else { return nil }
        let units = layout.coordinateScale
        let area = CGRect(x: CGFloat(selection.left) / units, y: CGFloat(selection.top) / units,
                          width: (CGFloat(selection.right) - CGFloat(selection.left)) / units,
                          height: (CGFloat(selection.bottom) - CGFloat(selection.top)) / units)
        let bounds = snapshots.reduce(CGRect.null) { $0.union($1.quartzFrame) }
        guard !area.isEmpty, bounds.contains(area), snapshots.contains(where: { $0.quartzFrame.intersects(area) }) else { return nil }
        var annotations = [OwnedAnno]()
        for _ in 0..<count {
            let annotation = OwnedAnno()
            var font = [WCHAR](repeating: 0, count: Int(HISTORY_FONT))
            let valid = font.withUnsafeMutableBufferPointer {
                history_take_anno(&meta, &offset, &annotation.raw, $0.baseAddress, 1 << 20)
            }
            guard valid else { return nil }
            annotation.fontName = String(decoding: font.prefix { $0 != 0 }, as: UTF16.self)
            annotations.append(annotation)
        }
        guard meta.n - offset == MemoryLayout<UInt64>.size else { return nil }
        let bits = UnsafeRawPointer(meta.p.advanced(by: offset)).loadUnaligned(as: UInt64.self)
        let scale = CGFloat(Double(bitPattern: UInt64(littleEndian: bits)))
        guard snapshots.contains(where: { $0.scale == scale }) else { return nil }
        var restored = [DisplaySnapshot]()
        for (index, snapshot) in snapshots.enumerated() {
            let raw = images[index]
            guard let image = OwnedImg(width: Int(raw.w), height: Int(raw.h)) else { return nil }
            memcpy(image.raw.px, raw.px, Int(raw.w) * Int(raw.h) * 4)
            let space = snapshot.colorSpace?.cgColorSpace ?? snapshot.cgImage.colorSpace ?? CGColorSpace(name: CGColorSpace.sRGB)!
            guard let cgImage = MicaSurface.makeCGImage(from: image, colorSpace: space) else { return nil }
            restored.append(DisplaySnapshot(displayID: snapshot.displayID, appKitFrame: snapshot.appKitFrame,
                                            quartzFrame: snapshot.quartzFrame, safeTopInset: snapshot.safeTopInset,
                                            scale: snapshot.scale, colorSpace: snapshot.colorSpace, cgImage: cgImage))
        }
        let scene = Data(bytes: meta.p.advanced(by: layout.data.count), count: meta.n - layout.data.count)
        return OverlayHistoryReplay(id: id, snapshots: restored, selection: area, scale: scale,
                                    annotations: annotations, scene: scene)
    }

    private static func name(for id: UInt64) -> String {
        var name = [WCHAR](repeating: 0, count: Int(HISTORY_NAME))
        name.withUnsafeMutableBufferPointer { history_name(id, $0.baseAddress) }
        return String(decoding: name.prefix { $0 != 0 }, as: UTF16.self)
    }

    private static func ownedFiles(in directory: URL) -> [UInt64: URL] {
        guard let urls = try? FileManager.default.contentsOfDirectory(at: directory, includingPropertiesForKeys: [.isRegularFileKey]) else {
            return [:]
        }
        var entries = [UInt64: URL]()
        for url in urls where url.pathExtension == "mica" {
            let basename = url.deletingPathExtension().lastPathComponent
            let units = Array(basename.utf16) + [0]
            guard units.count == Int(HISTORY_NAME),
                  (try? url.resourceValues(forKeys: [.isRegularFileKey]))?.isRegularFile == true else { continue }
            var id: UInt64 = 0
            if units.withUnsafeBufferPointer({ history_name_id($0.baseAddress, &id) }) { entries[id] = url }
        }
        return entries
    }

    private static func newest(_ ids: some Sequence<UInt64>) -> [UInt64] {
        var newest = [UInt64](repeating: 0, count: Int(HISTORY_KEEP))
        var count: Int32 = 0
        for id in ids {
            let oldCount = count
            count = newest.withUnsafeMutableBufferPointer { history_newest($0.baseAddress, oldCount, HISTORY_KEEP, id) }
        }
        return Array(newest.prefix(Int(count)))
    }
}
