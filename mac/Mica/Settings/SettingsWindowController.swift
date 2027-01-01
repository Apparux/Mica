import AppKit
import Carbon

class SettingsButton: NSButton {
    override var acceptsFirstResponder: Bool { isEnabled }
    override var canBecomeKeyView: Bool { isEnabled && !isHiddenOrHasHiddenAncestor }
    override var focusRingMaskBounds: NSRect { bounds }
    override func drawFocusRingMask() {
        NSBezierPath(roundedRect: bounds, xRadius: bounds.height / 2, yRadius: bounds.height / 2).fill()
    }
}

class SwatchView: NSView {
    deinit { NSWorkspace.shared.notificationCenter.removeObserver(self) }

    final class Item: NSAccessibilityElement {
        private let press: () -> Void
        private weak var host: NSView?
        var rect = CGRect.zero

        init(parent: NSView, label: String, press: @escaping () -> Void) {
            self.press = press
            self.host = parent
            super.init()
            setAccessibilityParent(parent)
            setAccessibilityEnabled(true)
            setAccessibilityRole(.button)
            setAccessibilityLabel(label)
        }

        override func accessibilityFrame() -> NSRect {
            guard let host else { return .zero }
            return NSAccessibility.screenRect(fromView: host, rect: rect)
        }

        override func accessibilityPerformPress() -> Bool {
            guard isAccessibilityEnabled() else { return false }
            press()
            return true
        }
    }

    override var isFlipped: Bool { true }
    override var acceptsFirstResponder: Bool { true }
    override var canBecomeKeyView: Bool { !isHiddenOrHasHiddenAncestor }
    override var focusRingMaskBounds: NSRect { bounds }
    override func drawFocusRingMask() {
        NSBezierPath(roundedRect: bounds, xRadius: 8, yRadius: 8).fill()
    }

    override init(frame: NSRect) {
        super.init(frame: frame)
        focusRingType = .exterior
        setAccessibilityElement(true)
        setAccessibilityRole(.group)
    }

    required init?(coder: NSCoder) { fatalError() }

    override func keyDown(with event: NSEvent) {
        if Int(event.keyCode) == kVK_Tab {
            event.modifierFlags.contains(.shift) ? window?.selectPreviousKeyView(self) : window?.selectNextKeyView(self)
            return
        }
        super.keyDown(with: event)
    }
}

final class SettingsWindow: NSWindow {
    override var canBecomeKey: Bool { true }
    override var canBecomeMain: Bool { true }

    override func performClose(_ sender: Any?) {
        if let sheet = attachedSheet ?? (sheetParent == nil ? nil : self) {
            (sheet.contentView as? AnnotationSettingsView.PaletteEditorView)?.dismissColorPanel()
            sheet.sheetParent?.endSheet(sheet, returnCode: .cancel)
            return
        }
        close()
    }

    override func performKeyEquivalent(with event: NSEvent) -> Bool {
        let flags = event.modifierFlags.intersection([.control, .shift, .command, .option])
        if event.keyCode == kVK_Escape || (flags == .command && event.charactersIgnoringModifiers == "w") {
            performClose(nil)
            return true
        }
        if event.keyCode == kVK_Tab && (flags == .control || flags == [.control, .shift]),
           attachedSheet == nil, let settings = windowController as? SettingsWindowController {
            settings.cycle(backward: flags.contains(.shift))
            return true
        }
        if (event.keyCode == kVK_Return || event.keyCode == kVK_ANSI_KeypadEnter) && firstResponder is SwatchView {
            firstResponder?.keyDown(with: event)
            return true
        }
        return super.performKeyEquivalent(with: event)
    }

    override func cancelOperation(_ sender: Any?) { performClose(sender) }
}

final class SettingsWindowController: NSWindowController, NSWindowDelegate, NSTableViewDataSource, NSTableViewDelegate {
    static let sidebarWidth: CGFloat = 180

    private final class SidebarBackground: NSVisualEffectView {
        deinit { NSWorkspace.shared.notificationCenter.removeObserver(self) }
    }

    private final class SidebarCell: NSTableCellView {
        override func layout() {
            super.layout()
            imageView?.frame = NSRect(x: 0, y: floor(bounds.midY) - 8, width: 16, height: 16)
            guard let label = textField else { return }
            let height = ceil(label.intrinsicContentSize.height)
            label.frame = NSRect(x: 20, y: floor(bounds.midY - height / 2), width: max(0, bounds.width - 22), height: height)
        }
    }

    private final class Sidebar: NSTableView {
        override var canBecomeKeyView: Bool { !isHiddenOrHasHiddenAncestor }
        override func keyDown(with event: NSEvent) {
            if event.keyCode == kVK_UpArrow || event.keyCode == kVK_DownArrow {
                let row = selectedRow + (event.keyCode == kVK_UpArrow ? -1 : 1)
                if (0..<numberOfRows).contains(row) {
                    selectRowIndexes(IndexSet(integer: row), byExtendingSelection: false)
                }
                return
            }
            if event.keyCode == kVK_Tab {
                event.modifierFlags.contains(.shift) ? window?.selectPreviousKeyView(self) : window?.selectNextKeyView(self)
                return
            }
            super.keyDown(with: event)
        }
    }

    enum Tab: String, CaseIterable {
        case general = "TAB_GENERAL"
        case capture = "TAB_CAPTURE"
        case annotation = "TAB_ANNOTATION"
        case toolbar = "MAC_SIDEBAR_TOOLBAR"
        case beautify = "MAC_SIDEBAR_BEAUTIFY"
        case pin = "SC_G_PIN"
        case ocr = "TAB_OCR"
        case record = "P_RECORD"
        case hotkeys = "TAB_HOTKEYS"
        case translate = "TR_TRANSLATE"
        case agent = "TAB_AGENT"

        @MainActor var label: String {
            let text = L10n.tr(rawValue)
            // The shared Chinese tab also includes controls outside the Mac shortcuts page.
            return text == "控制" ? L10n.tr("SHORTCUTS_TITLE").replacingOccurrences(of: "Mica ", with: "") : text
        }

        @MainActor func icon(scale: CGFloat) -> NSImage {
            switch self {
            case .annotation: return ToolbarItem.pen.image(scale: scale)
            case .beautify: return ToolbarItem.beautify.image(scale: scale)
            case .pin: return ToolbarItem.pin.image(scale: scale)
            case .ocr: return ToolbarItem.ocr.image(scale: scale)
            case .record: return ToolbarItem.rec.image(scale: scale)
            case .translate: return ToolbarItem.translatePicture.image(scale: scale)
            case .general: return NSImage(systemSymbolName: "gearshape", accessibilityDescription: nil)!
            case .capture: return NSImage(systemSymbolName: "camera.viewfinder", accessibilityDescription: nil)!
            case .toolbar: return NSImage(systemSymbolName: "rectangle.topthird.inset.filled", accessibilityDescription: nil)!
            case .hotkeys: return NSImage(systemSymbolName: "keyboard", accessibilityDescription: nil)!
            case .agent: return NSImage(systemSymbolName: "terminal", accessibilityDescription: nil)!
            }
        }
    }

    private var tab = Tab.general
    var onClose: (() -> Void)?
    var onClearCaptureHistory: (() -> Void)?
    var onClearPinRecall: (() -> Void)?
    var onCheck: (() -> Void)?
    var updateState = UpdateState.idle {
        didSet { (window?.contentView as? GeneralSettingsView)?.display(updateState) }
    }
    var onRecording: ((Bool) -> Void)?
    var conflict: ((HotkeyAction) -> Bool)?
    var translateStore: TranslateSettingsProviding?

    init() {
        let panel = SettingsWindow(contentRect: .zero, styleMask: [.closable], backing: .buffered, defer: true)
        super.init(window: panel)
        panel.isReleasedWhenClosed = false
        panel.isRestorable = false
        panel.tabbingMode = .disallowed
        panel.autorecalculatesKeyViewLoop = true
        panel.animationBehavior = .none
        panel.delegate = self
        panel.isOpaque = false
        panel.backgroundColor = .clear
        panel.hasShadow = true
        panel.isMovableByWindowBackground = true
    }

    required init?(coder: NSCoder) { fatalError() }

    func present(_ destination: Tab? = nil) {
        let first = !window!.isVisible
        if let destination { tab = destination }
        if first || destination != nil { reload() }
        if first { window!.center() }
        NSApp.activate()
        showWindow(nil)
    }

    func select(_ destination: Tab) {
        tab = destination
        reload()
    }

    func cycle(backward: Bool) {
        let all = Tab.allCases
        let index = all.firstIndex(of: tab)!
        select(all[(index + (backward ? all.count - 1 : 1)) % all.count])
    }

    private func dismissSheet() {
        guard let sheet = window?.attachedSheet else { return }
        (sheet.contentView as? AnnotationSettingsView.PaletteEditorView)?.dismissColorPanel()
        window?.endSheet(sheet, returnCode: .cancel)
    }

    func windowWillClose(_ notification: Notification) {
        NotificationCenter.default.removeObserver(self, name: .micaLanguageDidChange, object: nil)
        dismissSheet()
        window?.makeFirstResponder(nil)
        window?.initialFirstResponder = nil
        sidebar.nextKeyView = nil
        window?.setAccessibilityCloseButton(nil)
        sidebarBackground.removeFromSuperview()
        closeButton.removeFromSuperview()
        window?.contentView = nil
        DrawQueue.sync { DrawQueue.releaseScratch() }
        MemoryReclaim.flushDeferred()
        onClose?()
        // Let AppKit drain the closing window's autoreleased views first.
        DispatchQueue.main.async { MemoryReclaim.flushDeferred() }
    }

    private lazy var closeButton: NSButton = {
        let button = SettingsButton(title: "×", target: window, action: #selector(NSWindow.performClose(_:)))
        button.isBordered = false
        button.translatesAutoresizingMaskIntoConstraints = false
        button.font = .systemFont(ofSize: 12)
        button.wantsLayer = true
        button.layer?.backgroundColor = NSColor.systemRed.cgColor
        button.layer?.cornerRadius = 7
        button.widthAnchor.constraint(equalToConstant: 14).isActive = true
        button.heightAnchor.constraint(equalToConstant: 14).isActive = true
        button.setAccessibilitySubrole(.closeButton)
        return button
    }()
    private(set) lazy var sidebar: NSTableView = {
        let table = Sidebar()
        table.headerView = nil
        table.style = .sourceList
        table.backgroundColor = .clear
        table.rowHeight = 32
        table.intercellSpacing = .zero
        table.allowsEmptySelection = false
        table.allowsColumnReordering = false
        let column = NSTableColumn(identifier: NSUserInterfaceItemIdentifier("settings"))
        column.resizingMask = .autoresizingMask
        table.addTableColumn(column)
        table.dataSource = self
        table.delegate = self
        return table
    }()

    private lazy var sidebarBackground: NSVisualEffectView = {
        let background = SidebarBackground()
        background.material = .sidebar
        background.state = .active
        background.blendingMode = .withinWindow
        background.translatesAutoresizingMaskIntoConstraints = false
        AccessibilityStyle.applyChromeContrast(to: background, cornerRadius: 10)
        let scroll = NSScrollView()
        scroll.translatesAutoresizingMaskIntoConstraints = false
        scroll.drawsBackground = false
        scroll.documentView = sidebar
        background.addSubview(scroll)
        NSLayoutConstraint.activate([
            background.widthAnchor.constraint(equalToConstant: Self.sidebarWidth),
            scroll.leadingAnchor.constraint(equalTo: background.leadingAnchor),
            scroll.trailingAnchor.constraint(equalTo: background.trailingAnchor),
            scroll.topAnchor.constraint(equalTo: background.topAnchor, constant: 42),
            scroll.bottomAnchor.constraint(equalTo: background.bottomAnchor, constant: -10),
            scroll.heightAnchor.constraint(greaterThanOrEqualToConstant: CGFloat(Tab.allCases.count) * sidebar.rowHeight + 16)
        ])
        return background
    }()

    func numberOfRows(in tableView: NSTableView) -> Int { Tab.allCases.count }

    func tableView(_ tableView: NSTableView, viewFor tableColumn: NSTableColumn?, row: Int) -> NSView? {
        let destination = Tab.allCases[row]
        let cell = SidebarCell()
        let icon = NSImageView(image: destination.icon(scale: tableView.window?.backingScaleFactor ?? 2))
        icon.imageScaling = .scaleProportionallyDown
        let label = NSTextField(labelWithString: destination.label)
        label.font = .systemFont(ofSize: 12)
        cell.addSubview(icon)
        cell.addSubview(label)
        cell.imageView = icon
        cell.textField = label
        cell.setAccessibilityLabel(destination.label)
        return cell
    }

    func tableViewSelectionDidChange(_ notification: Notification) {
        let row = (notification.object as! NSTableView).selectedRow
        if row >= 0 && tab != Tab.allCases[row] { select(Tab.allCases[row]) }
    }

    @objc private func localize() {
        sidebar.reloadData()
        reload()
    }

    private func reload() {
        let panel = window!
        dismissSheet()
        panel.makeFirstResponder(nil)
        let page: SettingsPage
        switch tab {
        case .general:
            let general = GeneralSettingsView()
            general.onCheck = onCheck
            general.display(updateState)
            page = general
        case .capture:
            let capture = CaptureSettingsView()
            capture.onClearHistory = onClearCaptureHistory
            page = capture
        case .annotation: page = AnnotationSettingsView()
        case .toolbar:
            let toolbar = ToolbarSettingsView()
            toolbar.onRecording = onRecording
            page = toolbar
        case .beautify: page = BeautifySettingsView()
        case .pin:
            let pin = PinSettingsView()
            pin.onClearRecall = onClearPinRecall
            page = pin
        case .ocr: page = OcrSettingsView()
        case .record:
            let recording = RecordSettingsView()
            recording.onHotkeys = { [weak self] in self?.select(.hotkeys) }
            page = recording
        case .hotkeys:
            let keys = HotkeysSettingsView()
            keys.onRecording = onRecording
            keys.conflict = conflict
            keys.refresh()
            page = keys
        case .agent: page = AgentSettingsView()
        case .translate:
            page = TranslateSettingsView(store: translateStore) { [weak self] in self?.select(.hotkeys) }
        }
        page.finish()
        if sidebarBackground.superview == nil {
            NotificationCenter.default.addObserver(self, selector: #selector(localize),
                                                   name: .micaLanguageDidChange, object: nil)
            sidebar.reloadData()
        }
        sidebarBackground.removeFromSuperview()
        closeButton.removeFromSuperview()
        page.addSubview(sidebarBackground)
        page.addSubview(closeButton)
        NSLayoutConstraint.activate([
            sidebarBackground.topAnchor.constraint(equalTo: page.topAnchor),
            sidebarBackground.bottomAnchor.constraint(equalTo: page.bottomAnchor),
            sidebarBackground.leadingAnchor.constraint(equalTo: page.leadingAnchor),
            closeButton.topAnchor.constraint(equalTo: page.topAnchor, constant: 15),
            closeButton.leadingAnchor.constraint(equalTo: page.leadingAnchor, constant: 18)
        ])
        sidebar.setAccessibilityLabel(L10n.tr("M_SETTINGS"))
        sidebar.selectRowIndexes(IndexSet(integer: Tab.allCases.firstIndex(of: tab)!), byExtendingSelection: false)
        closeButton.setAccessibilityLabel(L10n.tr("TR_CLOSE"))
        panel.setAccessibilityCloseButton(closeButton)
        panel.title = tab.label
        panel.contentView = page
        panel.setContentSize(page.fittingSize)
        panel.layoutIfNeeded()
        let order: [NSView] = [closeButton, sidebar] + page.focusControls
        panel.recalculateKeyViewLoop()
        for (item, next) in zip(order, Array(order.dropFirst()) + [closeButton]) { item.nextKeyView = next }
        panel.initialFirstResponder = sidebar
        panel.makeFirstResponder(panel.initialFirstResponder)
    }
}

class SettingsPage: NSStackView {
    let config = AppConfig.shared
    let rowWidth: CGFloat = 536

    init() {
        super.init(frame: .zero)
        orientation = .vertical
        alignment = .leading
        spacing = 14
        edgeInsets = NSEdgeInsets(top: 22, left: SettingsWindowController.sidebarWidth + 22, bottom: 20, right: 22)
        wantsLayer = true
        layer?.cornerRadius = 15
        layer?.masksToBounds = true
        AccessibilityStyle.observe(self, #selector(refreshContrast))
    }

    deinit { NSWorkspace.shared.notificationCenter.removeObserver(self) }

    @objc private func refreshContrast() {
        for control in focusControls where control is NSButton { control.needsDisplay = true }
    }

    override var mouseDownCanMoveWindow: Bool { true }
    override var wantsUpdateLayer: Bool { true }

    override func updateLayer() {
        layer?.backgroundColor = NSColor.windowBackgroundColor.cgColor
    }

    required init?(coder: NSCoder) { fatalError() }

    func title(_ key: String) -> String {
        L10n.tr(key).trimmingCharacters(in: CharacterSet(charactersIn: " :："))
    }

    var focusControls: [NSView] {
        func controls(_ view: NSView) -> [NSView] {
            if let stack = view as? NSStackView { return stack.arrangedSubviews.flatMap(controls) }
            if let scroll = view as? NSScrollView, let table = scroll.documentView as? NSTableView { return [table] }
            if let scroll = view as? NSScrollView, let text = scroll.documentView as? NSTextView { return [text] }
            if let button = view as? NSButton, button.refusesFirstResponder { return [] }
            if let field = view as? NSTextField {
                return field.isEditable || field.acceptsFirstResponder ? [field] : []
            }
            if view is NSButton || view is NSSlider || view is SwatchView ||
               (view is NSControl && view.acceptsFirstResponder) || view is NSTextView { return [view] }
            return []
        }
        return controls(self)
    }

    func row(_ leading: NSView, _ trailing: NSView...) {
        for item in trailing {
            if let label = leading as? NSTextField, item is NSPopUpButton || item is NSTextField {
                item.setAccessibilityTitleUIElement(label)
            }
            if let check = leading as? NSButton, item is NSPopUpButton {
                item.setAccessibilityLabel(check.title)
            }
        }
        let line = NSStackView(views: [leading, NSView()] + trailing)
        line.alignment = .centerY
        line.widthAnchor.constraint(equalToConstant: rowWidth).isActive = true
        addArrangedSubview(line)
    }

    func separator() {
        let line = NSBox()
        line.boxType = .separator
        line.widthAnchor.constraint(equalToConstant: rowWidth).isActive = true
        addArrangedSubview(line)
    }

    func popup(_ items: [String], selected: Int, action: Selector) -> NSPopUpButton {
        let button = SettingsPopup()
        button.focusRingType = .exterior
        button.isBordered = false
        button.alignment = .right
        button.addItems(withTitles: items)
        button.selectItem(at: selected)
        button.target = self
        button.action = action
        return button
    }

    func actionButton(_ title: String, action: Selector) -> NSButton {
        let button = ActionButton(title: title, target: self, action: action)
        button.focusRingType = .exterior
        button.isBordered = false
        return button
    }

    // Keep AppKit's tracking, keyboard and accessibility behavior without caching themed bitmaps.
    class ActionButton: SettingsButton {
        override var intrinsicContentSize: NSSize {
            let size = (title as NSString).size(withAttributes: [.font: font!])
            return NSSize(width: ceil(size.width) + 24, height: ceil(size.height) + 8)
        }

        override func draw(_ dirtyRect: NSRect) {
            let rect = bounds.insetBy(dx: 0.5, dy: 0.5)
            let outline = NSBezierPath(roundedRect: rect, xRadius: rect.height / 2, yRadius: rect.height / 2)
            if isHighlighted {
                NSColor.controlAccentColor.withAlphaComponent(0.18).setFill()
                outline.fill()
            }
            let edge = AccessibilityStyle.increaseContrast ? NSColor.labelColor : .separatorColor
            outline.lineWidth = AccessibilityStyle.increaseContrast ? 2 : 1
            (isHighlighted ? NSColor.controlAccentColor : edge).setStroke()
            outline.stroke()
            let color = isEnabled ? (contentTintColor ?? .labelColor) : .disabledControlTextColor
            let attributes: [NSAttributedString.Key: Any] = [.font: font!, .foregroundColor: color]
            let text = title as NSString
            let size = text.size(withAttributes: attributes)
            text.draw(at: NSPoint(x: floor(bounds.midX - size.width / 2), y: floor(bounds.midY - size.height / 2)),
                      withAttributes: attributes)
        }
    }

    private final class SettingsPopup: NSPopUpButton {
        override var intrinsicContentSize: NSSize {
            let size = super.intrinsicContentSize
            let longest = itemTitles.map { ($0 as NSString).size(withAttributes: [.font: font!]).width }.max() ?? 0
            return NSSize(width: max(size.width, ceil(longest) + 22), height: size.height)
        }

        override var acceptsFirstResponder: Bool { isEnabled }
        override var canBecomeKeyView: Bool { isEnabled && !isHiddenOrHasHiddenAncestor }
        override var focusRingMaskBounds: NSRect { bounds }
        override func drawFocusRingMask() {
            NSBezierPath(roundedRect: bounds, xRadius: 5, yRadius: 5).fill()
        }

        override func draw(_ dirtyRect: NSRect) {
            let text = title as NSString
            let color = isEnabled ? NSColor.labelColor : NSColor.disabledControlTextColor
            let attributes: [NSAttributedString.Key: Any] = [.font: font!, .foregroundColor: color]
            let size = text.size(withAttributes: attributes)
            let x = bounds.width - 13
            let y = floor(bounds.midY)
            let origin = CGPoint(x: max(0, x - size.width - 5), y: floor(y - size.height / 2))
            text.draw(at: origin, withAttributes: attributes)

            let arrow = NSBezierPath()
            arrow.lineWidth = AccessibilityStyle.increaseContrast ? 2 : 1.5
            arrow.lineCapStyle = .round
            arrow.lineJoinStyle = .round
            arrow.move(to: CGPoint(x: x, y: y - 2))
            arrow.line(to: CGPoint(x: x + 3.5, y: y + 1.5))
            arrow.line(to: CGPoint(x: x + 7, y: y - 2))
            color.setStroke()
            arrow.stroke()
        }
    }

    private final class Checkbox: SettingsButton {
        override var intrinsicContentSize: NSSize {
            let size = (title as NSString).size(withAttributes: [.font: font!])
            return NSSize(width: ceil(size.width) + 20, height: max(18, ceil(size.height)))
        }

        override var focusRingMaskBounds: NSRect { NSRect(x: 1, y: floor(bounds.midY) - 7, width: 14, height: 14) }
        override func drawFocusRingMask() {
            NSBezierPath(roundedRect: focusRingMaskBounds, xRadius: 3, yRadius: 3).fill()
        }
        override func draw(_ dirtyRect: NSRect) {
            let box = focusRingMaskBounds
            let shape = NSBezierPath(roundedRect: box, xRadius: 3, yRadius: 3)
            if state == .on {
                (isEnabled ? NSColor.controlAccentColor : .disabledControlTextColor).setFill()
                shape.fill()
                let check = NSBezierPath()
                check.lineWidth = 1.7
                check.lineCapStyle = .round
                check.lineJoinStyle = .round
                check.move(to: CGPoint(x: box.minX + 3.5, y: box.midY))
                check.line(to: CGPoint(x: box.minX + 6, y: box.maxY - 4))
                check.line(to: CGPoint(x: box.maxX - 3, y: box.minY + 3.5))
                NSColor.white.setStroke()
                check.stroke()
            }
            if state == .off {
                shape.lineWidth = AccessibilityStyle.increaseContrast ? 2 : 1
                (AccessibilityStyle.increaseContrast ? NSColor.labelColor : .secondaryLabelColor).setStroke()
                shape.stroke()
            }
            if isHighlighted {
                NSColor.black.withAlphaComponent(0.18).setFill()
                shape.fill()
            }
            let origin = CGPoint(x: 20, y: floor(bounds.midY) - 8)
            let color = isEnabled ? NSColor.labelColor : NSColor.disabledControlTextColor
            (title as NSString).draw(at: origin, withAttributes: [.font: font!, .foregroundColor: color])
        }
    }

    func option(_ title: String, action: Selector?) -> NSButton {
        let button = Checkbox(checkboxWithTitle: title, target: self, action: action)
        button.focusRingType = .exterior
        button.setAccessibilityLabel(title)
        return button
    }

    func finish() {
        separator()
        let reset = SettingsButton(title: L10n.tr("DEFAULTS"), target: self, action: #selector(resetPage))
        reset.isBordered = false
        reset.contentTintColor = .linkColor
        addArrangedSubview(reset)
    }

    @objc func resetPage() { fatalError() }
}
