import AppKit

@MainActor private final class ShelfTriggerView: NSView {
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
    private var observers = [NSObjectProtocol]()

    var regions: [CGRect] { panels.values.compactMap { $0.contentView?.frameInScreen } }
    var isActive: Bool { !panels.isEmpty }

    init(enabled: @escaping @MainActor () -> Bool, itemCount: @escaping @MainActor () -> Int,
         busy: @escaping @MainActor () -> Bool,
         fullscreen: @escaping @MainActor () -> Bool = { ShelfEdgeTrigger.frontmostIsFullscreen() },
         onEnter: @escaping @MainActor (NSScreen) -> Void) {
        self.enabled = enabled
        self.itemCount = itemCount
        self.busy = busy
        self.fullscreen = fullscreen
        self.onEnter = onEnter
        super.init()
        observers.append(NotificationCenter.default.addObserver(
            forName: NSApplication.didChangeScreenParametersNotification, object: nil, queue: .main
        ) { [weak self] _ in MainActor.assumeIsolated { self?.update() } })
        observers.append(NSWorkspace.shared.notificationCenter.addObserver(
            forName: NSWorkspace.didActivateApplicationNotification, object: nil, queue: .main
        ) { [weak self] _ in MainActor.assumeIsolated { self?.update() } })
        observers.append(NSWorkspace.shared.notificationCenter.addObserver(
            forName: NSWorkspace.activeSpaceDidChangeNotification, object: nil, queue: .main
        ) { [weak self] _ in MainActor.assumeIsolated { self?.update() } })
        update()
    }

    deinit {
        for observer in observers { NotificationCenter.default.removeObserver(observer) }
    }

    func update() {
        guard enabled(), itemCount() > 0, !busy(), !fullscreen() else {
            closePanels()
            return
        }
        let screens = NSScreen.screens
        let activeIDs = Set(screens.map(\.displayID))
        for id in panels.keys.filter({ !activeIDs.contains($0) }) { panels.removeValue(forKey: id)?.close() }
        for screen in screens where panels[screen.displayID] == nil {
            let width = min(180, max(72, screen.visibleFrame.width / 4))
            let height: CGFloat = 5
            let safeTop = max(screen.safeAreaInsets.top, 0)
            let contentTop = min(screen.visibleFrame.maxY, screen.frame.maxY - safeTop)
            let x = min(max(screen.frame.midX - width / 2, screen.visibleFrame.minX + screen.safeAreaInsets.left),
                        screen.visibleFrame.maxX - width - screen.safeAreaInsets.right)
            let frame = CGRect(x: x, y: contentTop - height, width: width, height: height)
            let blockedAreas = [screen.auxiliaryTopLeftArea, screen.auxiliaryTopRightArea]
                .compactMap { $0 }.filter { !$0.isEmpty }
            guard frame.minY >= screen.visibleFrame.minY,
                  !blockedAreas.contains(where: { $0.intersects(frame) }) else { continue }
            let panel = NSPanel(contentRect: frame, styleMask: [.borderless, .nonactivatingPanel],
                                backing: .buffered, defer: false)
            panel.level = .statusBar
            panel.collectionBehavior = [.canJoinAllSpaces, .fullScreenAuxiliary]
            panel.hidesOnDeactivate = false
            panel.isOpaque = false
            panel.backgroundColor = .clear
            panel.hasShadow = false
            panel.animationBehavior = .none
            panel.isReleasedWhenClosed = false
            let view = ShelfTriggerView(frame: CGRect(origin: .zero, size: frame.size))
            view.onEnter = { [weak self] screen in
                guard let self, self.enabled(), self.itemCount() > 0, !self.busy(), !self.fullscreen() else {
                    self?.update()
                    return
                }
                self.onEnter(screen)
            }
            view.wantsLayer = true
            view.layer?.backgroundColor = NSColor.clear.cgColor
            panel.contentView = view
            panels[screen.displayID] = panel
            panel.orderFrontRegardless()
        }
    }

    func close() {
        for observer in observers { NotificationCenter.default.removeObserver(observer) }
        observers.removeAll()
        closePanels()
    }

    private func closePanels() {
        for panel in panels.values { panel.close() }
        panels.removeAll()
    }

    private static func frontmostIsFullscreen() -> Bool {
        guard let pid = NSWorkspace.shared.frontmostApplication?.processIdentifier,
              let windows = CGWindowListCopyWindowInfo([.optionOnScreenOnly, .excludeDesktopElements],
                                                        kCGNullWindowID) as? [NSDictionary] else { return false }
        return windows.contains { window in
            guard window[kCGWindowOwnerPID] as? pid_t == pid, window[kCGWindowLayer] as? Int == 0,
                  let bounds = window[kCGWindowBounds] as? NSDictionary,
                  let rect = CGRect(dictionaryRepresentation: bounds) else { return false }
            return NSScreen.screens.contains { screen in
                guard let number = screen.deviceDescription[NSDeviceDescriptionKey("NSScreenNumber")] as? NSNumber
                else { return false }
                return rect.contains(CGDisplayBounds(number.uint32Value).insetBy(dx: 0.5, dy: 0.5))
            }
        }
    }
}

private extension NSView {
    var frameInScreen: CGRect? {
        guard let window else { return nil }
        return window.convertToScreen(convert(bounds, to: nil))
    }
}
