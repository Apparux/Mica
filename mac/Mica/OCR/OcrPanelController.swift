import AppKit
import Carbon

final class OcrPanelController: NSPanel, OcrPanelControlling, NSTextViewDelegate {
    private enum Mode { case plain, table, markdown }
    private let service: OcrServiceProviding
    private var recognition: Task<Void, Never>?
    private var working: Task<Void, Never>?
    private var direct = false
    private var selection = CGRect.zero
    private var board = NSPasteboard.general
    private var drafts = [Mode: String]()
    private var mode = Mode.plain
    private let heading = NSTextField(labelWithString: L10n.tr("SC_OCR"))
    private let status = NSTextField(labelWithString: "")
    private let scroll = NSScrollView()
    let editor = NSTextView()
    let table = NSButton()
    let markdown = NSButton()
    let dismiss = NSButton()
    let copyButton = NSButton()
    let translateButton = NSButton()
    private var sourceImage: OwnedImg?
    private var sourceSpace: CGColorSpace?
    private var translatedLines = [TranslateOcrLine]()
    private var manualTextEdited = false
    private var updatingEditor = false
    var onFocusChange: ((Bool) -> Void)?
    var onClose: ((Bool) -> Void)?
    var onTranslate: ((OwnedImg, CGColorSpace, [TranslateOcrLine], CGRect) -> Void)?
    var hasFocus: Bool { isKeyWindow }
    override var canBecomeKey: Bool { true }

    init(service: OcrServiceProviding = OcrXpcClient.shared) {
        self.service = service
        super.init(contentRect: .zero, styleMask: [.borderless, .nonactivatingPanel], backing: .buffered, defer: true)
        isFloatingPanel = true
        level = NSWindow.Level(rawValue: Int(CGWindowLevelForKey(.screenSaverWindow)) + 2)
        collectionBehavior = [.canJoinAllSpaces, .fullScreenAuxiliary]
        isReleasedWhenClosed = false
        isMovableByWindowBackground = true
        hidesOnDeactivate = false
        animationBehavior = .none
        isOpaque = false
        hasShadow = true
        backgroundColor = .clear
        let card = NSVisualEffectView()
        card.material = .popover
        card.state = .active
        card.wantsLayer = true
        AccessibilityStyle.applyChromeContrast(to: card, cornerRadius: 16)
        card.layer?.masksToBounds = true
        contentView = card
        heading.font = .systemFont(ofSize: 14, weight: .semibold)
        status.setAccessibilityTitleUIElement(heading)
        editor.setAccessibilityLabel(heading.stringValue)
        status.font = .systemFont(ofSize: 12)
        status.textColor = .secondaryLabelColor
        table.title = L10n.tr("OCR_TABLE")
        markdown.title = "Markdown"
        for button in [table, markdown] {
            button.bezelStyle = .rounded
            button.setButtonType(.pushOnPushOff)
            button.controlSize = .small
            button.action = #selector(toggle(_:))
        }
        let title = L10n.tr("SC_CANCEL")
        dismiss.setAccessibilityLabel(title)
        dismiss.image = NSImage(systemSymbolName: "xmark.circle.fill", accessibilityDescription: title)
        dismiss.contentTintColor = .secondaryLabelColor
        dismiss.isBordered = false
        dismiss.imagePosition = .imageOnly
        dismiss.action = #selector(close)
        copyButton.title = L10n.tr("OCR_COPY")
        copyButton.bezelStyle = .rounded
        copyButton.bezelColor = .controlAccentColor
        copyButton.action = #selector(copyText)
        copyButton.toolTip = copyButton.title + "  ⌘↩"
        translateButton.title = L10n.tr("TR_TRANSLATE")
        translateButton.bezelStyle = .rounded
        translateButton.action = #selector(translatePicture)
        translateButton.setAccessibilityLabel(translateButton.title)
        for button in [table, markdown, dismiss, translateButton, copyButton] {
            button.refusesFirstResponder = false
            button.target = self
            card.addSubview(button)
        }
        card.addSubview(heading)
        card.addSubview(status)
        card.addSubview(scroll)
        scroll.hasVerticalScroller = true
        scroll.autohidesScrollers = true
        scroll.wantsLayer = true
        scroll.layer?.cornerRadius = 9
        scroll.layer?.masksToBounds = true
        editor.delegate = self
        editor.isRichText = false
        editor.allowsUndo = true
        editor.isAutomaticQuoteSubstitutionEnabled = false
        editor.isAutomaticDashSubstitutionEnabled = false
        editor.textContainerInset = NSSize(width: 7, height: 10)
        editor.isVerticallyResizable = true
        editor.maxSize = NSSize(width: CGFloat.greatestFiniteMagnitude, height: CGFloat.greatestFiniteMagnitude)
        scroll.documentView = editor
        initialFirstResponder = editor
        autorecalculatesKeyViewLoop = true
        table.toolTip = table.title + "  ⌘1"
        markdown.toolTip = markdown.title + "  ⌘2"
    }

    override func becomeKey() {
        super.becomeKey()
        onFocusChange?(true)
    }

    override func resignKey() {
        super.resignKey()
        onFocusChange?(false)
    }

    override func sendEvent(_ event: NSEvent) {
        if event.type == .keyDown && !editor.hasMarkedText() {
            let code = Int(event.keyCode)
            let flags = event.modifierFlags.intersection([.command, .control, .shift, .option])
            let modified = flags == .command || flags == .control
            if flags == .command && !table.isHidden && (code == kVK_ANSI_1 || code == kVK_ANSI_2) {
                let button = code == kVK_ANSI_1 ? table : markdown
                if button.state != .on { toggle(button) }
                return
            }
            if code == kVK_Tab && (flags == .control || flags == [.control, .shift]) {
                let controls: [NSView] = [editor, table, markdown, translateButton, copyButton, dismiss]
                let available = controls.filter { !$0.isHidden && ($0 as? NSButton)?.isEnabled != false }
                let index = available.firstIndex { $0 === firstResponder } ?? 0
                let step = flags.contains(.shift) ? available.count - 1 : 1
                makeFirstResponder(available[(index + step) % available.count])
                return
            }
            if code == kVK_Escape || (modified && code == kVK_ANSI_O) {
                close()
                return
            }
            if modified && (code == kVK_Return || code == kVK_ANSI_KeypadEnter) {
                copyText()
                return
            }
        }
        super.sendEvent(event)
    }

    func place(beside selection: CGRect) {
        let center = CGPoint(x: selection.midX, y: selection.midY)
        guard let screen = DisplayGeometry.screenUnderPoint(center, in: NSScreen.screens) else { return }
        let visible = screen.visibleFrame
        let top = min(visible.maxY, screen.frame.maxY - screen.safeAreaInsets.top)
        let area = CGRect(x: visible.minX, y: visible.minY, width: visible.width,
                          height: top - visible.minY).insetBy(dx: 8, dy: 8)
        let width = min(area.width, max(380, heading.intrinsicContentSize.width + 242))
        let height = min(area.height, max(244, selection.height))
        let sides = [selection.maxX + 8, selection.minX - 8 - width]
        let x = sides.first { $0 >= area.minX && $0 + width <= area.maxX } ?? selection.maxX - 8 - width
        let rect = CGRect(x: min(max(area.minX, x), area.maxX - width),
                          y: min(max(area.minY, selection.maxY - height), area.maxY - height),
                          width: width, height: height)
        setFrame(rect, display: false)
        dismiss.frame = CGRect(x: width - 36, y: height - 34, width: 24, height: 24)
        markdown.frame = CGRect(x: width - 132, y: height - 36, width: 92, height: 28)
        table.frame = CGRect(x: width - 212, y: height - 36, width: 78, height: 28)
        heading.frame = CGRect(x: 16, y: height - 32, width: width - 230, height: 20)
        scroll.frame = CGRect(x: 12, y: 50, width: width - 24, height: height - 94)
        status.frame = CGRect(x: 16, y: 16, width: width - 248, height: 18)
        copyButton.frame = CGRect(x: width - 116, y: 8, width: 104, height: 34)
        translateButton.frame = CGRect(x: width - 228, y: 8, width: 104, height: 34)
    }

    func show(_ image: OwnedImg?, space: CGColorSpace, beside frame: CGRect, pasteboard: NSPasteboard, direct: Bool) {
        suspend()
        self.direct = direct
        selection = frame
        board = pasteboard
        sourceImage = image
        sourceSpace = image == nil ? nil : space
        translatedLines.removeAll(keepingCapacity: true)
        manualTextEdited = false
        updateTranslateButton()
        if !direct {
            place(beside: frame)
            display(nil)
            orderFrontRegardless()
            makeKey()
            makeFirstResponder(editor)
        }
        working = Task { [weak self] in
            try? await Task.sleep(for: .milliseconds(350))
            guard !Task.isCancelled, let self else { return }
            if direct { OcrToastPanel.show("OCR_WORKING", near: frame) }
            self.status.stringValue = L10n.tr("OCR_WORKING")
        }
        recognition = Task { [weak self, service] in
            do {
                guard let image else { throw CocoaError(.fileReadUnknown) }
                let (recognized, text) = try await service.recognize(image, space: space, background: false)
                let lines = OcrXpcClient.translationLines(recognized.raw)
                if !Task.isCancelled { self?.finish(text, lines: lines) }
            } catch {
                if !Task.isCancelled { self?.finish(nil) }
            }
        }
    }

    private func finish(_ output: OcrTextOutput?, lines: [TranslateOcrLine] = []) {
        working?.cancel()
        recognition = nil
        let message = output == nil ? "OCR_FAILED" : "OCR_NONE"
        guard let output, !output.plain.isEmpty else {
            status.stringValue = L10n.tr(message)
            if direct {
                close()
                OcrToastPanel.show(message, near: selection)
            }
            return
        }
        if direct {
            write(output.tableTSV ?? output.plain)
            return
        }
        translatedLines = lines
        display(output)
    }

    func display(_ output: OcrTextOutput?) {
        drafts = [.plain: output?.plain ?? ""]
        drafts[.table] = output?.tableTSV
        drafts[.markdown] = output?.markdown
        status.stringValue = ""
        table.isHidden = drafts[.table] == nil
        markdown.isHidden = table.isHidden
        editor.isEditable = output != nil
        apply(table.isHidden ? .plain : .table)
        updateTranslateButton()
    }

    @objc private func toggle(_ sender: NSButton) {
        drafts[mode] = editor.string
        let next: Mode = sender === table ? .table : .markdown
        apply(mode == next ? .plain : next)
    }

    private func apply(_ selected: Mode) {
        mode = selected
        table.state = mode == .table ? .on : .off
        markdown.state = mode == .markdown ? .on : .off
        table.setAccessibilitySelected(mode == .table)
        markdown.setAccessibilitySelected(mode == .markdown)
        let code = mode == .markdown
        let wrap = mode == .plain
        let font: NSFont = code ? .monospacedSystemFont(ofSize: 13, weight: .regular) : .systemFont(ofSize: 14)
        scroll.hasHorizontalScroller = !wrap
        editor.isHorizontallyResizable = !wrap
        editor.autoresizingMask = wrap ? [.width] : []
        editor.minSize = scroll.contentSize
        editor.setFrameSize(scroll.contentSize)
        editor.textContainer?.widthTracksTextView = wrap
        if !wrap { editor.textContainer?.containerSize = editor.maxSize }
        updatingEditor = true
        editor.string = drafts[mode]!
        updatingEditor = false
        editor.font = font
        editor.textColor = code ? .white : .textColor
        editor.insertionPointColor = code ? .white : .textColor
        editor.backgroundColor = code ? NSColor(srgbRed: 0.06, green: 0.09, blue: 0.16, alpha: 1) : .textBackgroundColor
        scroll.backgroundColor = editor.backgroundColor
        editor.undoManager?.removeAllActions()
        formatColumns()
        editor.scrollRangeToVisible(NSRange(location: 0, length: 0))
        copyButton.isEnabled = !editor.string.isEmpty
    }

    private func formatColumns() {
        let style = NSMutableParagraphStyle()
        if mode == .table {
            var widths = [CGFloat]()
            for row in editor.string.split(whereSeparator: \.isNewline) {
                for (i, cell) in row.components(separatedBy: "\t").enumerated() {
                    if i == widths.count { widths.append(0) }
                    widths[i] = max(widths[i], ceil((cell as NSString).size(withAttributes: [.font: editor.font!]).width))
                }
            }
            var offset: CGFloat = 0
            style.tabStops = widths.map {
                offset += $0 + 16
                return NSTextTab(textAlignment: .left, location: offset)
            }
        }
        editor.defaultParagraphStyle = style
        editor.textStorage?.addAttribute(.paragraphStyle, value: style,
                                         range: NSRange(location: 0, length: editor.string.utf16.count))
    }

    func textDidChange(_ notification: Notification) {
        if !updatingEditor { manualTextEdited = true }
        copyButton.isEnabled = !editor.string.isEmpty
        if mode == .table && !editor.hasMarkedText() { formatColumns() }
        updateTranslateButton()
    }

    private func updateTranslateButton() {
        translateButton.isHidden = direct || onTranslate == nil
        translateButton.isEnabled = onTranslate != nil && sourceImage != nil && !translatedLines.isEmpty && !manualTextEdited
    }

    @objc private func translatePicture() {
        guard !manualTextEdited, let sourceImage, let sourceSpace, !translatedLines.isEmpty else { return }
        onTranslate?(sourceImage, sourceSpace, translatedLines, selection)
    }

    @objc private func copyText() {
        guard copyButton.isEnabled, !editor.hasMarkedText() else { return }
        write(editor.string)
    }

    private func write(_ text: String) {
        board.clearContents()
        guard board.setString(text, forType: .string) else {
            if direct { close() }
            OcrToastPanel.show("COPY_FAILED", near: selection)
            return
        }
        end(copied: true)
        OcrToastPanel.show("OCR_COPIED", near: selection)
    }

    func suspend() {
        recognition?.cancel()
        recognition = nil
        working?.cancel()
        working = nil
        if direct { OcrToastPanel.dismiss() }
        sourceImage = nil
        sourceSpace = nil
        translatedLines.removeAll(keepingCapacity: true)
        updateTranslateButton()
        orderOut(nil)
    }

    override func close() { end(copied: false) }

    private func end(copied: Bool) {
        suspend()
        let callback = onClose
        onClose = nil
        onFocusChange = nil
        onTranslate = nil
        super.close()
        callback?(copied)
    }
}
