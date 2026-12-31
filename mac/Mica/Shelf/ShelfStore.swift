import AppKit
import ImageIO

struct ShelfItem: Equatable, Identifiable {
    let url: URL
    let modified: Date

    var id: String { url.path }
}

@MainActor final class ShelfStore {
    private let defaults: UserDefaults
    private let directoryOverride: URL?
    private let maximum: () -> Int
    private(set) var items = [ShelfItem]()
    private var removals = [String: DispatchWorkItem]()
    private var thumbnails = [String: NSImage]()

    var count: Int { items.count }
    private var directory: URL {
        if let directoryOverride { return directoryOverride }
        let savePath = defaults.string(forKey: "save_dir")!
        return savePath.isEmpty
            ? URL.downloadsDirectory.appending(path: "Mica/Screenshots/Shelf", directoryHint: .isDirectory)
            : URL(filePath: savePath, directoryHint: .isDirectory).appending(path: "Shelf", directoryHint: .isDirectory)
    }

    init(directory: URL? = nil, defaults: UserDefaults, maximum: @escaping @MainActor () -> Int) {
        self.defaults = defaults
        self.directoryOverride = directory
        self.maximum = maximum
        reload()
    }

    func reload() {
        releaseThumbnails()
        let urls = (try? FileManager.default.contentsOfDirectory(at: directory,
                    includingPropertiesForKeys: [.contentModificationDateKey, .isRegularFileKey])) ?? []
        items = urls.compactMap { url in
            guard removals[url.path] == nil,
                  url.lastPathComponent.range(of: #"^shelf_[0-9]{8}_[0-9]{6}_[0-9]{3}_[0-9A-Fa-f]{4}\.png$"#,
                                              options: .regularExpression) != nil,
                  let info = try? url.resourceValues(forKeys: [.isRegularFileKey, .contentModificationDateKey]),
                  info.isRegularFile == true, let modified = info.contentModificationDate
            else { return nil }
            return ShelfItem(url: url, modified: modified)
        }
        prune()
    }

    @discardableResult
    func add(_ image: CGImage) -> ShelfItem? {
        do {
            try FileManager.default.createDirectory(at: directory, withIntermediateDirectories: true)
            let stamp = DateFormatter()
            stamp.locale = Locale(identifier: "en_US_POSIX")
            stamp.dateFormat = "yyyyMMdd_HHmmss_SSS"
            let name = "shelf_\(stamp.string(from: Date()))_\(UUID().uuidString.prefix(4)).png"
            let url = directory.appendingPathComponent(name)
            try MicaSurface.writeImage(image, format: .png, to: url)
            let item = ShelfItem(url: url, modified: Date())
            items.insert(item, at: 0)
            prune()
            return item
        } catch {
            return nil
        }
    }

    func image(for item: ShelfItem) -> NSImage? {
        guard FileManager.default.fileExists(atPath: item.url.path) else {
            items.removeAll { $0 == item }
            return nil
        }
        return NSImage(contentsOf: item.url)
    }

    func thumbnail(for item: ShelfItem) -> NSImage? {
        if let thumbnail = thumbnails[item.id] { return thumbnail }
        guard let source = CGImageSourceCreateWithURL(item.url as CFURL, nil),
              let image = CGImageSourceCreateThumbnailAtIndex(source, 0, [
                  kCGImageSourceCreateThumbnailFromImageAlways: true,
                  kCGImageSourceCreateThumbnailWithTransform: true,
                  kCGImageSourceThumbnailMaxPixelSize: 256
              ] as CFDictionary) else { return nil }
        let thumbnail = NSImage(cgImage: image, size: NSSize(width: image.width, height: image.height))
        thumbnails[item.id] = thumbnail
        return thumbnail
    }

    func releaseThumbnails() { thumbnails.removeAll() }

    func remove(_ item: ShelfItem, after delay: TimeInterval = 0) {
        items.removeAll { $0.id == item.id }
        thumbnails[item.id] = nil
        removals[item.id]?.cancel()
        removals[item.id] = nil
        guard delay > 0 else {
            try? FileManager.default.removeItem(at: item.url)
            return
        }
        let work = DispatchWorkItem { [weak self] in
            try? FileManager.default.removeItem(at: item.url)
            self?.removals[item.id] = nil
        }
        removals[item.id] = work
        DispatchQueue.main.asyncAfter(deadline: .now() + delay, execute: work)
    }

    func clear() {
        for item in items { remove(item) }
    }

    func openDirectory() {
        do {
            try FileManager.default.createDirectory(at: directory, withIntermediateDirectories: true)
            NSWorkspace.shared.open(directory)
        } catch {
            NSApp.presentError(error)
        }
    }

    func touch(_ item: ShelfItem) {
        let now = Date()
        try? FileManager.default.setAttributes([.modificationDate: now], ofItemAtPath: item.url.path)
        items.removeAll { $0.id == item.id }
        items.insert(ShelfItem(url: item.url, modified: now), at: 0)
    }

    func updateMaximum() { prune() }

    private func prune() {
        items.sort { $0.modified > $1.modified }
        let limit = maximum()
        let overflow = items.dropFirst(limit)
        for item in overflow {
            removals[item.id]?.cancel()
            try? FileManager.default.removeItem(at: item.url)
            thumbnails[item.id] = nil
        }
        items = Array(items.prefix(limit))
    }
}
