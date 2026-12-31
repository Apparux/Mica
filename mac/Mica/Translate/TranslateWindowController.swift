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
    private let status = NSTextField(labelWithString: "")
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
        window.minSize = NSSize(width: 620, height: 480)
        window.onTranslate = { [weak self] in self?.translateNow() }
        buildContent()
        reloadServices(selectedID: store.preferences.defaultServiceID)
        setLanguage(source: store.preferences.sourceLanguage, target: store.preferences.targetLanguage)
        updateControls()
    }

    required init?(coder: NSCoder) { fatalError() }

    func present(prefill: String? = nil, clipboardUnavailable: Bool = false) {
        if let prefill, prefill != original.string { setOriginalText(prefill) }
        if clipboardUnavailable { status.stringValue = L10n.tr("TR_CLIP_EMPTY") }
        window?.center()
        NSApp.activate()
        showWindow(nil)
        window?.makeKey()
        if prefill != nil { window?.makeFirstResponder(original) }
    }

    func setOriginalText(_ text: String) {
        guard original.string != text else { return }
        cancelAndClear()
        original.string = text
        updateControls()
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
        guard !original.string.isEmpty else {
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
        generation += 1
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
                : self.errorText(result.code)
            self.updateControls()
        }
    }

    func cancelTranslation() {
        guard isTranslating else { return }
        generation += 1
        translationTask?.cancel()
        translationTask = nil
        isTranslating = false
        resultText = ""
        retryServiceID = nil
        translation.string = ""
        status.stringValue = L10n.tr("TR_CANCELLED")
        updateControls()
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
        updateControls()
    }

    @objc private func selectionChanged() {
        cancelAndClear()
        updateControls()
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

    var serviceIDs: [Int] { servicePopup.itemArray.compactMap { $0.representedObject as? Int }.filter { $0 >= 0 } }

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

        configureLanguagePopup(sourcePopup, label: "TR_SRC_LANG")
        configureLanguagePopup(targetPopup, label: "TR_DST_LANG")
        let swap = button("⇄", action: #selector(swapLanguages))
        swap.setAccessibilityLabel(L10n.tr("TR_DST_LANG") + " ↔ " + L10n.tr("TR_SRC_LANG"))
        let languageRow = NSStackView(views: [sourcePopup, swap, targetPopup, NSView()])
        languageRow.alignment = .centerY
        languageRow.spacing = 10

        let header = NSStackView(views: [serviceLabel, servicePopup, NSView(), settingsButton])
        header.alignment = .centerY
        header.spacing = 8
        settingsButton.title = L10n.tr("TR_KEYS_LINK")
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
        panels.alignment = .top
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
        let actions = NSStackView(views: [retryButton, NSView(), status, cancelButton, copyButton, translateButton])
        actions.alignment = .centerY
        actions.spacing = 8
        cancelButton.setAccessibilityLabel(L10n.tr("TR_CANCEL"))
        copyButton.setAccessibilityLabel(L10n.tr("TR_COPY_RESULT"))
        translateButton.setAccessibilityLabel(L10n.tr("TR_TRANSLATE"))
        retryButton.setAccessibilityLabel(L10n.tr("TR_RETRY_WITH").replacingOccurrences(of: "%s", with: ""))

        let stack = NSStackView(views: [header, languageRow, panels, actions])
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
            panels.heightAnchor.constraint(greaterThanOrEqualToConstant: 360),
            inputScroll.widthAnchor.constraint(equalTo: outputScroll.widthAnchor),
            serviceLabel.widthAnchor.constraint(equalToConstant: 110),
            sourcePopup.widthAnchor.constraint(equalToConstant: 165),
            targetPopup.widthAnchor.constraint(equalToConstant: 165)
        ])
    }

    private func configureLanguagePopup(_ popup: NSPopUpButton, label: String) {
        popup.addItem(withTitle: L10n.tr("TR_AUTO"))
        popup.lastItem?.representedObject = "auto"
        for code in ["zh-CN", "zh-TW", "en", "ja", "ko", "fr", "de", "es", "ru"] {
            popup.addItem(withTitle: code)
            popup.lastItem?.representedObject = code
        }
        popup.target = self
        popup.action = #selector(selectionChanged)
        popup.setAccessibilityLabel(L10n.tr(label))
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
        view.minSize = NSSize(width: 0, height: 360)
        view.maxSize = NSSize(width: CGFloat.greatestFiniteMagnitude, height: CGFloat.greatestFiniteMagnitude)
        view.isVerticallyResizable = true
        view.isHorizontallyResizable = false
        view.autoresizingMask = [.width]
        view.textContainer?.widthTracksTextView = true
        return scroll
    }

    private func button(_ title: String, action: Selector) -> NSButton {
        let item = NSButton(title: title, target: self, action: action)
        item.bezelStyle = .rounded
        return item
    }

    private func reloadServices(selectedID: Int?) {
        servicePopup.removeAllItems()
        servicePopup.addItem(withTitle: "—")
        servicePopup.lastItem?.representedObject = -1
        let ordered = store.preferences.services.sorted { lhs, rhs in
            let lhsIndex = TranslateServiceID.builtInOrder.firstIndex(of: lhs.id) ?? (5 + lhs.id)
            let rhsIndex = TranslateServiceID.builtInOrder.firstIndex(of: rhs.id) ?? (5 + rhs.id)
            return lhsIndex < rhsIndex
        }
        for service in ordered {
            let suffix = service.id == store.preferences.defaultServiceID ? " · " + L10n.tr("TR_DEFAULT_BADGE") : ""
            servicePopup.addItem(withTitle: service.name + suffix)
            servicePopup.lastItem?.representedObject = service.id
        }
        selectService(selectedID ?? -1)
    }

    func selectService(_ id: Int) {
        guard let item = servicePopup.itemArray.first(where: { ($0.representedObject as? Int) == id }) else {
            servicePopup.selectItem(at: 0)
            return
        }
        servicePopup.select(item)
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
    }

    private func errorText(_ code: TranslateErrorCode) -> String {
        let key: String
        switch code {
        case .ok: key = "TR_SUCCESS"
        case .cancel: key = "TR_CANCELLED"
        case .network: key = "TR_NETWORK"
        case .status: key = "TR_HTTP_ERROR"
        case .json: key = "TR_PARSE_ERROR"
        case .config: key = "TR_CONFIG_ERROR"
        case .empty: key = "TR_EMPTY"
        case .limit: key = "TR_LIMIT"
        case .secret: key = "TR_KEY_ERROR"
        case .layout: key = "TR_PIC_LAYOUT"
        case .offlineMissing, .offlineLanguage, .offlineFailed, .offlineInstall, .paragraph: key = "TR_CONFIG_ERROR"
        }
        return L10n.tr(key)
    }

    private func updateControls() {
        translateButton.isEnabled = !isTranslating
        cancelButton.isEnabled = isTranslating
        copyButton.isEnabled = !resultText.isEmpty
        if let retryServiceID, let service = store.service(retryServiceID) {
            retryButton.title = L10n.format("TR_RETRY_WITH", service.name)
            retryButton.isHidden = false
        } else {
            retryButton.isHidden = true
        }
    }
}
