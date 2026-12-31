import AppKit

@MainActor final class TranslateSettingsView: SettingsPage {
    private let store: TranslateSettingsProviding?
    private let onHotkeys: () -> Void
    private lazy var servicePopup = popup([], selected: -1, action: #selector(selectionChanged))
    private lazy var sourcePopup = popup([], selected: -1, action: #selector(languageChanged))
    private lazy var targetPopup = popup([], selected: -1, action: #selector(languageChanged))
    private let kindLabel = NSTextField(labelWithString: "")
    private let nameField = NSTextField()
    private let endpointField = NSTextField()
    private let modelField = NSTextField()
    private let accountField = NSTextField()
    private let accountLabel = NSTextField(labelWithString: "")
    private lazy var authPopup = popup([], selected: -1, action: #selector(authenticationChanged))
    private let headerField = NSTextField()
    private let timeoutField = NSTextField()
    let keyField = NSSecureTextField()
    let clearKey = SettingsButton(checkboxWithTitle: "", target: nil, action: nil)
    private let optionsText = NSTextView()
    private let status = NSTextField(labelWithString: "")
    private var duplicateButton = NSButton()
    private var deleteButton = NSButton()
    private var saveButton = NSButton()
    private var defaultButton = NSButton()
    private var testButton = NSButton()
    private var testTask: Task<Void, Never>?
    private var testGeneration = 0

#if MICA_SELF_TEST
    var s8bDeleteEnabled: Bool { deleteButton.isEnabled }
    var s8bTestRunning: Bool { testTask != nil }
    var s8bTestEnabled: Bool { testButton.isEnabled }
    var s8bStatusText: String { status.stringValue }
    var s8bTestButton: NSButton { testButton }
#endif

    init(store: TranslateSettingsProviding?, onHotkeys: @escaping () -> Void) {
        self.store = store
        self.onHotkeys = onHotkeys
        super.init()
        spacing = 6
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
        TranslateConfig.fillLanguages(sourcePopup, source: true)
        TranslateConfig.fillLanguages(targetPopup, source: false)
        sourcePopup.widthAnchor.constraint(equalToConstant: 155).isActive = true
        targetPopup.widthAnchor.constraint(equalToConstant: 155).isActive = true
        row(NSTextField(labelWithString: title("TR_SRC_LANG")), sourcePopup)
        row(NSTextField(labelWithString: title("TR_DST_LANG")), targetPopup)

        let configHeading = NSTextField(labelWithString: title("TR_CONFIG_HEAD"))
        configHeading.font = .boldSystemFont(ofSize: 13)
        addArrangedSubview(configHeading)
        row(NSTextField(labelWithString: title("TR_TYPE")), kindLabel)
        fieldRow("TR_NAME", nameField)
        fieldRow("TR_URL", endpointField)
        fieldRow("TR_MODEL", modelField)
        accountLabel.stringValue = title("TR_YOUDAO_APP_ID")
        row(accountLabel, accountField)
        row(NSTextField(labelWithString: title("TR_AUTH")), authPopup, headerField)
        authPopup.setAccessibilityLabel(title("TR_AUTH"))
        authPopup.widthAnchor.constraint(equalToConstant: 164).isActive = true
        fieldRow("TR_TIMEOUT", timeoutField)
        fieldRow("TR_KEY", keyField)
        clearKey.title = title("TR_CLEAR_KEY")
        clearKey.setAccessibilityLabel(clearKey.title)
        addArrangedSubview(clearKey)
        let optionsLabel = NSTextField(labelWithString: title("TR_ADV_OPTIONS"))
        optionsLabel.font = .systemFont(ofSize: 12)
        optionsText.isRichText = false
        optionsText.isAutomaticQuoteSubstitutionEnabled = false
        optionsText.isAutomaticDashSubstitutionEnabled = false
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
        let finalActions = NSStackView(views: [defaultButton, testButton, saveButton])
        finalActions.alignment = .centerY
        finalActions.spacing = 8
        status.textColor = .secondaryLabelColor
        status.setAccessibilityElement(true)
        status.setAccessibilityRole(.staticText)
        addArrangedSubview(finalActions)
        status.lineBreakMode = .byTruncatingTail
        status.widthAnchor.constraint(equalToConstant: rowWidth).isActive = true
        addArrangedSubview(status)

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
        endpointField.font = .systemFont(ofSize: 11)
        endpointField.cell?.lineBreakMode = .byTruncatingMiddle
        modelField.widthAnchor.constraint(equalToConstant: 350).isActive = true
        accountField.widthAnchor.constraint(equalToConstant: 316).isActive = true
        headerField.widthAnchor.constraint(equalToConstant: 178).isActive = true
        headerField.font = .systemFont(ofSize: 11)
        timeoutField.widthAnchor.constraint(equalToConstant: 80).isActive = true
        keyField.widthAnchor.constraint(equalToConstant: 350).isActive = true
        optionsScroll.widthAnchor.constraint(equalToConstant: 350).isActive = true

        guard let store else {
            servicePopup.addItem(withTitle: "—")
            setControlsEnabled(false)
            return
        }
        reloadServices(selectedID: store.preferences.defaultServiceID)
        setLanguage(source: store.preferences.sourceLanguage, target: store.preferences.targetLanguage)
    }

    required init?(coder: NSCoder) { fatalError() }

    deinit {
        testTask?.cancel()
        testGeneration += 1
    }

    override func viewWillMove(toWindow newWindow: NSWindow?) {
        if newWindow == nil { cancelServiceTest() }
        super.viewWillMove(toWindow: newWindow)
    }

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
        try store.save(service, key: "", clear: true)
        reloadServices(selectedID: id)
        status.stringValue = L10n.tr("TR_READY")
    }

    private func editedService() throws -> TranslateService {
        guard let id = selectedServiceID, var service = store?.service(id),
              let timeout = Int(timeoutField.stringValue) else { throw TranslateErrorCode.config }
        service.name = nameField.stringValue
        service.model = modelField.stringValue
        service.account = accountField.stringValue
        service.timeout = timeout
        service.optionsJSON = optionsText.string
        if service.isCustomEndpoint {
            service.endpoint = endpointField.stringValue
            if authPopup.indexOfSelectedItem == 2 &&
                (headerField.stringValue.isEmpty || headerField.stringValue.caseInsensitiveCompare("Authorization") == .orderedSame) {
                throw TranslateErrorCode.config
            }
            service.authHeader = headerField.stringValue
        }
        return service
    }

    func saveCurrent() throws {
        guard let store else { return }
        let service = try editedService()
        try store.save(service, key: keyField.stringValue, clear: clearKey.state == .on)
        reloadServices(selectedID: service.id)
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
        if source.kind == .index { copy.kind = .chatCompletions }
        try store.save(copy, key: "", clear: true)
        reloadServices(selectedID: newID)
    }

    func testCurrent() async throws -> TranslateResult? {
        guard let store, selectedServiceID != nil else { return nil }
        let service = try editedService()
        let key = clearKey.state == .on ? "" : keyField.stringValue.isEmpty ? nil : keyField.stringValue
        status.stringValue = L10n.tr("TR_WORKING")
        testButton.isEnabled = false
        let result = await store.test(service, key: key)
        testButton.isEnabled = selectedServiceID != nil
        guard selectedServiceID == service.id else { return result }
        let message = result.code == .ok ? result.text : L10n.tr(result.code.messageKey)
        status.stringValue = message + String(format: " · %.0f ms", result.elapsedMilliseconds)
        status.toolTip = status.stringValue
        return result
    }

    func deleteCurrent() throws {
        guard let store, let id = selectedServiceID else { return }
        try store.delete(id)
        reloadServices(selectedID: store.preferences.defaultServiceID)
        status.stringValue = L10n.tr("TR_READY")
    }

    override func resetPage() {
        guard let store else { return }
        let id = store.service(TranslateServiceID.index) == nil ? -1 : TranslateServiceID.index
        do { try store.setDefault(serviceID: id, source: "auto", target: TranslateConfig.interfaceLanguage) }
        catch { status.stringValue = L10n.tr("TR_CONFIG_ERROR") }
        setLanguage(source: "auto", target: TranslateConfig.interfaceLanguage)
        reloadServices(selectedID: id)
    }

    @objc private func selectionChanged() { loadSelectedService() }
    @objc private func authenticationChanged() {
        let index = authPopup.indexOfSelectedItem
        headerField.isEnabled = index == 2
        headerField.stringValue = ["", "Authorization", "X-API-Key"][index]
        keyField.isEnabled = index != 0
        if index == 0 { keyField.stringValue = "" }
    }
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
    @objc private func saveFromButton() {
        do { try saveCurrent() }
        catch { status.stringValue = L10n.tr((error as? TranslateErrorCode)?.messageKey ?? "TR_CONFIG_ERROR") }
    }
    @objc private func setDefaultFromButton() { do { try setDefaultCurrent() } catch { status.stringValue = L10n.tr("TR_CONFIG_ERROR") } }
    @objc private func testServiceFromButton() {
        cancelServiceTest()
        guard let store, selectedServiceID != nil else { return }
        do {
            let service = try editedService()
            let key = clearKey.state == .on ? "" : keyField.stringValue.isEmpty ? nil : keyField.stringValue
            let generation = testGeneration
            status.stringValue = L10n.tr("TR_WORKING")
            testButton.isEnabled = false
            testTask = Task { [weak self, store] in
                let result = await store.test(service, key: key)
                guard !Task.isCancelled, let self, self.testGeneration == generation else { return }
                self.testTask = nil
                self.testButton.isEnabled = self.selectedServiceID != nil
                guard self.selectedServiceID == service.id else { return }
                let message = result.code == .ok ? result.text : L10n.tr(result.code.messageKey)
                self.status.stringValue = message + String(format: " · %.0f ms", result.elapsedMilliseconds)
                self.status.toolTip = self.status.stringValue
            }
        } catch {
            status.stringValue = L10n.tr((error as? TranslateErrorCode)?.messageKey ?? "TR_CONFIG_ERROR")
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
            popup.selectItem(at: popup.indexOfItem(withRepresentedObject: code))
        }
    }

    private func reloadServices(selectedID: Int) {
        guard let store else { return }
        TranslateConfig.fillServices(servicePopup, preferences: store.preferences, selectedID: selectedID)
        loadSelectedService()
    }

    private func loadSelectedService() {
        cancelServiceTest()
        status.toolTip = nil
        authPopup.removeAllItems()
        guard let store, let id = selectedServiceID, let service = store.service(id) else {
            kindLabel.stringValue = ""
            for field in [nameField, endpointField, modelField, accountField, headerField, timeoutField, keyField] { field.stringValue = "" }
            optionsText.string = ""
            setControlsEnabled(false)
            servicePopup.isEnabled = servicePopup.numberOfItems > 1
            return
        }
        kindLabel.stringValue = kindName(service.kind)
        accountLabel.stringValue = service.kind == .baidu ? title("TR_BAIDU_APPID")
            : service.kind == .microsoft ? title("TR_REGION") : title("TR_YOUDAO_APP_ID")
        accountField.setAccessibilityLabel(accountLabel.stringValue)
        nameField.stringValue = service.name
        endpointField.stringValue = service.endpoint
        modelField.stringValue = service.model
        accountField.stringValue = service.account
        headerField.stringValue = service.kind == .microsoft ? "Ocp-Apim-Subscription-Key" : service.authHeader
        if service.isCustomEndpoint {
            authPopup.addItems(withTitles: [title("TR_NO_AUTH"), "Bearer", title("TR_HEADER")])
            let bearer = service.authHeader.caseInsensitiveCompare("Authorization") == .orderedSame
            authPopup.selectItem(at: service.authHeader.isEmpty ? 0 : bearer ? 1 : 2)
        }
        if !service.isCustomEndpoint {
            let methods: [TranslateServiceKind: String] = [.youdao: "SHA-256 v3", .baidu: "MD5", .microsoft: title("TR_HEADER")]
            authPopup.addItem(withTitle: methods[service.kind] ?? title("TR_NO_AUTH"))
        }
        timeoutField.stringValue = String(service.timeout)
        optionsText.string = service.optionsJSON
        keyField.stringValue = ""
        clearKey.state = .off
        setControlsEnabled(true)
        updateFieldAvailability(service)
        status.stringValue = clearKey.isEnabled && store.hasSavedKey(serviceID: id) ? title("TR_KEY_SAVED_SHORT") : L10n.tr("TR_READY")
    }

    private func updateFieldAvailability(_ service: TranslateService) {
        duplicateButton.isEnabled = service.kind != .google
        deleteButton.isEnabled = TranslateServiceID.custom.contains(service.id)
        keyField.isEnabled = service.usesCredential
        clearKey.isEnabled = service.isCustomEndpoint || service.usesCredential
        endpointField.isEnabled = service.isCustomEndpoint
        endpointField.toolTip = service.endpoint
        modelField.isEnabled = service.isCustomEndpoint
        accountField.isEnabled = [.youdao, .baidu, .microsoft].contains(service.kind)
        authPopup.isEnabled = service.isCustomEndpoint
        headerField.isEnabled = service.isCustomEndpoint && authPopup.indexOfSelectedItem == 2
        optionsText.isEditable = service.isCustomEndpoint
    }

    private func cancelServiceTest() {
        testTask?.cancel()
        testTask = nil
        testGeneration += 1
    }

    private func setControlsEnabled(_ enabled: Bool) {
        for control in [nameField as NSControl, endpointField, modelField, accountField, headerField,
                        timeoutField, keyField, clearKey, duplicateButton, deleteButton, defaultButton,
                        testButton, saveButton, servicePopup, sourcePopup, targetPopup, authPopup] { control.isEnabled = enabled }
        optionsText.isEditable = enabled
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
}
