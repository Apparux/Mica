import AppKit

private final class SettingsWindow: NSWindow {
    override var canBecomeKey: Bool { true }
    override var canBecomeMain: Bool { true }

    override func performClose(_ sender: Any?) {
        if attachedSheet == nil { close() }
    }

    override func performKeyEquivalent(with event: NSEvent) -> Bool {
        if event.modifierFlags.intersection(.deviceIndependentFlagsMask) == .command,
           event.charactersIgnoringModifiers == "w" {
            performClose(nil)
            return true
        }
        return super.performKeyEquivalent(with: event)
    }

    override func cancelOperation(_ sender: Any?) { performClose(sender) }
}

final class SettingsWindowController: NSWindowController, NSWindowDelegate {
    enum Tab: String, CaseIterable {
        case general = "TAB_GENERAL"
        case capture = "TAB_CAPTURE"
        case annotation = "TAB_ANNOTATION"
        case beautify = "C_BEAUTIFY_HEAD"
        case pin = "SC_G_PIN"
        case ocr = "TAB_OCR"
        case record = "P_RECORD"
        case hotkeys = "TAB_HOTKEYS"

        @MainActor var label: String {
            let text = L10n.tr(rawValue)
            // The shared Chinese tab also includes controls outside the Mac shortcuts page.
            return text == "控制" ? L10n.tr("SHORTCUTS_TITLE").replacingOccurrences(of: "Mica ", with: "") : text
        }

        @MainActor var width: CGFloat {
            let font = NSFont.systemFont(ofSize: 13)
            return max(60, ceil((label as NSString).size(withAttributes: [.font: font]).width) + 20)
        }

        @MainActor static var neededTabBarWidth: CGFloat {
            allCases.reduce(CGFloat(0)) { $0 + $1.width } + CGFloat(allCases.count - 1) * 4
        }
    }

    private var tab = Tab.general
    var onClose: (() -> Void)?
    var onRecording: ((Bool) -> Void)?
    var conflict: ((HotkeyAction) -> Bool)?

    init() {
        let panel = SettingsWindow(contentRect: .zero, styleMask: [.closable], backing: .buffered, defer: true)
        super.init(window: panel)
        panel.isReleasedWhenClosed = false
        panel.isRestorable = false
        panel.tabbingMode = .disallowed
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

    private func dismissSheet() {
        guard let sheet = window?.attachedSheet else { return }
        (sheet.contentView as? AnnotationSettingsView.PaletteEditorView)?.dismissColorPanel()
        window?.endSheet(sheet, returnCode: .cancel)
    }

    func windowWillClose(_ notification: Notification) {
        NotificationCenter.default.removeObserver(self, name: .micaLanguageDidChange, object: nil)
        dismissSheet()
        window?.makeFirstResponder(nil)
        window?.setAccessibilityCloseButton(nil)
        tabStack.removeFromSuperview()
        closeButton.removeFromSuperview()
        window?.contentView = nil
        DrawQueue.sync { DrawQueue.releaseScratch() }
        MemoryReclaim.flushDeferred()
        onClose?()
        // Let AppKit drain the closing window's autoreleased views first.
        DispatchQueue.main.async { MemoryReclaim.flushDeferred() }
    }

    private lazy var closeButton: NSButton = {
        let button = NSButton(title: "×", target: window, action: #selector(NSWindow.performClose(_:)))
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
    private var tabWidths = [NSLayoutConstraint]()
    private lazy var tabs: [NSButton] = {
        let font = NSFont.systemFont(ofSize: 13)
        return Tab.allCases.map { page in
            let button = NSButton(title: page.label, target: self, action: #selector(selectTab))
            button.isBordered = false
            button.font = font
            let width = button.widthAnchor.constraint(equalToConstant: 72)
            width.isActive = true
            tabWidths.append(width)
            button.heightAnchor.constraint(equalToConstant: 28).isActive = true
            button.wantsLayer = true
            button.layer?.cornerRadius = 14
            return button
        }
    }()
    private lazy var tabStack: NSStackView = {
        let stack = NSStackView(views: tabs)
        stack.spacing = 4
        stack.translatesAutoresizingMaskIntoConstraints = false
        return stack
    }()

    var tabButtons: [NSButton] { tabs }

    private func updateTabWidths() {
        for (index, page) in Tab.allCases.enumerated() {
            tabs[index].title = page.label
            tabWidths[index].constant = page.width
        }
    }

    @objc private func selectTab(_ button: NSButton) {
        select(Tab.allCases[tabs.firstIndex(of: button)!])
    }

    @objc private func localize() {
        updateTabWidths()
        reload()
    }

    private func reload() {
        let panel = window!
        dismissSheet()
        panel.makeFirstResponder(nil)
        let page: SettingsPage
        switch tab {
        case .general: page = GeneralSettingsView()
        case .capture: page = CaptureSettingsView()
        case .annotation: page = AnnotationSettingsView()
        case .beautify: page = BeautifySettingsView()
        case .pin: page = PinSettingsView()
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
        }
        page.finish()
        if tabStack.superview == nil {
            updateTabWidths()
            NotificationCenter.default.addObserver(self, selector: #selector(localize),
                                                   name: .micaLanguageDidChange, object: nil)
        }
        tabStack.removeFromSuperview()
        closeButton.removeFromSuperview()
        page.addSubview(tabStack)
        page.addSubview(closeButton)
        NSLayoutConstraint.activate([
            tabStack.centerXAnchor.constraint(equalTo: page.centerXAnchor, constant: 22),
            tabStack.topAnchor.constraint(equalTo: page.topAnchor, constant: 12),
            tabStack.leadingAnchor.constraint(greaterThanOrEqualTo: page.leadingAnchor, constant: 68),
            closeButton.centerYAnchor.constraint(equalTo: tabStack.centerYAnchor),
            closeButton.leadingAnchor.constraint(equalTo: page.leadingAnchor, constant: 18)
        ])
        for (pageTab, button) in zip(Tab.allCases, tabs) {
            button.layer?.backgroundColor = pageTab == tab ? NSColor.controlAccentColor.cgColor : nil
            button.contentTintColor = pageTab == tab ? .white : .labelColor
            button.setAccessibilitySelected(pageTab == tab)
        }
        closeButton.setAccessibilityLabel(L10n.tr("TR_CLOSE"))
        panel.setAccessibilityCloseButton(closeButton)
        panel.title = tab.label
        panel.contentView = page
        panel.setContentSize(CGSize(width: page.rowWidth + 48, height: page.fittingSize.height))
        panel.layoutIfNeeded()
    }
}

class SettingsPage: NSStackView {
    let config = AppConfig.shared
    let rowWidth = max(520, ceil(SettingsWindowController.Tab.neededTabBarWidth) + 44)

    init() {
        super.init(frame: .zero)
        orientation = .vertical
        alignment = .leading
        spacing = 14
        edgeInsets = NSEdgeInsets(top: 56, left: 24, bottom: 20, right: 24)
        wantsLayer = true
        layer?.cornerRadius = 15
        layer?.masksToBounds = true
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

    func row(_ leading: NSView, _ trailing: NSView...) {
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
        button.isBordered = false
        return button
    }

    // Keep AppKit's tracking, keyboard and accessibility behavior without caching themed bitmaps.
    private final class ActionButton: NSButton {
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
            (isHighlighted ? NSColor.controlAccentColor : NSColor.separatorColor).setStroke()
            outline.stroke()
            let color = isEnabled ? NSColor.labelColor : NSColor.disabledControlTextColor
            let attributes: [NSAttributedString.Key: Any] = [.font: font!, .foregroundColor: color]
            let text = title as NSString
            let size = text.size(withAttributes: attributes)
            text.draw(at: NSPoint(x: floor(bounds.midX - size.width / 2), y: floor(bounds.midY - size.height / 2)),
                      withAttributes: attributes)
        }
    }

    private final class SettingsPopup: NSPopUpButton {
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
            arrow.lineWidth = 1.5
            arrow.lineCapStyle = .round
            arrow.lineJoinStyle = .round
            arrow.move(to: CGPoint(x: x, y: y - 2))
            arrow.line(to: CGPoint(x: x + 3.5, y: y + 1.5))
            arrow.line(to: CGPoint(x: x + 7, y: y - 2))
            color.setStroke()
            arrow.stroke()
        }
    }

    private final class Checkbox: NSButton {
        override func draw(_ dirtyRect: NSRect) {
            let box = NSRect(x: 1, y: floor(bounds.midY) - 7, width: 14, height: 14)
            let shape = NSBezierPath(roundedRect: box, xRadius: 3, yRadius: 3)
            if state == .on {
                NSColor.controlAccentColor.setFill()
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
                NSColor.secondaryLabelColor.setStroke()
                shape.stroke()
            }
            if isHighlighted {
                NSColor.black.withAlphaComponent(0.18).setFill()
                shape.fill()
            }
            let origin = CGPoint(x: 20, y: floor(bounds.midY) - 8)
            (title as NSString).draw(at: origin, withAttributes: [.font: font!, .foregroundColor: NSColor.labelColor])
        }
    }

    func option(_ title: String, action: Selector) -> NSButton {
        Checkbox(checkboxWithTitle: title, target: self, action: action)
    }

    func finish() {
        separator()
        let reset = NSButton(title: L10n.tr("DEFAULTS"), target: self, action: #selector(resetPage))
        reset.isBordered = false
        reset.contentTintColor = .linkColor
        addArrangedSubview(reset)
    }

    @objc func resetPage() { fatalError() }
}
