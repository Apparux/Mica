import AppKit
import UniformTypeIdentifiers
import os

@MainActor final class CaptureCoordinator: NSObject {
    private let capturer = ScreenCapturer()
    private let session = OverlaySessionController()
    private var capture: Task<Void, Never>?
    private var layout = [CGDirectDisplayID: CGRect]()
    private let files = DispatchQueue(label: "io.github.dark-hxx.Mica.save", qos: .utility)

    override init() {
        super.init()
        session.onEnd = { [weak self] in
            self?.capture?.cancel()
            self?.capture = nil
        }
        session.onSave = { [weak self] image, name in try self?.save(image, name: name) == true }
        session.onAutoSave = { [files] image, name in
            files.async {
                do {
                    let url = try FileNaming.resolveUniqueFileURL(dir: name.directory(), baseName: name.baseName, ext: "png")
                    try MicaSurface.writeImage(image, format: .png, to: url)
                } catch {
                    DispatchQueue.main.async { NSApp.presentError(error) }
                }
            }
        }
        NotificationCenter.default.addObserver(self, selector: #selector(updateDisplays),
                                               name: NSApplication.didChangeScreenParametersNotification, object: nil)
        updateDisplays()
    }

    @objc private func updateDisplays() {
        let screens = NSScreen.screens
        let frames = Dictionary(uniqueKeysWithValues: screens.map { ($0.displayID, $0.frame) })
        if capture != nil && frames != layout { session.teardown() }
        layout = frames
        session.prepare(screens: screens)
        capturer.warmUpTopologyIfPermitted()
    }

    func startCapture(copyOnSelect: Bool) {
        guard capture == nil else { return }
        let screens = NSScreen.screens
        guard let cursor = DisplayGeometry.screenUnderPoint(NSEvent.mouseLocation, in: screens) else { return }
        let interval = ScreenCapturer.poster.beginInterval("HotkeyToFreeze")
        let geometry = DisplayGeometry(screens: screens)
        let desktop = screens.reduce(CGRect.null) { $0.union(geometry.toQuartz($1.frame)) }
        session.begin(geometry: geometry, desktop: desktop, copyOnSelect: copyOnSelect)
        capture = Task(priority: .high) {
            do {
                try await capturer.capture(interval: interval, geometry: geometry, screens: screens, cursor: cursor,
                                           present: session.present, candidates: session.updateWindows)
            } catch {
                if Task.isCancelled { return }
                session.teardown()
                NSApp.presentError(error)
            }
        }
    }

    private func save(_ image: CGImage, name: FileNaming) throws -> Bool {
        let panel = NSSavePanel()
        let defaults = AppConfig.shared.defaults
        let dir = try name.directory(lastPath: defaults.string(forKey: "last_dir")!)
        panel.title = L10n.tr("SAVE_TITLE")
        panel.directoryURL = dir
        panel.canCreateDirectories = true
        panel.allowedContentTypes = [.png]
        panel.isExtensionHidden = false
        panel.nameFieldStringValue = try FileNaming.resolveUniqueFileURL(dir: dir, baseName: name.baseName,
                                                                        ext: "png").lastPathComponent
        let formats = NSPopUpButton(frame: CGRect(x: 0, y: 0, width: 164, height: 30))
        formats.addItems(withTitles: ["PNG", "JPEG"])
        formats.target = panel
        formats.action = #selector(NSSavePanel.changeMicaFormat(_:))
        panel.accessoryView = formats
        guard panel.runModal() == .OK, let url = panel.url else { return false }
        let format: MicaSurface.ImageFormat = formats.indexOfSelectedItem == 0 ? .png : .jpeg(quality: 0.92)
        try MicaSurface.writeImage(image, format: format, to: url)
        defaults.set(url.deletingLastPathComponent().path, forKey: "last_dir")
        return true
    }
}

private extension NSSavePanel {
    @objc func changeMicaFormat(_ sender: NSPopUpButton) {
        let type: UTType = sender.indexOfSelectedItem == 0 ? .png : .jpeg
        let base = (nameFieldStringValue as NSString).deletingPathExtension
        allowedContentTypes = [type]
        nameFieldStringValue = base + "." + type.preferredFilenameExtension!
    }
}
