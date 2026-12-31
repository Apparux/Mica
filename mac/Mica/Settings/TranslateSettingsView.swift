import AppKit

@MainActor final class TranslateSettingsView: SettingsPage {
    private let store: TranslateSettingsProviding?
    private let onHotkeys: () -> Void
    private let servicePopup = NSPopUpButton()
    private let sourcePopup = NSPopUpButton()
    private let targetPopup = NSPopUpButton()
    private let kindLabel = NSTextField(labelWithString: "")
    private let nameField = NSTextField()
    private let endpointField = NSTextField()
    private let modelField = NSTextField()
    private let accountField = NSTextField()
    private let headerField = NSTextField()
    private let timeoutField = NSTextField()
    private let keyField = NSSecureTextField()
    private let clearKey = NSButton(checkboxWithTitle: "", target: nil, action: nil)
    private let optionsText = NSTextView()
    private let status = NSTextField(labelWithString: "")
    private var duplicateButton = NSButton()
    private var deleteButton = NSButton()
    private var saveButton = NSButton()
    private var defaultButton = NSButton()
    private var testButton = NSButton()

    init(store: TranslateSettingsProviding?, onHotkeys: @escaping () -> Void) {
        self.store = store
        self.onHotkeys = onHotkeys
        super.init()
        let intro = NSTextField(wrappingLabelWithString: L10n.tr("TR_SERVICE_NOTICE"))
        intro.font = .systemFont(ofSize: 12)
        intro.textColor = .secondaryLabelColor
        intro.widthAnchor.constraint(equalToConstant: rowWidth).isActive = true
        addArrangedSubview(intro)

        let heading = NSTextField(labelWithString: title("TR_SERVICES_LABEL"))
        heading.font = .boldSystemFont(ofSize: 13)
        row(heading, servicePopup)
        servicePopup.widthAnchor.constraint(equalToConstant: 350).isActive = true
        servicePopup.target = self
        servicePopup.action = #selector(selectionChanged)
        servicePopup.setAccessibilityLabel(heading.stringValue)

        let addChat = actionButton(title("TR_ADD_CHAT"), action: #selector(addChatService))
        let addHTTP = actionButton(title("TR_ADD_HTTP"), action: #selector(addHTTPService))
        duplicateButton = actionButton(title("TR_DUPLICATE"), action: #selector(duplicateService))
        deleteButton = actionButton(title("TR_DELETE"), action: #selector(deleteServiceFromButton))
        let serviceActions = NSStackView(views: [addChat, addHTTP, duplicateButton, deleteButton])
        serviceActions.alignment = .centerY
        serviceActions.spacing = 4
        addArrangedSubview(serviceActions)

        let languageHeading = NSTextField(labelWithString: title("TR_LANG_HEAD"))
        languageHeading.font = .boldSystemFont(ofSize: 13)
        row(languageHeading, actionButton(title("TR_KEYS_LINK"), action: #selector(openHotkeys)))
        configureLanguagePopup(sourcePopup, key: "TR_SRC_LANG")
        configureLanguagePopup(targetPopup, key: "TR_DST_LANG")
        sourcePopup.widthAnchor.constraint(equalToConstant: 155).isActive = true
        targetPopup.widthAnchor.constraint(equalToConstant: 155).isActive = true
        row(NSTextField(labelWithString: title("TR_SRC_LANG")), sourcePopup)
        row(NSTextField(labelWithString: title("TR_DST_LANG")), targetPopup,
            actionButton(title("TR_DEFAULT"), action: #selector(setDefaultFromButton)))

        let configHeading = NSTextField(labelWithString: title("TR_CONFIG_HEAD"))
        configHeading.font = .boldSystemFont(ofSize: 13)
        addArrangedSubview(configHeading)
        row(NSTextField(labelWithString: title("TR_TYPE")), kindLabel)
        fieldRow("TR_NAME", nameField)
        fieldRow("TR_URL", endpointField)
        fieldRow("TR_MODEL", modelField)
        fieldRow("TR_YOUDAO_APP_ID", accountField)
        fieldRow("TR_HEADER", headerField)
        fieldRow("TR_TIMEOUT", timeoutField)
        fieldRow("TR_KEY", keyField)
        clearKey.title = title("TR_CLEAR_KEY")
        clearKey.setAccessibilityLabel(clearKey.title)
        addArrangedSubview(clearKey)
        let optionsLabel = NSTextField(labelWithString: title("TR_ADV_OPTIONS"))
        optionsLabel.font = .systemFont(ofSize: 12)
        optionsText.isRichText = false
        optionsText.font = .monospacedSystemFont(ofSize: 11, weight: .regular)
        optionsText.setAccessibilityLabel(optionsLabel.stringValue)
        let optionsScroll = NSScrollView()
        optionsScroll.hasVerticalScroller = true
        optionsScroll.borderType = .bezelBorder
        optionsScroll.documentView = optionsText
        optionsText.minSize = NSSize(width: 0, height: 74)
        optionsText.maxSize = NSSize(width: CGFloat.greatestFiniteMagnitude, height: CGFloat.greatestFiniteMagnitude)
        optionsText.isVerticallyResizable = true
        optionsText.isHorizontallyResizable = false
        optionsText.autoresizingMask = [.width]
        optionsText.textContainer?.widthTracksTextView = true
        optionsScroll.heightAnchor.constraint(equalToConstant: 82).isActive = true
        row(optionsLabel, optionsScroll)
        let testHint = NSTextField(wrappingLabelWithString: title("TR_TEST_HINT"))
        testHint.font = .systemFont(ofSize: 11)
        testHint.textColor = .secondaryLabelColor
        testHint.widthAnchor.constraint(equalToConstant: rowWidth - 4).isActive = true
        addArrangedSubview(testHint)

        defaultButton = actionButton(title("TR_DEFAULT"), action: #selector(setDefaultFromButton))
        testButton = actionButton(title("TR_TEST_LABEL"), action: #selector(testServiceFromButton))
        saveButton = actionButton(title("TR_SAVE"), action: #selector(saveFromButton))
        let finalActions = NSStackView(views: [defaultButton, testButton, saveButton, status])
        finalActions.alignment = .centerY
        finalActions.spacing = 8
        status.textColor = .secondaryLabelColor
        status.setAccessibilityElement(true)
        status.setAccessibilityRole(.staticText)
        addArrangedSubview(finalActions)

        for field in [nameField, endpointField, modelField, accountField, headerField, timeoutField, keyField] {
            field.focusRingType = .exterior
        }
        nameField.setAccessibilityLabel(title("TR_NAME"))
        endpointField.setAccessibilityLabel(title("TR_URL"))
        modelField.setAccessibilityLabel(title("TR_MODEL"))
        accountField.setAccessibilityLabel(title("TR_YOUDAO_APP_ID"))
        headerField.setAccessibilityLabel(title("TR_HEADER"))
        timeoutField.setAccessibilityLabel(title("TR_TIMEOUT"))
        keyField.setAccessibilityLabel(title("TR_KEY"))
        keyField.placeholderString = title("TR_KEY")
        nameField.widthAnchor.constraint(equalToConstant: 350).isActive = true
        endpointField.widthAnchor.constraint(equalToConstant: 350).isActive = true
        modelField.widthAnchor.constraint(equalToConstant: 350).isActive = true
        accountField.widthAnchor.constraint(equalToConstant: 350).isActive = true
        headerField.widthAnchor.constraint(equalToConstant: 350).isActive = true
        timeoutField.widthAnchor.constraint(equalToConstant: 80).isActive = true
        keyField.widthAnchor.constraint(equalToConstant: 350).isActive = true
        optionsScroll.widthAnchor.constraint(equalToConstant: 350).isActive = true

        if let store {
            reloadServices(selectedID: store.preferences.defaultServiceID)
            setLanguage(source: store.preferences.sourceLanguage, target: store.preferences.targetLanguage)
        } else {
            servicePopup.addItem(withTitle: "—")
            setControlsEnabled(false)
        }
    }

    required init?(coder: NSCoder) { fatalError() }

    func selectService(_ id: Int) {
        guard let store, store.service(id) != nil else { return }
        if let item = servicePopup.itemArray.first(where: { ($0.representedObject as? Int) == id }) {
            servicePopup.select(item)
            loadSelectedService()
        }
    }

    func createService(kind: TranslateServiceKind) throws {
        guard let store, [.chatCompletions, .httpJSON].contains(kind),
              let id = (1...16).first(where: { store.service($0) == nil }) else {
            status.stringValue = L10n.tr("TR_CONFIG_ERROR")
            return
        }
        let service = TranslateService(id: id, kind: kind,
            name: kind == .chatCompletions ? "Chat Completions" : "HTTP JSON",
            endpoint: kind == .chatCompletions ? "https://api.openai.com/v1/chat/completions" : "https://example.com/translate",
            model: "", account: "", authHeader: kind == .chatCompletions ? "Authorization" : "",
            optionsJSON: kind == .chatCompletions
                ? "{\"prompt\":\"Translate from ${source} to ${target}. Return only the translation.\"}"
                : "{\"body\":{\"text\":\"${text}\",\"source\":\"${source}\",\"target\":\"${target}\"},\"result\":\"/translatedText\"}",
            timeout: 30)
        try store.save(service)
        reloadServices(selectedID: id)
        loadSelectedService()
        status.stringValue = L10n.tr("TR_READY")
    }

    func saveCurrent() throws {
        guard let store, let id = selectedServiceID, var service = store.service(id) else { return }
        service.name = nameField.stringValue
        service.model = modelField.stringValue
        service.account = accountField.stringValue
        service.authHeader = headerField.stringValue
        service.timeout = Int(timeoutField.stringValue) ?? service.timeout
        service.optionsJSON = optionsText.string
        if custom(service) { service.endpoint = endpointField.stringValue }
        try store.saveKey(keyField.stringValue, serviceID: id, clear: clearKey.state == .on)
        try store.save(service)
        keyField.stringValue = ""
        clearKey.state = .off
        reloadServices(selectedID: id)
        status.stringValue = store.hasSavedKey(serviceID: id) ? title("TR_KEY_SAVED_SHORT") : L10n.tr("TR_READY")
        updateFieldAvailability(service)
    }

    func setDefaultCurrent() throws {
        guard let store, let id = selectedServiceID else { return }
        try store.setDefault(serviceID: id, source: selectedLanguage(sourcePopup), target: selectedLanguage(targetPopup))
        reloadServices(selectedID: id)
        status.stringValue = L10n.tr("TR_DEFAULT_BADGE")
    }

    func duplicateCurrent() throws {
        guard let store, let id = selectedServiceID, let source = store.service(id),
              let newID = (1...16).first(where: { store.service($0) == nil }) else { return }
        var copy = source
        copy.id = newID
        copy.name = source.name + " · " + title("TR_DUPLICATE")
        if !custom(source) {
            copy.kind = source.kind == .index ? .chatCompletions : .httpJSON
            if copy.kind == .httpJSON {
                copy.optionsJSON = "{\"body\":{\"text\":\"${text}\",\"source\":\"${source}\",\"target\":\"${target}\"},\"result\":\"/translatedText\"}"
            }
        }
        try store.save(copy)
        reloadServices(selectedID: newID)
        loadSelectedService()
        keyField.stringValue = ""
        clearKey.state = .off
        status.stringValue = L10n.tr("TR_UNSAVED_BADGE")
    }

    func testCurrent() async throws -> TranslateResult? {
        try saveCurrent()
        guard let store, let id = selectedServiceID, let service = store.service(id) else { return nil }
        status.stringValue = L10n.tr("TR_WORKING")
        let result = await store.translate("Hello, world!", service: service, source: "en", target: "zh-CN")
        status.stringValue = result.code == .ok
            ? result.text + String(format: " · %.0f ms", result.elapsedMilliseconds)
            : L10n.tr(errorKey(result.code))
        return result
    }

    func deleteCurrent() throws {
        guard let store, let id = selectedServiceID else { return }
        try store.delete(id)
        reloadServices(selectedID: store.preferences.defaultServiceID)
        loadSelectedService()
        status.stringValue = L10n.tr("TR_READY")
    }

    override func resetPage() {
        guard let store else { return }
        let id = store.service(TranslateServiceID.index) == nil ? -1 : TranslateServiceID.index
        do { try store.setDefault(serviceID: id, source: "auto", target: store.currentTargetLanguage()) }
        catch { status.stringValue = L10n.tr("TR_CONFIG_ERROR") }
        setLanguage(source: "auto", target: store.currentTargetLanguage())
        reloadServices(selectedID: id)
        loadSelectedService()
    }

    @objc private func selectionChanged() { loadSelectedService() }
    @objc private func addChatService() { do { try createService(kind: .chatCompletions) } catch { status.stringValue = L10n.tr("TR_CONFIG_ERROR") } }
    @objc private func addHTTPService() { do { try createService(kind: .httpJSON) } catch { status.stringValue = L10n.tr("TR_CONFIG_ERROR") } }
    @objc private func duplicateService() { do { try duplicateCurrent() } catch { status.stringValue = L10n.tr("TR_CONFIG_ERROR") } }
    @objc private func deleteServiceFromButton() {
        let alert = NSAlert()
        alert.messageText = title("TR_DELETE_CONFIRM")
        alert.addButton(withTitle: title("TR_DELETE"))
        alert.addButton(withTitle: title("TR_CANCEL"))
        guard alert.runModal() == .alertFirstButtonReturn else { return }
        do { try deleteCurrent() } catch { status.stringValue = L10n.tr("TR_CONFIG_ERROR") }
    }
    @objc private func saveFromButton() { do { try saveCurrent() } catch { status.stringValue = L10n.tr("TR_KEY_ERROR") } }
    @objc private func setDefaultFromButton() { do { try setDefaultCurrent() } catch { status.stringValue = L10n.tr("TR_CONFIG_ERROR") } }
    @objc private func testServiceFromButton() {
        Task {
            do { _ = try await testCurrent() }
            catch { status.stringValue = L10n.tr("TR_CONFIG_ERROR") }
        }
    }
    @objc private func openHotkeys() { onHotkeys() }

    private var selectedServiceID: Int? {
        guard let id = servicePopup.selectedItem?.representedObject as? Int, id >= 0 else { return nil }
        return id
    }

    private func fieldRow(_ key: String, _ field: NSTextField) {
        let label = NSTextField(labelWithString: title(key))
        row(label, field)
        field.setAccessibilityTitleUIElement(label)
    }

    private func configureLanguagePopup(_ popup: NSPopUpButton, key: String) {
        popup.addItem(withTitle: title("TR_AUTO"))
        popup.lastItem?.representedObject = "auto"
        for code in ["zh-CN", "zh-TW", "en", "ja", "ko", "fr", "de", "es", "ru"] {
            popup.addItem(withTitle: code)
            popup.lastItem?.representedObject = code
        }
        popup.setAccessibilityLabel(title(key))
        popup.target = self
        popup.action = #selector(languageChanged)
    }

    @objc private func languageChanged() {
        guard let store else { return }
        do { try store.setDefault(serviceID: store.preferences.defaultServiceID,
                                  source: selectedLanguage(sourcePopup), target: selectedLanguage(targetPopup)) }
        catch { status.stringValue = L10n.tr("TR_CONFIG_ERROR") }
    }

    private func selectedLanguage(_ popup: NSPopUpButton) -> String {
        popup.selectedItem?.representedObject as? String ?? "auto"
    }

    private func setLanguage(source: String, target: String) {
        for (popup, code) in [(sourcePopup, source), (targetPopup, target)] {
            if let item = popup.itemArray.first(where: { ($0.representedObject as? String) == code }) { popup.select(item) }
            else { popup.selectItem(at: 0) }
        }
    }

    private func reloadServices(selectedID: Int?) {
        guard let store else { return }
        servicePopup.removeAllItems()
        for service in store.preferences.services.sorted(by: { order($0.id) < order($1.id) }) {
            let marker = service.id == store.preferences.defaultServiceID ? " · " + title("TR_DEFAULT_BADGE") : ""
            servicePopup.addItem(withTitle: service.name + marker)
            servicePopup.lastItem?.representedObject = service.id
        }
        if let selectedID, let item = servicePopup.itemArray.first(where: { ($0.representedObject as? Int) == selectedID }) {
            servicePopup.select(item)
        } else {
            servicePopup.selectItem(at: min(0, servicePopup.numberOfItems - 1))
        }
        loadSelectedService()
    }

    private func loadSelectedService() {
        guard let store, let id = selectedServiceID, let service = store.service(id) else {
            kindLabel.stringValue = ""
            for field in [nameField, endpointField, modelField, accountField, headerField, timeoutField, keyField] { field.stringValue = "" }
            optionsText.string = ""
            setControlsEnabled(false)
            return
        }
        kindLabel.stringValue = kindName(service.kind)
        accountField.setAccessibilityLabel(service.kind == .baidu ? title("TR_BAIDU_APPID")
            : service.kind == .microsoft ? title("TR_REGION") : title("TR_YOUDAO_APP_ID"))
        nameField.stringValue = service.name
        endpointField.stringValue = service.endpoint
        modelField.stringValue = service.model
        accountField.stringValue = service.account
        headerField.stringValue = service.authHeader
        timeoutField.stringValue = String(service.timeout)
        optionsText.string = service.optionsJSON
        keyField.stringValue = ""
        clearKey.state = .off
        setControlsEnabled(true)
        updateFieldAvailability(service)
        status.stringValue = store.hasSavedKey(serviceID: id) ? title("TR_KEY_SAVED_SHORT") : L10n.tr("TR_READY")
    }

    private func updateFieldAvailability(_ service: TranslateService) {
        endpointField.isEnabled = custom(service)
        modelField.isEnabled = service.kind == .index || service.kind == .chatCompletions
        accountField.isEnabled = [.youdao, .baidu, .microsoft].contains(service.kind)
        headerField.isEnabled = custom(service)
        optionsText.isEditable = custom(service)
    }

    private func setControlsEnabled(_ enabled: Bool) {
        for control in [nameField as NSControl, endpointField, modelField, accountField, headerField,
                        timeoutField, keyField, clearKey, duplicateButton, deleteButton, defaultButton,
                        testButton, saveButton, servicePopup, sourcePopup, targetPopup] { control.isEnabled = enabled }
        optionsText.isEditable = enabled
    }

    private func custom(_ service: TranslateService) -> Bool {
        TranslateServiceID.custom.contains(service.id)
    }

    private func order(_ id: Int) -> Int {
        TranslateServiceID.builtInOrder.firstIndex(of: id) ?? (5 + id)
    }

    private func kindName(_ kind: TranslateServiceKind) -> String {
        switch kind {
        case .index: return "Index-Translate"
        case .google: return "Google"
        case .youdao: return title("TR_YOUDAO_NAME")
        case .baidu: return title("TR_BAIDU_NAME")
        case .microsoft: return title("TR_MICROSOFT_BUILTIN")
        case .chatCompletions: return title("TR_ADD_CHAT")
        case .httpJSON: return title("TR_ADD_HTTP")
        }
    }

    private func errorKey(_ code: TranslateErrorCode) -> String {
        switch code {
        case .ok: return "TR_SUCCESS"
        case .cancel: return "TR_CANCELLED"
        case .network: return "TR_NETWORK"
        case .status: return "TR_HTTP_ERROR"
        case .json: return "TR_PARSE_ERROR"
        case .config: return "TR_CONFIG_ERROR"
        case .empty: return "TR_EMPTY"
        case .limit: return "TR_LIMIT"
        case .secret: return "TR_KEY_ERROR"
        case .layout: return "TR_PIC_LAYOUT"
        case .offlineMissing, .offlineLanguage, .offlineFailed, .offlineInstall, .paragraph: return "TR_CONFIG_ERROR"
        }
    }
}
