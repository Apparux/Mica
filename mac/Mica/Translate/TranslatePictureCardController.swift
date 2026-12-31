import AppKit
import UniformTypeIdentifiers

private final class TranslatePicturePanel: NSPanel {
    override var canBecomeKey: Bool { true }
    override var canBecomeMain: Bool { false }
}

private final class TranslateCapsuleButton: NSButton {
    override func mouseDown(with event: NSEvent) {
        guard let window else { return }
        while let next = window.nextEvent(matching: [.leftMouseUp, .leftMouseDragged]) {
            if next.type == .leftMouseUp {
                performClick(nil)
                return
            }
            if hypot(next.locationInWindow.x - event.locationInWindow.x,
                     next.locationInWindow.y - event.locationInWindow.y) > 3 {
                window.performDrag(with: event)
                return
            }
        }
    }
}

@MainActor final class TranslatePictureCardController: NSObject, TranslatePictureControlling, NSWindowDelegate {
    private let store: TranslateStore
    private let ocr: OcrEngineProvider
    private let onPin: (CGImage) -> Void
    private let panel = TranslatePicturePanel(contentRect: .zero, styleMask: [.borderless, .nonactivatingPanel],
                                              backing: .buffered, defer: true)
    private let background = NSVisualEffectView()
    private let capsule = TranslateCapsuleButton(title: "文/A", target: nil, action: nil)
    private let capsuleStatus = NSTextField(labelWithString: "")
    private let spinner = NSProgressIndicator()
    private let card = NSStackView()
    private let servicePopup = NSPopUpButton()
    private let sourcePopup = NSPopUpButton()
    private let targetPopup = NSPopUpButton()
    private let swap = NSButton()
    private let mode = NSSegmentedControl()
    private let imageView = NSImageView()
    private let textView = NSTextView()
    private let status = NSTextField(wrappingLabelWithString: "")
    private let retryButton = NSButton()
    private let copyTextButton = NSButton()
    private let copyImageButton = NSButton()
    private let saveButton = NSButton()
    private let pinButton = NSButton()
    private var sourceImage: CGImage?
    private var suppliedLines: [TranslateOcrLine]?
    private var renderedImage: CGImage?
    private var task: Task<Void, Never>?
    private var generation = 0
    private(set) var retryServiceID: Int?
    private(set) var failure: TranslateErrorCode?
    private(set) var isCollapsed = true
    private(set) var resultText = ""
    var onDisplay: ((CGImage?) -> Void)?
    var onClose: (() -> Void)?
    var onCopy: (() -> Void)?
    var onSave: (() -> Void)?
    var pasteboard = NSPasteboard.general
    var hasFocus: Bool { panel.isKeyWindow }
    var isTranslating: Bool { task != nil }
    var isShowingResult: Bool { mode.selectedSegment == 1 }
    var shownImage: CGImage? { isShowingResult ? renderedImage : sourceImage }
    var hasRenderedImage: Bool { renderedImage != nil }
    var canExport: Bool { failure == nil && !isTranslating && shownImage != nil }
#if MICA_SELF_TEST
    var window: NSPanel { panel }
#endif

    init(store: TranslateStore, ocr: OcrEngineProvider, onPin: @escaping (CGImage) -> Void) {
        self.store = store
        self.ocr = ocr
        self.onPin = onPin
        super.init()
        panel.isFloatingPanel = true
        panel.level = .floating
        panel.isReleasedWhenClosed = false
        panel.isRestorable = false
        panel.collectionBehavior = [.canJoinAllSpaces, .ignoresCycle]
        panel.isMovableByWindowBackground = true
        panel.hidesOnDeactivate = false
        panel.animationBehavior = .none
        panel.isOpaque = false
        panel.backgroundColor = .clear
        panel.hasShadow = true
        panel.delegate = self
        panel.title = L10n.tr("TR_CAPTURE")
        background.material = .popover
        background.state = .active
        AccessibilityStyle.applyChromeContrast(to: background, cornerRadius: 16)
        background.layer?.masksToBounds = true
        panel.contentView = background
        capsule.isBordered = false
        capsule.font = .systemFont(ofSize: 15, weight: .semibold)
        capsule.setAccessibilityLabel(L10n.tr("TR_PIC_EXPAND"))
        capsule.target = self
        capsule.action = #selector(expand)
        capsuleStatus.font = .boldSystemFont(ofSize: 14)
        capsuleStatus.textColor = .systemRed
        spinner.style = .spinning
        spinner.controlSize = .small
        spinner.isDisplayedWhenStopped = false
        buildCard()
        let preferences = store.preferences
        TranslateConfig.fillServices(servicePopup, preferences: preferences, selectedID: preferences.defaultServiceID)
        sourcePopup.selectItem(at: sourcePopup.indexOfItem(withRepresentedObject: preferences.sourceLanguage))
        targetPopup.selectItem(at: targetPopup.indexOfItem(withRepresentedObject: preferences.targetLanguage))
        collapse()
    }

    deinit { NSWorkspace.shared.notificationCenter.removeObserver(background) }

    func present(_ image: CGImage, lines: [TranslateOcrLine]? = nil, beside frame: CGRect) {
        if onDisplay != nil { panel.level = NSWindow.Level(rawValue: Int(CGWindowLevelForKey(.screenSaverWindow)) + 2) }
        sourceImage = image
        suppliedLines = lines
        startTranslation()
        place(at: CGPoint(x: frame.maxX + 8, y: frame.maxY), beside: frame)
        panel.orderFrontRegardless()
    }

    func selectionWillChange() {
        reset()
        suppliedLines = nil
        sourceImage = nil
        imageView.image = nil
        panel.orderOut(nil)
    }

    func setDialogHidden(_ hidden: Bool) {
        if hidden { return panel.orderOut(nil) }
        panel.orderFrontRegardless()
    }

    func close() {
        selectionWillChange()
        onDisplay = nil
        onClose?()
        onClose = nil
    }

    func windowWillClose(_ notification: Notification) { close() }

    private func reset() {
        generation += 1
        task?.cancel()
        task = nil
        failure = nil
        retryServiceID = nil
        renderedImage = nil
        resultText = ""
        textView.string = ""
        spinner.stopAnimation(nil)
        showResult(false)
    }

    private func startTranslation() {
        reset()
        guard let image = sourceImage,
              let id = servicePopup.selectedItem?.representedObject as? Int,
              let service = store.service(id) else {
            finish(.config)
            return
        }
        let token = generation
        let source = sourcePopup.selectedItem!.representedObject as! String
        let target = targetPopup.selectedItem!.representedObject as! String
        let preloaded = suppliedLines
        status.stringValue = L10n.tr("TR_WORKING")
        task = Task { @MainActor [weak self, ocr] in
            do {
                let lines: [TranslateOcrLine]
                switch preloaded {
                case .some(let cached): lines = cached
                case .none: lines = try await ocr.recognize(image)
                }
                try Task.checkCancellation()
                self?.suppliedLines = lines
                let paragraphs = try TranslateParagraphGrouper().group(lines)
                let translations = try await TranslateClient.translateParagraphs(paragraphs.map(\.text), service: service,
                                                                                 source: source, target: target)
                try Task.checkCancellation()
                self?.resultText = translations.joined(separator: "\n\n")
                let rendering = Task.detached(priority: .userInitiated) {
                    try TranslatePictureRenderer().render(image, paragraphs: paragraphs, translations: translations)
                }
                let rendered = try await withTaskCancellationHandler(operation: { try await rendering.value },
                                                                      onCancel: { rendering.cancel() })
                guard let self, self.generation == token else { return }
                self.renderedImage = rendered
                self.finish(.ok)
            } catch {
                guard let self, self.generation == token else { return }
                let code = error as? TranslateErrorCode ?? .network
                if self.suppliedLines?.isEmpty == false {
                    self.retryServiceID = code.retryService(for: id)
                }
                self.finish(code)
                if self.suppliedLines == nil { self.status.stringValue = L10n.tr("OCR_FAILED") }
            }
        }
        updateControls()
    }

    private func finish(_ code: TranslateErrorCode) {
        task = nil
        failure = code == .ok ? nil : code
        textView.string = resultText
        status.stringValue = L10n.tr(code.messageKey)
        showResult(code == .ok)
    }

    func showResult(_ enabled: Bool) {
        mode.selectedSegment = enabled && renderedImage != nil ? 1 : 0
        mode.setEnabled(hasRenderedImage, forSegment: 1)
        imageView.image = shownImage.map { NSImage(cgImage: $0, size: .zero) }
        imageView.setAccessibilityLabel(L10n.tr(isShowingResult ? "TR_PIC_RESULT" : "TR_PIC_ORIGINAL"))
        onDisplay?(isShowingResult ? renderedImage : nil)
        updateControls()
    }

    private func updateControls() {
        swap.isEnabled = sourcePopup.indexOfSelectedItem > 0
        copyTextButton.isEnabled = !resultText.isEmpty
        for button in [copyImageButton, saveButton, pinButton] { button.isEnabled = canExport }
        retryButton.isHidden = true
        if let retryServiceID, let service = store.service(retryServiceID) {
            retryButton.title = L10n.format("TR_RETRY_WITH", service.name)
            retryButton.isHidden = false
        }
        if isTranslating { spinner.startAnimation(nil) }
        if !isTranslating { spinner.stopAnimation(nil) }
        capsuleStatus.stringValue = failure == nil ? "" : "!"
        capsule.toolTip = status.stringValue
        capsule.setAccessibilityHelp(status.stringValue)
    }

    @objc func retryWithSuggestedService() {
        guard let retryServiceID, store.service(retryServiceID) != nil else { return }
        servicePopup.selectItem(at: servicePopup.indexOfItem(withRepresentedObject: retryServiceID))
        startTranslation()
    }

    @objc func copyTranslation() {
        guard !resultText.isEmpty else { return }
        pasteboard.clearContents()
        pasteboard.setString(resultText, forType: .string)
    }

    @objc func copyShownImage() {
        guard canExport, let image = shownImage else { return }
        if let onCopy { return onCopy() }
        do {
            try MicaSurface.copyToPasteboard(image, pointSize: CGSize(width: image.width, height: image.height), to: pasteboard)
        } catch { status.stringValue = L10n.tr("COPY_FAILED") }
    }

    @objc func saveShownImage() {
        guard canExport, let image = shownImage else { return }
        if let onSave { return onSave() }
        NSApp.activate()
        let save = NSSavePanel()
        save.allowedContentTypes = [.png]
        save.nameFieldStringValue = "Mica-Translation.png"
        save.title = L10n.tr("TR_PIC_SAVE")
        guard save.runModal() == .OK, let url = save.url else { return }
        do { try MicaSurface.writeImage(image, format: .png, to: url) }
        catch { status.stringValue = L10n.tr("TR_PIC_SAVE_ERROR") }
    }

    @objc func pinShownImage() {
        guard canExport, let image = shownImage else { return }
        onPin(image)
    }

    private func buildCard() {
        let title = NSTextField(labelWithString: L10n.tr("TR_CAPTURE"))
        title.font = .systemFont(ofSize: 14, weight: .semibold)
        let fold = NSButton(title: "−", target: self, action: #selector(collapse))
        let close = NSButton(title: "×", target: self, action: #selector(closeCard))
        fold.setAccessibilityLabel(L10n.tr("TR_PIC_FOLD"))
        close.setAccessibilityLabel(L10n.tr("SC_CANCEL"))
        servicePopup.setAccessibilityLabel(L10n.tr("TR_SERVICES_LABEL"))
        TranslateConfig.fillLanguages(sourcePopup, source: true)
        TranslateConfig.fillLanguages(targetPopup, source: false)
        for popup in [servicePopup, sourcePopup, targetPopup] {
            popup.target = self
            popup.action = #selector(selectionChanged)
        }
        swap.title = "⇄"
        swap.target = self
        swap.action = #selector(swapLanguages)
        swap.setAccessibilityLabel(L10n.tr("TR_SRC_LANG") + " ↔ " + L10n.tr("TR_DST_LANG"))
        mode.segmentCount = 2
        mode.setLabel(L10n.tr("TR_PIC_ORIGINAL"), forSegment: 0)
        mode.setLabel(L10n.tr("TR_PIC_RESULT"), forSegment: 1)
        mode.target = self
        mode.action = #selector(modeChanged)
        mode.setAccessibilityLabel(L10n.tr("TR_PIC_RESULT"))
        imageView.imageScaling = .scaleProportionallyUpOrDown
        imageView.setContentCompressionResistancePriority(.defaultLow, for: .vertical)
        imageView.setContentCompressionResistancePriority(.defaultLow, for: .horizontal)
        textView.isEditable = false
        textView.isSelectable = true
        textView.isRichText = false
        textView.font = .systemFont(ofSize: 13)
        textView.setAccessibilityLabel(L10n.tr("TR_RESULT"))
        textView.isVerticallyResizable = true
        textView.isHorizontallyResizable = false
        textView.minSize = NSSize(width: 0, height: 74)
        textView.maxSize = NSSize(width: CGFloat.greatestFiniteMagnitude, height: CGFloat.greatestFiniteMagnitude)
        textView.autoresizingMask = [.width]
        textView.textContainer?.widthTracksTextView = true
        let textScroll = NSScrollView()
        textScroll.hasVerticalScroller = true
        textScroll.autohidesScrollers = true
        textScroll.documentView = textView
        status.textColor = .labelColor
        status.setAccessibilityElement(true)
        retryButton.target = self
        retryButton.action = #selector(retryWithSuggestedService)
        for (button, key, action) in [
            (copyTextButton, "TR_COPY_RESULT", #selector(copyTranslation)),
            (copyImageButton, "TR_PIC_COPY", #selector(copyShownImage)),
            (saveButton, "TR_PIC_SAVE", #selector(saveShownImage)),
            (pinButton, "TR_PIC_PIN", #selector(pinShownImage))
        ] {
            button.title = L10n.tr(key)
            button.target = self
            button.action = action
            button.bezelStyle = .rounded
        }
        card.orientation = .vertical
        card.alignment = .width
        card.spacing = 8
        card.addArrangedSubview(NSStackView(views: [title, NSView(), fold, close]))
        card.addArrangedSubview(servicePopup)
        card.addArrangedSubview(NSStackView(views: [sourcePopup, swap, targetPopup, NSView()]))
        card.addArrangedSubview(mode)
        card.addArrangedSubview(imageView)
        card.addArrangedSubview(textScroll)
        card.addArrangedSubview(status)
        card.addArrangedSubview(NSStackView(views: [retryButton, NSView(), copyTextButton]))
        card.addArrangedSubview(NSStackView(views: [NSView(), copyImageButton, saveButton, pinButton]))
        NSLayoutConstraint.activate([
            sourcePopup.widthAnchor.constraint(equalTo: targetPopup.widthAnchor),
            sourcePopup.widthAnchor.constraint(greaterThanOrEqualToConstant: 155),
            textScroll.heightAnchor.constraint(greaterThanOrEqualToConstant: 74),
            imageView.heightAnchor.constraint(greaterThanOrEqualToConstant: 90)
        ])
    }

    private func place(at anchor: CGPoint, beside frame: CGRect? = nil) {
        let point = frame.map { CGPoint(x: $0.midX, y: $0.midY) } ?? anchor
        guard let screen = DisplayGeometry.screenUnderPoint(point, in: NSScreen.screens) ?? NSScreen.screens.first else { return }
        var area = screen.visibleFrame
        area.size.height = min(area.maxY, screen.frame.maxY - screen.safeAreaInsets.top) - area.minY
        area = area.insetBy(dx: 8, dy: 8)
        let width = min(area.width, isCollapsed ? 82 : 650)
        let height = min(area.height, isCollapsed ? 42 : 570)
        let x = frame.flatMap { rect in
            [rect.maxX + 8, rect.minX - 8 - width].first { $0 >= area.minX && $0 + width <= area.maxX }
        } ?? anchor.x
        let origin = CGPoint(x: min(max(x, area.minX), area.maxX - width),
                             y: min(max(anchor.y - height, area.minY), area.maxY - height))
        panel.setFrame(CGRect(origin: origin, size: CGSize(width: width, height: height)), display: true)
        if !isCollapsed { card.frame = background.bounds.insetBy(dx: 16, dy: 12) }
    }

    @objc func collapse() {
        isCollapsed = true
        card.removeFromSuperview()
        place(at: CGPoint(x: panel.frame.minX, y: panel.frame.maxY))
        capsule.frame = background.bounds
        capsuleStatus.frame = CGRect(x: 64, y: 20, width: 16, height: 18)
        spinner.frame = CGRect(x: 60, y: 21, width: 16, height: 16)
        for view in [capsule, capsuleStatus, spinner] { background.addSubview(view) }
        updateControls()
    }

    @objc func expand() {
        isCollapsed = false
        for view in [capsule, capsuleStatus, spinner] { view.removeFromSuperview() }
        place(at: CGPoint(x: panel.frame.minX, y: panel.frame.maxY))
        background.addSubview(card)
        updateControls()
    }

    @objc private func closeCard() { close() }
    @objc private func selectionChanged() { startTranslation() }
    @objc private func swapLanguages() {
        let source = sourcePopup.selectedItem!.representedObject
        sourcePopup.selectItem(at: sourcePopup.indexOfItem(withRepresentedObject: targetPopup.selectedItem!.representedObject))
        targetPopup.selectItem(at: targetPopup.indexOfItem(withRepresentedObject: source))
        startTranslation()
    }
    @objc private func modeChanged() { showResult(mode.selectedSegment == 1) }
}
