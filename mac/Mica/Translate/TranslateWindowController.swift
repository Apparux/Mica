import AppKit
import Carbon

private final class TranslateWindow: NSWindow {
    var onTranslate: (() -> Void)?

    override func performKeyEquivalent(with event: NSEvent) -> Bool {
        let flags = event.modifierFlags.intersection([.control, .shift, .command, .option])
        if (event.keyCode == kVK_Return || event.keyCode == kVK_ANSI_KeypadEnter), flags == .command {
            onTranslate?()
            return true
        }
        return super.performKeyEquivalent(with: event)
    }
}

@MainActor final class TranslateWindowController: NSWindowController, NSWindowDelegate, NSTextViewDelegate {
    private let store: TranslateStore
    private let servicePopup = NSPopUpButton()
    private let sourcePopup = NSPopUpButton()
    private let targetPopup = NSPopUpButton()
    private let original = NSTextView()
    private let translation = NSTextView()
    private let status = NSTextField(wrappingLabelWithString: "")
    private let swap = NSButton()
    private var loadedPreferences: TranslatePreferences
    private let translateButton = NSButton()
    private let cancelButton = NSButton()
    private let copyButton = NSButton()
    private let retryButton = NSButton()
    private let settingsButton = NSButton()
    private var translationTask: Task<Void, Never>?
    private var generation = 0
    private(set) var retryServiceID: Int?
    private(set) var isTranslating = false
    private(set) var resultText = ""
    var onClose: (() -> Void)?
    var onOpenSettings: (() -> Void)?

    init(store: TranslateStore) {
        self.store = store
        loadedPreferences = store.preferences
        let window = TranslateWindow(contentRect: NSRect(x: 0, y: 0, width: 780, height: 620),
                                     styleMask: [.titled, .closable, .miniaturizable, .resizable],
                                     backing: .buffered, defer: true)
        super.init(window: window)
        window.isReleasedWhenClosed = false
        window.isRestorable = false
        window.tabbingMode = .disallowed
        window.animationBehavior = .none
        window.delegate = self
        window.title = L10n.tr("TR_TRANSLATE")
        window.contentMinSize = NSSize(width: 720, height: 450)
        window.onTranslate = { [weak self] in self?.translateNow() }
        buildContent()
        AccessibilityStyle.observe(self, #selector(refreshContrast))
        refreshContrast()
        TranslateConfig.fillServices(servicePopup, preferences: loadedPreferences, selectedID: loadedPreferences.defaultServiceID)
        setLanguage(source: store.preferences.sourceLanguage, target: store.preferences.targetLanguage)
        updateControls()
    }

    required init?(coder: NSCoder) { fatalError() }

    deinit { NSWorkspace.shared.notificationCenter.removeObserver(self) }

    @objc private func refreshContrast() {
        status.textColor = AccessibilityStyle.increaseContrast ? .labelColor : .secondaryLabelColor
        window?.animationBehavior = AccessibilityStyle.reduceMotion ? .none : .documentWindow
    }

    func windowDidBecomeKey(_ notification: Notification) {
        guard loadedPreferences != store.preferences else { return }
        cancelAndClear()
        loadedPreferences = store.preferences
        TranslateConfig.fillServices(servicePopup, preferences: loadedPreferences, selectedID: loadedPreferences.defaultServiceID)
        setLanguage(source: loadedPreferences.sourceLanguage, target: loadedPreferences.targetLanguage)
    }

    func present(prefill: String? = nil, clipboardUnavailable: Bool = false) {
        if let prefill, prefill != original.string { setOriginalText(prefill) }
        if clipboardUnavailable { status.stringValue = L10n.tr("TR_CLIP_EMPTY") }
        if window?.isVisible != true { window?.center() }
        NSApp.activate()
        showWindow(nil)
        window?.makeKey()
        if prefill != nil { window?.makeFirstResponder(original) }
    }

    func setOriginalText(_ text: String) {
        guard original.string != text else { return }
        cancelAndClear()
        original.string = text
    }

    func setLanguage(source: String, target: String) {
        let changed = selectedLanguage(in: sourcePopup) != source || selectedLanguage(in: targetPopup) != target
        selectLanguage(source, in: sourcePopup)
        selectLanguage(target, in: targetPopup)
        if changed { cancelAndClear() }
        updateControls()
    }

    func translateNow() {
        cancelAndClear()
        guard !original.string.trimmingCharacters(in: .whitespacesAndNewlines).isEmpty else {
            status.stringValue = L10n.tr("TR_EMPTY")
            return
        }
        guard let serviceID = selectedServiceID, let service = store.service(serviceID) else {
            status.stringValue = L10n.tr("TR_CONFIG_ERROR")
            return
        }
        let source = selectedLanguage(in: sourcePopup)
        let target = selectedLanguage(in: targetPopup)
        let input = original.string
        let token = generation
        isTranslating = true
        status.stringValue = L10n.tr("TR_WORKING")
        updateControls()
        translationTask = Task { @MainActor [weak self] in
            let result = await TranslateClient.translate(input, service: service, source: source, target: target)
            guard let self, self.generation == token else { return }
            self.translationTask = nil
            self.isTranslating = false
            self.resultText = result.code == .ok ? result.text : ""
            self.translation.string = self.resultText
            self.retryServiceID = result.retryServiceID
            self.status.stringValue = result.code == .ok
                ? L10n.tr("TR_SUCCESS") + String(format: " · %.0f ms", result.elapsedMilliseconds)
                : L10n.tr(result.code.messageKey)
            self.updateControls()
        }
    }

    func cancelTranslation() {
        guard isTranslating else { return }
        cancelAndClear()
        status.stringValue = L10n.tr("TR_CANCELLED")
    }

    func retryWithSuggestedService() {
        guard let retryServiceID, store.service(retryServiceID) != nil,
              original.string.utf16.count <= 16_000 else { return }
        selectService(retryServiceID)
        translateNow()
    }

    func copyResult() {
        guard !resultText.isEmpty else { return }
        let board = NSPasteboard.general
        board.clearContents()
        board.setString(resultText, forType: .string)
    }

    func windowWillClose(_ notification: Notification) {
        cancelTranslation()
        onClose?()
    }

    func textDidChange(_ notification: Notification) {
        guard notification.object as? NSTextView === original else { return }
        cancelAndClear()
    }

    @objc private func selectionChanged() {
        cancelAndClear()
    }

    @objc private func swapLanguages() {
        let source = selectedLanguage(in: sourcePopup)
        let target = selectedLanguage(in: targetPopup)
        setLanguage(source: target, target: source)
    }

    @objc private func submit() { translateNow() }
    @objc private func cancel() { cancelTranslation() }
    @objc private func copyTranslation() { copyResult() }
    @objc private func retry() { retryWithSuggestedService() }
    @objc private func openSettings() { onOpenSettings?() }

    var selectedServiceID: Int? {
        guard let id = servicePopup.selectedItem?.representedObject as? Int, id >= 0 else { return nil }
        return id
    }

#if MICA_SELF_TEST
    var serviceIDs: [Int] { servicePopup.itemArray.compactMap { $0.representedObject as? Int }.filter { $0 >= 0 } }
#endif

    private func buildContent() {
        guard let window else { return }
        let content = NSView()
        content.translatesAutoresizingMaskIntoConstraints = false
        window.contentView = content

        let serviceLabel = NSTextField(labelWithString: L10n.tr("TR_SERVICES_LABEL"))
        serviceLabel.setAccessibilityTitleUIElement(servicePopup)
        servicePopup.target = self
        servicePopup.action = #selector(selectionChanged)
        servicePopup.setAccessibilityLabel(serviceLabel.stringValue)
        servicePopup.widthAnchor.constraint(greaterThanOrEqualToConstant: 250).isActive = true

        TranslateConfig.fillLanguages(sourcePopup, source: true)
        TranslateConfig.fillLanguages(targetPopup, source: false)
        for popup in [sourcePopup, targetPopup] {
            popup.target = self
            popup.action = #selector(selectionChanged)
        }
        swap.title = "⇄"
        swap.target = self
        swap.action = #selector(swapLanguages)
        swap.setAccessibilityLabel(L10n.tr("TR_DST_LANG") + " ↔ " + L10n.tr("TR_SRC_LANG"))
        let languageRow = NSStackView(views: [sourcePopup, swap, targetPopup, NSView()])
        languageRow.alignment = .centerY
        languageRow.spacing = 10

        let header = NSStackView(views: [serviceLabel, servicePopup, NSView(), settingsButton])
        header.alignment = .centerY
        header.spacing = 8
        settingsButton.title = L10n.tr("M_SETTINGS")
        settingsButton.target = self
        settingsButton.action = #selector(openSettings)
        settingsButton.setAccessibilityLabel(settingsButton.title)

        let originalLabel = NSTextField(labelWithString: L10n.tr("TR_ORIGINAL"))
        let translatedLabel = NSTextField(labelWithString: L10n.tr("TR_RESULT"))
        original.setAccessibilityLabel(originalLabel.stringValue)
        translation.setAccessibilityLabel(translatedLabel.stringValue)
        original.delegate = self
        original.font = .systemFont(ofSize: 14)
        original.isRichText = false
        original.isAutomaticQuoteSubstitutionEnabled = false
        original.allowsUndo = true
        translation.font = .systemFont(ofSize: 14)
        translation.isEditable = false
        translation.isSelectable = true
        let inputScroll = textScroll(original)
        let outputScroll = textScroll(translation)
        let panels = NSStackView(views: [textPanel(originalLabel, inputScroll), textPanel(translatedLabel, outputScroll)])
        panels.orientation = .horizontal
        panels.distribution = .fillEqually
        panels.alignment = .height
        panels.spacing = 12

        status.textColor = .secondaryLabelColor
        status.setAccessibilityElement(true)
        status.setAccessibilityRole(.staticText)
        cancelButton.title = L10n.tr("TR_CANCEL")
        cancelButton.target = self
        cancelButton.action = #selector(cancel)
        cancelButton.bezelStyle = .rounded
        copyButton.title = L10n.tr("TR_COPY_RESULT")
        copyButton.target = self
        copyButton.action = #selector(copyTranslation)
        copyButton.bezelStyle = .rounded
        translateButton.title = L10n.tr("TR_TRANSLATE")
        translateButton.target = self
        translateButton.action = #selector(submit)
        translateButton.bezelStyle = .rounded
        translateButton.keyEquivalent = "\r"
        translateButton.keyEquivalentModifierMask = .command
        retryButton.target = self
        retryButton.action = #selector(retry)
        retryButton.bezelStyle = .rounded
        let actions = NSStackView(views: [retryButton, NSView(), cancelButton, copyButton, translateButton])
        actions.alignment = .centerY
        actions.spacing = 8
        cancelButton.setAccessibilityLabel(L10n.tr("TR_CANCEL"))
        copyButton.setAccessibilityLabel(L10n.tr("TR_COPY_RESULT"))
        translateButton.setAccessibilityLabel(L10n.tr("TR_TRANSLATE"))

        let stack = NSStackView(views: [header, languageRow, panels, status, actions])
        stack.orientation = .vertical
        stack.alignment = .width
        stack.spacing = 14
        stack.translatesAutoresizingMaskIntoConstraints = false
        content.addSubview(stack)
        NSLayoutConstraint.activate([
            stack.leadingAnchor.constraint(equalTo: content.leadingAnchor, constant: 22),
            stack.trailingAnchor.constraint(equalTo: content.trailingAnchor, constant: -22),
            stack.topAnchor.constraint(equalTo: content.topAnchor, constant: 20),
            stack.bottomAnchor.constraint(equalTo: content.bottomAnchor, constant: -20),
            panels.widthAnchor.constraint(equalTo: stack.widthAnchor),
            panels.heightAnchor.constraint(greaterThanOrEqualToConstant: 200),
            inputScroll.widthAnchor.constraint(equalTo: panels.widthAnchor, multiplier: 0.5, constant: -panels.spacing / 2),
            inputScroll.widthAnchor.constraint(equalTo: outputScroll.widthAnchor),
            sourcePopup.widthAnchor.constraint(equalToConstant: 165),
            targetPopup.widthAnchor.constraint(equalToConstant: 165)
        ])
    }

    private func textPanel(_ label: NSTextField, _ scroll: NSScrollView) -> NSStackView {
        let stack = NSStackView(views: [label, scroll])
        stack.orientation = .vertical
        stack.alignment = .width
        stack.spacing = 6
        return stack
    }

    private func textScroll(_ view: NSTextView) -> NSScrollView {
        let scroll = NSScrollView()
        scroll.hasVerticalScroller = true
        scroll.hasHorizontalScroller = false
        scroll.autohidesScrollers = true
        scroll.borderType = .bezelBorder
        scroll.drawsBackground = true
        scroll.documentView = view
        view.minSize = .zero
        view.maxSize = NSSize(width: CGFloat.greatestFiniteMagnitude, height: CGFloat.greatestFiniteMagnitude)
        view.isVerticallyResizable = true
        view.isHorizontallyResizable = false
        view.autoresizingMask = [.width]
        view.textContainer?.widthTracksTextView = true
        return scroll
    }

    func selectService(_ id: Int) {
        let index = servicePopup.indexOfItem(withRepresentedObject: id)
        guard index >= 0, index != servicePopup.indexOfSelectedItem else { return }
        servicePopup.selectItem(at: index)
        selectionChanged()
    }

    private func selectedLanguage(in popup: NSPopUpButton) -> String {
        popup.selectedItem?.representedObject as? String ?? "auto"
    }

    private func selectLanguage(_ code: String, in popup: NSPopUpButton) {
        guard let item = popup.itemArray.first(where: { ($0.representedObject as? String) == code }) else {
            popup.selectItem(at: 0)
            return
        }
        popup.select(item)
    }

    private func cancelAndClear() {
        generation += 1
        translationTask?.cancel()
        translationTask = nil
        isTranslating = false
        retryServiceID = nil
        resultText = ""
        translation.string = ""
        status.stringValue = L10n.tr("TR_READY")
        updateControls()
    }

    private func updateControls() {
        swap.isEnabled = selectedLanguage(in: sourcePopup) != "auto"
        translateButton.isEnabled = !isTranslating && selectedServiceID != nil
        cancelButton.isEnabled = isTranslating
        copyButton.isEnabled = !resultText.isEmpty
        retryButton.isHidden = true
        if let retryServiceID, let service = store.service(retryServiceID) {
            retryButton.title = L10n.format("TR_RETRY_WITH", service.name)
            retryButton.isHidden = false
        }
    }
}
