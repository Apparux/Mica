import AppKit

@MainActor final class ShelfTriggerView: NSView {
    var onEnter: ((NSScreen) -> Void)?
    private var tracking: NSTrackingArea?

    override func updateTrackingAreas() {
        if let tracking { removeTrackingArea(tracking) }
        let area = NSTrackingArea(rect: bounds, options: [.mouseEnteredAndExited, .activeAlways, .inVisibleRect],
                                  owner: self, userInfo: nil)
        addTrackingArea(area)
        tracking = area
        super.updateTrackingAreas()
    }

    override func mouseEntered(with event: NSEvent) {
        guard ShelfEdgeTrigger.acceptsMouseEntry(pressedMouseButtons: NSEvent.pressedMouseButtons) else { return }
        if let screen = window?.screen { onEnter?(screen) }
    }
}

@MainActor final class ShelfEdgeTrigger: NSObject {
    private let enabled: @MainActor () -> Bool
    private let itemCount: @MainActor () -> Int
    private let busy: @MainActor () -> Bool
    private let fullscreen: @MainActor () -> Bool
    private let onEnter: @MainActor (NSScreen) -> Void
    private var panels = [CGDirectDisplayID: NSPanel]()

    var regions: [CGRect] { panels.values.map(\.frame) }
    var isActive: Bool { !panels.isEmpty }
    private var canHover: Bool { enabled() && itemCount() > 0 && !busy() && !fullscreen() }
    static func acceptsMouseEntry(pressedMouseButtons: Int) -> Bool { pressedMouseButtons == 0 }

    init(enabled: @escaping @MainActor () -> Bool, itemCount: @escaping @MainActor () -> Int,
         busy: @escaping @MainActor () -> Bool, fullscreen: @escaping @MainActor () -> Bool,
         onEnter: @escaping @MainActor (NSScreen) -> Void) {
        self.enabled = enabled
        self.itemCount = itemCount
        self.busy = busy
        self.fullscreen = fullscreen
        self.onEnter = onEnter
        super.init()
        NotificationCenter.default.addObserver(self, selector: #selector(update),
            name: NSApplication.didChangeScreenParametersNotification, object: nil)
        let workspace = NSWorkspace.shared.notificationCenter
        workspace.addObserver(self, selector: #selector(update),
            name: NSWorkspace.didActivateApplicationNotification, object: nil)
        workspace.addObserver(self, selector: #selector(update),
            name: NSWorkspace.activeSpaceDidChangeNotification, object: nil)
        update()
    }

    static func region(on screen: NSScreen) -> CGRect? {
        let visible = screen.visibleFrame
        let width = min(180, max(72, visible.width / 4))
        let safeTop = max(screen.safeAreaInsets.top, NSStatusBar.system.thickness)
        let top = min(visible.maxY, screen.frame.maxY - safeTop)
        let frame = CGRect(x: visible.midX - width / 2, y: top - 5, width: width, height: 5)
        let auxiliary = [screen.auxiliaryTopLeftArea, screen.auxiliaryTopRightArea].compactMap { $0 }
        guard visible.contains(frame), !auxiliary.contains(where: { $0.intersects(frame) }) else { return nil }
        return frame
    }

    func acceptsDrop(at point: CGPoint) -> Bool {
        guard let screen = DisplayGeometry.screenUnderPoint(point, in: NSScreen.screens),
              Self.region(on: screen)?.contains(point) == true else { return false }
        return enabled() && !busy() && !fullscreen()
    }

    @objc func update() {
        guard canHover else { return closePanels() }
        let screens = NSScreen.screens
        let activeIDs = Set(screens.map(\.displayID))
        for id in panels.keys.filter({ !activeIDs.contains($0) }) { panels.removeValue(forKey: id)?.close() }
        for screen in screens {
            let id = screen.displayID
            guard let frame = Self.region(on: screen) else {
                panels.removeValue(forKey: id)?.close()
                continue
            }
            if let panel = panels[id] {
                if panel.frame != frame { panel.setFrame(frame, display: true) }
                continue
            }
            let panel = NSPanel(contentRect: frame, styleMask: [.borderless, .nonactivatingPanel],
                                backing: .buffered, defer: false)
            panel.level = .statusBar
            panel.collectionBehavior = [.canJoinAllSpaces]
            panel.hidesOnDeactivate = false
            panel.isOpaque = false
            // WindowServer skips fully transparent pixels during pointer hit testing.
            panel.backgroundColor = NSColor.black.withAlphaComponent(0.01)
            panel.hasShadow = false
            panel.animationBehavior = .none
            panel.isReleasedWhenClosed = false
            let view = ShelfTriggerView(frame: CGRect(origin: .zero, size: frame.size))
            view.onEnter = { [weak self] screen in
                guard let self else { return }
                guard self.canHover else { return self.closePanels() }
                self.onEnter(screen)
            }
            panel.contentView = view
            panels[id] = panel
            panel.orderFrontRegardless()
        }
    }

    func close() {
        NotificationCenter.default.removeObserver(self)
        NSWorkspace.shared.notificationCenter.removeObserver(self)
        closePanels()
    }

    private func closePanels() {
        for panel in panels.values { panel.close() }
        panels.removeAll()
    }
}
