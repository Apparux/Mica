import AppKit
import Carbon

final class OverlayProbePanel: NSPanel {
    var onEscape: (() -> Void)?
    override var canBecomeKey: Bool { true }
    override func constrainFrameRect(_ frameRect: NSRect, to screen: NSScreen?) -> NSRect { frameRect }

    init(on screen: NSScreen) {
        super.init(contentRect: screen.frame, styleMask: [.borderless, .nonactivatingPanel],
                   backing: .buffered, defer: false)
        isFloatingPanel = true
        hidesOnDeactivate = false
        isOpaque = false
        backgroundColor = .clear
        hasShadow = false
        level = NSWindow.Level(rawValue: Int(CGWindowLevelForKey(.screenSaverWindow)) + 1)
        collectionBehavior = [.canJoinAllSpaces, .fullScreenAuxiliary, .stationary, .ignoresCycle]
        setFrame(screen.frame, display: false)
    }

    override func keyDown(with event: NSEvent) {
        if event.keyCode == kVK_Escape { onEscape?() }
        else { super.keyDown(with: event) }
    }
}

@MainActor enum Probe3 {
    static func start(_ options: Options) throws {
        let log = try options.output("--log", default: "p3.json")
        let runs = try options.positive("--runs", default: 3)
        var records = [[[String: Any]]]()
        var panels = [OverlayProbePanel]()
        func dismiss() {
            for panel in panels { panel.orderOut(nil) }
            panels.removeAll()
            if records.count == runs { NSApp.terminate(nil) }
        }
        try ProbeMain.register(kVK_ANSI_3) {
            if !panels.isEmpty { dismiss(); return }
            var screens = [[String: Any]]()
            for screen in NSScreen.screens {
                let panel = OverlayProbePanel(on: screen)
                panel.onEscape = dismiss
                let view = panel.contentView!
                view.wantsLayer = true
                view.layer?.borderColor = NSColor.red.cgColor
                view.layer?.borderWidth = 2 / screen.backingScaleFactor
                panel.orderFrontRegardless()
                panels.append(panel)

                let safe = screen.safeAreaInsets
                let insets = ["top": safe.top, "left": safe.left, "bottom": safe.bottom, "right": safe.right]
                let notch = screen.auxiliaryTopLeftArea != nil && screen.auxiliaryTopRightArea != nil
                let info = """
                screen.frame \(NSStringFromRect(screen.frame))
                window.frame \(NSStringFromRect(panel.frame))
                safeAreaInsets \(insets)
                notch \(notch)   scale \(screen.backingScaleFactor)   Esc
                """
                let label = NSTextField(labelWithString: info)
                label.font = .monospacedSystemFont(ofSize: 13, weight: .medium)
                label.textColor = .white
                label.backgroundColor = .black
                label.drawsBackground = true
                label.maximumNumberOfLines = 0
                label.sizeToFit()
                label.setFrameOrigin(NSPoint(x: 12, y: view.bounds.height - safe.top - label.frame.height - 12))
                view.addSubview(label)
                screens.append(["id": screen.displayID, "screen.frame": NSStringFromRect(screen.frame),
                                "window.frame": NSStringFromRect(panel.frame), "safeAreaInsets": insets,
                                "notch": notch, "scale": screen.backingScaleFactor])
            }
            let cursor = NSEvent.mouseLocation
            panels.first(where: { $0.frame.contains(cursor) })?.makeKeyAndOrderFront(nil)
            records.append(screens)
            do { try saveJSON(records, to: log) }
            catch { dismiss(); ProbeMain.fail(error) }
        }
    }
}
