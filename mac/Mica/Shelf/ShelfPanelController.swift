import AppKit

@MainActor private final class ShelfCardView: NSView, NSDraggingSource {
    private let item: ShelfItem
    private let image: NSImage
    private let click: () -> Void
    private let restore: () -> Void
    private let remove: (TimeInterval) -> Void
    private let preview: (Bool) -> Void
    private let presentMenuOrModal: (Bool) -> Void
    private var start = CGPoint.zero
    private var dragged = false
    private var tracking: NSTrackingArea?

    init(item: ShelfItem, image: NSImage, click: @escaping () -> Void, restore: @escaping () -> Void,
         remove: @escaping (TimeInterval) -> Void, preview: @escaping (Bool) -> Void,
         presentMenuOrModal: @escaping (Bool) -> Void) {
        self.item = item
        self.image = image
        self.click = click
        self.restore = restore
        self.remove = remove
        self.preview = preview
        self.presentMenuOrModal = presentMenuOrModal
        super.init(frame: CGRect(x: 0, y: 0, width: 92, height: 86))
        wantsLayer = true
        layer?.cornerRadius = 9
        layer?.borderWidth = 1
        layer?.borderColor = NSColor.separatorColor.cgColor
        let view = NSImageView(frame: bounds.insetBy(dx: 4, dy: 4))
        view.image = image
        view.imageScaling = .scaleProportionallyUpOrDown
        view.setAccessibilityLabel(L10n.tr("SH_UNPIN"))
        addSubview(view)
        let restoreButton = NSButton(image: NSImage(systemSymbolName: "pin.fill", accessibilityDescription: L10n.tr("SH_UNPIN"))!,
                                     target: self, action: #selector(restoreAction))
        restoreButton.isBordered = false
        restoreButton.frame = CGRect(x: bounds.maxX - 28, y: bounds.maxY - 28, width: 24, height: 24)
        restoreButton.toolTip = L10n.tr("SH_UNPIN")
        restoreButton.setAccessibilityLabel(L10n.tr("SH_UNPIN"))
        restoreButton.isHidden = true
        addSubview(restoreButton)
        let removeButton = NSButton(image: NSImage(systemSymbolName: "xmark.circle.fill", accessibilityDescription: L10n.tr("SH_REMOVE"))!,
                                    target: self, action: #selector(removeAction))
        removeButton.isBordered = false
        removeButton.frame = CGRect(x: bounds.maxX - 28, y: 4, width: 24, height: 24)
        removeButton.toolTip = L10n.tr("SH_REMOVE")
        removeButton.setAccessibilityLabel(L10n.tr("SH_REMOVE"))
        removeButton.isHidden = true
        addSubview(removeButton)
        setAccessibilityElement(true)
        setAccessibilityRole(.button)
        setAccessibilityLabel(L10n.tr("SH_COPY"))
        toolTip = item.url.lastPathComponent
    }

    required init?(coder: NSCoder) { nil }

    override func hitTest(_ point: NSPoint) -> NSView? {
        let hit = super.hitTest(point)
        return hit is NSImageView ? self : hit
    }

    override func acceptsFirstMouse(for event: NSEvent?) -> Bool { true }

    override func updateTrackingAreas() {
        if let tracking { removeTrackingArea(tracking) }
        let area = NSTrackingArea(rect: bounds, options: [.mouseEnteredAndExited, .activeAlways, .inVisibleRect],
                                  owner: self, userInfo: nil)
        addTrackingArea(area)
        tracking = area
        super.updateTrackingAreas()
    }

    override func mouseEntered(with event: NSEvent) {
        subviews.compactMap { $0 as? NSButton }.forEach { $0.isHidden = false }
        preview(true)
    }
    override func mouseExited(with event: NSEvent) {
        subviews.compactMap { $0 as? NSButton }.forEach { $0.isHidden = true }
        preview(false)
    }

    override func mouseDown(with event: NSEvent) {
        start = event.locationInWindow
        dragged = false
        if event.clickCount == 2 { restore() }
    }

    override func mouseDragged(with event: NSEvent) {
        guard !dragged, hypot(event.locationInWindow.x - start.x, event.locationInWindow.y - start.y) >= 4 else { return }
        dragged = true
        let draggingItem = NSDraggingItem(pasteboardWriter: item.url as NSURL)
        draggingItem.setDraggingFrame(bounds, contents: image)
        beginDraggingSession(with: [draggingItem], event: event, source: self)
    }

    override func mouseUp(with event: NSEvent) {
        if !dragged && event.clickCount == 1 { click() }
    }

    override func rightMouseDown(with event: NSEvent) {
        presentMenuOrModal(true)
        defer { presentMenuOrModal(false) }
        let menu = NSMenu()
        func add(_ key: String, _ action: Selector) {
            let entry = menu.addItem(withTitle: L10n.tr(key), action: action, keyEquivalent: "")
            entry.target = self
        }
        add("SH_UNPIN", #selector(restoreAction))
        add("SH_COPY", #selector(copyAction))
        add("SH_SAVE", #selector(saveAction))
        add("SH_OCR", #selector(ocrAction))
        menu.addItem(.separator())
        add("SH_REMOVE", #selector(removeAction))
        NSMenu.popUpContextMenu(menu, with: event, for: self)
    }

    @objc private func restoreAction() { restore() }
    @objc private func copyAction() { click() }
    @objc private func saveAction() {
        guard let cgImage = cgImage else { return }
        let panel = NSSavePanel()
        panel.allowedContentTypes = [.png]
        panel.nameFieldStringValue = item.url.lastPathComponent
        presentMenuOrModal(true)
        defer { presentMenuOrModal(false) }
        if panel.runModal() == .OK, let url = panel.url {
            do { try MicaSurface.writeImage(cgImage, format: .png, to: url) }
            catch { NSApp.presentError(error) }
        }
    }
    @objc private func ocrAction() { preview(false); onOCR?() }
    @objc private func removeAction() { remove(0) }

    var onOCR: (() -> Void)?

    private var cgImage: CGImage? {
        guard let original = NSImage(contentsOf: item.url) else { return nil }
        var rect = CGRect(origin: .zero, size: original.size)
        return original.cgImage(forProposedRect: &rect, context: nil, hints: nil)
    }

    func draggingSession(_ session: NSDraggingSession, sourceOperationMaskFor context: NSDraggingContext) -> NSDragOperation {
        .copy
    }

    func ignoreModifierKeys(for session: NSDraggingSession) -> Bool { true }

    func draggingSession(_ session: NSDraggingSession, endedAt screenPoint: NSPoint, operation: NSDragOperation) {
        if operation != [] { remove(30) }
    }
}

@MainActor final class ShelfPanelController: NSObject, ShelfControlling {
    private let config: ShelfConfig
    private let store: ShelfStore
    private let isBusy: @MainActor () -> Bool
    private let fullscreen: @MainActor () -> Bool
    private lazy var trigger = ShelfEdgeTrigger(enabled: { [config] in config.enabled }, itemCount: { [store] in store.count },
                                                busy: isBusy, fullscreen: fullscreen,
                                                onEnter: { [weak self] in self?.show(on: $0, fromTrigger: true) })
    private let onPinImage: (CGImage) -> Bool
    private let onOCRImage: (CGImage) -> Void
    private(set) var panel: NSPanel?
    private(set) var previewPanel: NSPanel?
    private(set) weak var cards: NSView?
    private var globalMonitor: Any?
    private var localMonitor: Any?
    private var releaseWork: DispatchWorkItem?
    private var generation = 0
    private var enteredPanel = false
    var isPresentingMenuOrModal = false
    var pasteboard: NSPasteboard?

    var itemCount: Int { store.count }
    var isVisible: Bool { panel?.isVisible == true }
    var triggerRegions: [CGRect] { trigger.regions }
    var triggerIsActive: Bool { trigger.isActive }

    init(config: ShelfConfig, store: ShelfStore, isBusy: @escaping @MainActor () -> Bool,
         fullscreen: @escaping @MainActor () -> Bool,
         onPinImage: @escaping (CGImage) -> Bool, onOCRImage: @escaping (CGImage) -> Void) {
        self.config = config
        self.store = store
        self.isBusy = isBusy
        self.fullscreen = fullscreen
        self.onPinImage = onPinImage
        self.onOCRImage = onOCRImage
        super.init()
        NotificationCenter.default.addObserver(self, selector: #selector(directoryChanged),
                                               name: .micaConfigDidChange, object: nil)
    }

    @objc private func directoryChanged(_ note: Notification) {
        guard note.userInfo?["key"] as? String == "save_dir" else { return }
        store.reload()
        updateCards()
        trigger.update()
    }

    func addClipboardImage() -> Bool {
        guard config.enabled, let decoded = MicaSurface.decodePasteboardImage(from: pasteboard ?? .general),
              let image = MicaSurface.makeCGImage(from: decoded.img, colorSpace: decoded.colorSpace) else { return false }
        return add(image, reveal: true)
    }

    @discardableResult
    func add(_ image: CGImage, reveal: Bool) -> Bool {
        guard config.enabled, store.add(image) != nil else { return false }
        trigger.update()
        if reveal { show() }
        if !reveal && isVisible { updateCards() }
        return true
    }

    func toggle() {
        if isVisible { return hide() }
        show()
    }

    func updateTrigger() {
        trigger.update()
        if isVisible && (!config.enabled || isBusy()) { hide() }
    }

    func updateMaximum() {
        store.updateMaximum()
        updateCards()
        trigger.update()
    }

    func dropPin(_ image: CGImage, at point: CGPoint) -> Bool {
        guard trigger.acceptsDrop(at: point) else { return false }
        return add(image, reveal: true)
    }

    func close() {
        NotificationCenter.default.removeObserver(self)
        generation += 1
        releaseWork?.cancel()
        releaseWork = nil
        removeMonitors()
        previewPanel?.close()
        previewPanel = nil
        panel?.close()
        panel = nil
        store.releaseThumbnails()
        trigger.close()
    }

    private func show() {
        guard config.enabled,
              let screen = DisplayGeometry.screenUnderPoint(NSEvent.mouseLocation, in: NSScreen.screens)
                ?? NSScreen.main ?? NSScreen.screens.first else { return }
        show(on: screen)
    }

    private func show(on screen: NSScreen, fromTrigger: Bool = false) {
        guard config.enabled, !isBusy() else { return }
        removeMonitors()
        generation += 1
        releaseWork?.cancel()
        releaseWork = nil
        enteredPanel = fromTrigger
        rebuildPanel(on: screen)
        panel?.orderFrontRegardless()
        installMonitors()
    }

    private func rebuildPanel(on screen: NSScreen) {
        let width = min(720, max(360, screen.visibleFrame.width - 36))
        let height: CGFloat = 138
        let top = ShelfEdgeTrigger.region(on: screen)?.minY ?? screen.visibleFrame.maxY
        let frame = CGRect(x: screen.visibleFrame.midX - width / 2,
                           y: top - height, width: width, height: height)
        if panel == nil {
            let window = NSPanel(contentRect: frame, styleMask: [.borderless, .nonactivatingPanel],
                                 backing: .buffered, defer: false)
            window.level = .floating
            window.collectionBehavior = [.canJoinAllSpaces, .fullScreenAuxiliary]
            window.hidesOnDeactivate = false
            window.isOpaque = false
            window.backgroundColor = .clear
            window.animationBehavior = AccessibilityStyle.reduceMotion ? .none : .utilityWindow
            window.isReleasedWhenClosed = false
            panel = window
        }
        panel?.contentView = makeContent(width: width, height: height)
        panel?.setFrame(frame, display: true)
        updateCards()
    }

    private func makeContent(width: CGFloat, height: CGFloat) -> NSView {
        let background = NSView(frame: CGRect(x: 0, y: 0, width: width, height: height))
        AccessibilityStyle.applyChromeContrast(to: background, cornerRadius: 14)
        let title = NSTextField(labelWithString: L10n.tr("P_SHELF_HEAD"))
        title.font = .systemFont(ofSize: 13, weight: .semibold)
        title.frame = CGRect(x: 16, y: height - 28, width: width - 160, height: 18)
        background.addSubview(title)
        let folder = shelfButton("folder", "SH_OPEN_DIR", #selector(openDirectory))
        folder.frame = CGRect(x: width - 100, y: height - 34, width: 34, height: 26)
        folder.target = self
        background.addSubview(folder)
        let clear = shelfButton("trash", "SH_CLEAR_ALL", #selector(clearAll))
        clear.frame = CGRect(x: width - 56, y: height - 34, width: 40, height: 26)
        clear.target = self
        background.addSubview(clear)
        let scroll = NSScrollView(frame: CGRect(x: 12, y: 10, width: width - 24, height: height - 48))
        scroll.drawsBackground = false
        scroll.hasHorizontalScroller = true
        scroll.hasVerticalScroller = false
        scroll.autohidesScrollers = true
        background.addSubview(scroll)
        let row = NSView(frame: CGRect(x: 0, y: 0, width: 1, height: 88))
        row.identifier = NSUserInterfaceItemIdentifier("shelf-cards")
        scroll.documentView = row
        cards = row
        if #available(macOS 26.0, *) {
            let glass = NSGlassEffectView(frame: background.bounds)
            glass.cornerRadius = 14
            glass.contentView = background
            return glass
        }
        let effect = NSVisualEffectView(frame: background.bounds)
        effect.material = .popover
        effect.state = .active
        effect.wantsLayer = true
        effect.layer?.cornerRadius = 14
        effect.layer?.masksToBounds = true
        effect.addSubview(background)
        return effect
    }

    private func shelfButton(_ symbol: String, _ key: String, _ action: Selector) -> NSButton {
        let button = NSButton(image: NSImage(systemSymbolName: symbol, accessibilityDescription: L10n.tr(key))!,
                              target: self, action: action)
        button.isBordered = false
        button.toolTip = L10n.tr(key)
        button.setAccessibilityLabel(L10n.tr(key))
        return button
    }

    private func updateCards() {
        guard let row = cards, let scroll = row.enclosingScrollView else { return }
        hidePreview()
        row.subviews.forEach { $0.removeFromSuperview() }
        var x: CGFloat = 0
        for item in store.items {
            guard let image = store.thumbnail(for: item) else { continue }
            let card = ShelfCardView(item: item, image: image, click: { [weak self] in self?.copy(item) },
                                     restore: { [weak self] in self?.restoreItem(item) },
                                     remove: { [weak self] delay in self?.remove(item, after: delay) },
                                     preview: { [weak self] visible in
                                         visible ? self?.showPreview(item) : self?.hidePreview()
                                     }, presentMenuOrModal: { [weak self] presenting in
                                         self?.isPresentingMenuOrModal = presenting
                                     })
            card.onOCR = { [weak self] in self?.recognizeItem(item) }
            card.frame.origin.x = x
            row.addSubview(card)
            x += card.frame.width + 8
        }
        if store.items.isEmpty {
            let empty = NSTextField(labelWithString: L10n.tr("SH_EMPTY"))
            empty.textColor = .secondaryLabelColor
            empty.frame = CGRect(x: 8, y: 34, width: 480, height: 20)
            row.addSubview(empty)
            x = 496
        }
        row.setFrameSize(CGSize(width: max(scroll.contentSize.width, x), height: 88))
    }

    private func copy(_ item: ShelfItem) {
        guard let image = store.image(for: item) else { return }
        let board = pasteboard ?? .general
        board.clearContents()
        guard board.writeObjects([image]) else { return }
        trigger.update()
    }

    func restoreItem(_ item: ShelfItem) {
        guard let image = store.image(for: item)?.cgImage(forProposedRect: nil, context: nil, hints: nil),
              onPinImage(image) else { return }
        remove(item)
    }

    func recognizeItem(_ item: ShelfItem) {
        guard let image = store.image(for: item)?.cgImage(forProposedRect: nil, context: nil, hints: nil) else { return }
        onOCRImage(image)
    }

    private func remove(_ item: ShelfItem, after delay: TimeInterval = 0) {
        store.remove(item, after: delay)
        updateCards()
        trigger.update()
        if store.count == 0 { hide() }
    }

    private func showPreview(_ item: ShelfItem) {
        guard let image = store.image(for: item), let panel, let screen = panel.screen else { return }
        let size = CGSize(width: min(360, image.size.width), height: min(260, image.size.height))
        let frame = CGRect(x: min(NSEvent.mouseLocation.x + 16, screen.visibleFrame.maxX - size.width - 12),
                           y: max(screen.visibleFrame.minY, panel.frame.minY - size.height - 8),
                           width: size.width, height: size.height)
        previewPanel?.close()
        let preview = NSPanel(contentRect: frame, styleMask: [.borderless, .nonactivatingPanel],
                              backing: .buffered, defer: false)
        preview.level = .floating
        preview.collectionBehavior = [.canJoinAllSpaces, .fullScreenAuxiliary]
        preview.ignoresMouseEvents = true
        preview.isOpaque = false
        preview.backgroundColor = .clear
        preview.hasShadow = true
        preview.animationBehavior = .none
        let view = NSImageView(frame: CGRect(origin: .zero, size: frame.size))
        view.image = image
        view.imageScaling = .scaleProportionallyUpOrDown
        preview.contentView = view
        previewPanel = preview
        preview.orderFrontRegardless()
    }

    private func hidePreview() {
        previewPanel?.close()
        previewPanel = nil
    }

    private func installMonitors() {
        guard globalMonitor == nil else { return }
        let generation = self.generation
        globalMonitor = NSEvent.addGlobalMonitorForEvents(matching: [.mouseMoved, .leftMouseDown, .rightMouseDown]) {
            [weak self] event in
            MainActor.assumeIsolated {
                guard let self, self.generation == generation else { return }
                self.dismissIfOutside(event.type, at: NSEvent.mouseLocation)
            }
        }
        localMonitor = NSEvent.addLocalMonitorForEvents(matching: [.mouseMoved, .leftMouseDown, .rightMouseDown]) {
            [weak self] event in
            if self?.generation == generation {
                MainActor.assumeIsolated {
                    self?.dismissIfOutside(event.type,
                        at: event.window?.convertPoint(toScreen: event.locationInWindow) ?? NSEvent.mouseLocation)
                }
            }
            return event
        }
    }

    private func removeMonitors() {
        if let globalMonitor { NSEvent.removeMonitor(globalMonitor) }
        if let localMonitor { NSEvent.removeMonitor(localMonitor) }
        globalMonitor = nil
        localMonitor = nil
    }

    func dismissIfOutside(_ eventType: NSEvent.EventType, at point: CGPoint) {
        guard let panel, panel.isVisible, !isPresentingMenuOrModal else { return }
        if panel.frame.contains(point) || trigger.regions.contains(where: { $0.contains(point) }) {
            enteredPanel = true
            return
        }
        guard enteredPanel || eventType == .leftMouseDown || eventType == .rightMouseDown else { return }
        hide()
    }

    private func hide() {
        enteredPanel = false
        panel?.orderOut(nil)
        hidePreview()
        removeMonitors()
        let generation = self.generation
        releaseWork?.cancel()
        let work = DispatchWorkItem { [weak self] in
            guard let self, self.generation == generation, self.panel?.isVisible != true else { return }
            self.panel?.contentView = nil
            self.cards = nil
            self.panel?.close()
            self.panel = nil
            self.store.releaseThumbnails()
            self.releaseWork = nil
        }
        releaseWork = work
        DispatchQueue.main.asyncAfter(deadline: .now() + .seconds(20), execute: work)
    }

    @objc private func openDirectory() { store.openDirectory() }
    @objc private func clearAll() {
        store.clear()
        updateCards()
        trigger.update()
    }
}
