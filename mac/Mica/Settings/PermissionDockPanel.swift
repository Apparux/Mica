import AppKit

private final class PermissionIcon: NSImageView, NSDraggingSource {
    override func acceptsFirstMouse(for event: NSEvent?) -> Bool { true }

    override func mouseDown(with event: NSEvent) {
        let item = NSDraggingItem(pasteboardWriter: AppBundle.bundleURL as NSURL)
        item.setDraggingFrame(bounds, contents: image)
        beginDraggingSession(with: [item], event: event, source: self)
    }

    func draggingSession(_ session: NSDraggingSession, sourceOperationMaskFor context: NSDraggingContext) -> NSDragOperation {
        .copy
    }
}

@MainActor final class PermissionDockPanel: NSPanel {
    private let permission: GuidePermission
    private let instruction = NSTextField(wrappingLabelWithString: "")
    private var windowID: CGWindowID?
    private var windowDeadline = ContinuousClock.now
    private var clock: Timer?
    private let refresh: () -> Void
    var onClose: (() -> Void)?
    override var canBecomeKey: Bool { true }

    init(_ permission: GuidePermission, refresh: @escaping () -> Void) {
        self.permission = permission
        self.refresh = refresh
        super.init(contentRect: .zero, styleMask: [.borderless, .nonactivatingPanel], backing: .buffered, defer: true)
        isReleasedWhenClosed = false
        hidesOnDeactivate = false
        isFloatingPanel = true
        level = .floating
        isOpaque = false
        backgroundColor = .clear
        animationBehavior = .none
        collectionBehavior = [.canJoinAllSpaces, .fullScreenAuxiliary, .ignoresCycle]
        let title = NSTextField(wrappingLabelWithString: permission.title)
        title.font = .boldSystemFont(ofSize: 13)
        let dismiss = SettingsButton(image: NSImage(systemSymbolName: "xmark.circle.fill", accessibilityDescription: L10n.tr("TR_CLOSE"))!,
                                     target: self, action: #selector(close))
        dismiss.isBordered = false
        dismiss.keyEquivalent = "\u{1b}"
        initialFirstResponder = dismiss
        becomesKeyOnlyIfNeeded = true
        dismiss.setAccessibilityLabel(L10n.tr("TR_CLOSE"))
        title.widthAnchor.constraint(equalToConstant: 146).isActive = true
        let header = NSStackView(views: [title, dismiss])
        header.alignment = .top
        let icon = PermissionIcon(image: NSApp.applicationIconImage)
        icon.imageScaling = .scaleProportionallyUpOrDown
        icon.setAccessibilityLabel(AppBundle.bundleURL.lastPathComponent)
        icon.widthAnchor.constraint(equalToConstant: 64).isActive = true
        icon.heightAnchor.constraint(equalToConstant: 64).isActive = true
        instruction.stringValue = L10n.tr(permission == .microphone ? "MAC_PERM_MIC_GUIDE" : "MAC_PERM_DRAG")
        instruction.widthAnchor.constraint(equalToConstant: 176).isActive = true
        instruction.alignment = .center
        icon.setAccessibilityHelp(instruction.stringValue)
        let stack = NSStackView(views: [header, icon, instruction])
        stack.orientation = .vertical
        stack.alignment = .centerX
        stack.edgeInsets = NSEdgeInsets(top: 14, left: 12, bottom: 16, right: 12)
        stack.setFrameSize(stack.fittingSize)
        setContentSize(stack.frame.size)
        AccessibilityStyle.applyChromeContrast(to: stack, cornerRadius: 18)
        if #available(macOS 26, *) {
            let glass = NSGlassEffectView(frame: stack.bounds)
            glass.cornerRadius = 18
            glass.contentView = stack
            contentView = glass
            return
        }
        let effect = NSVisualEffectView(frame: stack.bounds)
        effect.material = .popover
        effect.state = .active
        effect.wantsLayer = true
        effect.layer?.cornerRadius = 18
        effect.layer?.masksToBounds = true
        effect.addSubview(stack)
        contentView = effect
    }

    deinit {
        clock?.invalidate()
        NSWorkspace.shared.notificationCenter.removeObserver(self)
    }

    static func origin(settings: CGRect, visible: CGRect, size: CGSize) -> CGPoint {
        let right = settings.maxX + 10
        let left = settings.minX - 10 - size.width
        let x = right + size.width <= visible.maxX ? right : min(visible.maxX - size.width, max(visible.minX, left))
        let y = min(visible.maxY, settings.maxY - 78) - size.height
        return CGPoint(x: x, y: max(visible.minY, y))
    }

    func start() {
        NSWorkspace.shared.notificationCenter.addObserver(self, selector: #selector(activated),
            name: NSWorkspace.didActivateApplicationNotification, object: nil)
        if settingsPID != nil { activated() }
    }

    private var settingsPID: pid_t? {
        guard let app = NSWorkspace.shared.frontmostApplication,
              app.bundleIdentifier == "com.apple.systempreferences" else { return nil }
        return app.processIdentifier
    }

    @objc private func activated() {
        guard settingsPID != nil else { return close() }
        guard clock == nil else { return }
        windowDeadline = .now + .seconds(4)
        poll()
        follow()
    }

    private func poll() {
        let timer = Timer(timeInterval: 0.65, repeats: true) { [weak self] _ in
            MainActor.assumeIsolated { self?.follow() }
        }
        timer.tolerance = 0.1
        clock = timer
        RunLoop.main.add(timer, forMode: .common)
    }

    private func follow() {
        guard let pid = settingsPID else { return close() }
        guard !PermissionState.isAppReplaced else {
            refresh()
            return close()
        }
        let options: CGWindowListOption = windowID == nil ? [.optionOnScreenOnly, .excludeDesktopElements] : .optionIncludingWindow
        let windows = CGWindowListCopyWindowInfo(options, windowID ?? kCGNullWindowID) as? [NSDictionary] ?? []
        for info in windows where info[kCGWindowOwnerPID] as? pid_t == pid {
            guard info[kCGWindowLayer] as? Int == 0, info[kCGWindowIsOnscreen] as? Bool == true,
                  let bounds = info[kCGWindowBounds] as? NSDictionary, let rect = CGRect(dictionaryRepresentation: bounds),
                  rect.width >= 480, rect.height >= 300 else { continue }
            windowID = info[kCGWindowNumber] as? CGWindowID
            let screens = NSScreen.screens
            guard !screens.isEmpty else { return }
            let area = DisplayGeometry(screens: screens).toAppKit(rect)
            guard let screen = DisplayGeometry.screenUnderPoint(CGPoint(x: area.midX, y: area.midY), in: screens) else { return }
            setFrameOrigin(Self.origin(settings: area, visible: screen.visibleFrame, size: frame.size))
            if !isVisible { orderFrontRegardless() }
            if permission.allowed { complete() }
            return
        }
        if windowID == nil && .now < windowDeadline { return }
        if windowID == nil { return close() }
        windowID = nil
        orderOut(nil)
    }

    private func complete() {
        refresh()
        instruction.stringValue = L10n.tr("MAC_PERM_STATUS_OK")
        instruction.textColor = .systemGreen
        clock?.invalidate()
        let timer = Timer(timeInterval: 0.8, repeats: false) { [weak self] _ in
            MainActor.assumeIsolated { self?.close() }
        }
        clock = timer
        RunLoop.main.add(timer, forMode: .common)
    }

    #if MICA_SELF_TEST
    var testClock: Timer? { clock }
    var polling: Bool { clock?.isValid == true }
    func testStart() { poll() }
    func testComplete() { complete() }
    #endif

    override func close() {
        NSWorkspace.shared.notificationCenter.removeObserver(self)
        clock?.invalidate()
        clock = nil
        super.close()
        let onClose = self.onClose
        self.onClose = nil
        onClose?()
    }
}
