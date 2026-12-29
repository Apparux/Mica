import AppKit

@objc private protocol EditActions {
    func undo(_ sender: Any?)
    func redo(_ sender: Any?)
}

@MainActor final class AppDelegate: NSObject, NSApplicationDelegate, NSMenuDelegate {
    private let item = NSStatusBar.system.statusItem(withLength: NSStatusItem.squareLength)
    private lazy var screenshot = NSMenuItem()
    private lazy var recognize = NSMenuItem()
    private lazy var privacy = NSMenuItem()
    private lazy var quick = NSMenuItem()
    private lazy var delay = NSMenuItem()
    private lazy var picker = NSMenuItem()
    private lazy var record = NSMenuItem()
    private lazy var pauseRecord = NSMenuItem()
    private lazy var endRecord = NSMenuItem()
    private lazy var pin = NSMenuItem()
    private lazy var pinsGroup = NSMenuItem()
    private lazy var restorePins = NSMenuItem()
    private lazy var permission = NSMenuItem()
    private lazy var disable = NSMenuItem()
    private lazy var preferences = NSMenuItem()
    private var settings: SettingsWindowController?
    private var pins: PinManager?
    private var disabledBeforeRecording: Bool?
    private lazy var quit = NSMenuItem()
    let hotkeys = GlobalHotkeyManager()
    let statusMenu = NSMenu()
    private(set) lazy var coordinator: CaptureCoordinator = {
        let capture = CaptureCoordinator()
        capture.onRecordChange = { [weak self] in
            guard let self else { return }
            if self.coordinator.recording?.state == .ready { self.settings?.close() }
            if !self.statusMenu.items.isEmpty { self.refreshMenu() }
        }
        return capture
    }()
    private lazy var guide = PermissionGuideWindowController { [weak self] in self?.restart() }

    func applicationDidFinishLaunching(_ notification: Notification) {
        let config = AppConfig.shared
        if let index = args.firstIndex(of: "--measure-s6") {
            guard AppConfig.defaultsSuite != nil, args.indices.contains(index + 1) else {
                FileHandle.standardError.write(Data("Measurement needs an isolated suite and a mode.\n".utf8))
                exit(1)
            }
            Task {
                do {
                    try await measureS6(args[index + 1])
                    NSApp.terminate(nil)
                } catch {
                    FileHandle.standardError.write(Data("--measure-s6 failed: \(error)\n".utf8))
                    exit(1)
                }
            }
            return
        }
        config.applyTheme()
        installMainMenu()
        let icon = NSImage(systemSymbolName: "camera.viewfinder", accessibilityDescription: "Mica")
        icon?.isTemplate = true
        item.button?.image = icon

        statusMenu.delegate = self
        coordinator.countdown.onChange = { [weak self] in self?.refreshDelay() }
        coordinator.visiblePinWindowIDs = { [weak self] in self?.pins?.visibleWindowIDs ?? [] }
        coordinator.onPin = { [weak self] img, space, scale, frame, text, codes in
            guard let self else { return }
            let zoom = self.coordinator.isScrollActive ? Float(frame.width * scale / CGFloat(img.raw.w)) : 1
            self.ensurePinManager().addCapturePin(img: img, colorSpace: space, originScale: scale, frame: frame,
                                                 initialZoom: zoom, text: text, codes: codes)
        }
        item.menu = statusMenu
        NotificationCenter.default.addObserver(self, selector: #selector(refreshMenu),
                                               name: .micaLanguageDidChange, object: nil)
        hotkeys.onTrigger = { [weak self] action in self?.handle(action) }
        hotkeys.hasClickThroughPins = { [weak self] in self?.pins?.hasClickThroughPins == true }
        hotkeys.onConflict = { [weak self] keys in self?.warn(keys) }
        hotkeys.registerHotkeys()

        if let index = args.firstIndex(of: "--measure-s1") {
            guard AppConfig.defaultsSuite != nil, args.indices.contains(index + 1), PermissionState.granted else {
                FileHandle.standardError.write(Data("Measurement needs an isolated suite and screen recording access.\n".utf8))
                exit(1)
            }
            Task {
                do {
                    try await measureS1(args[index + 1], capture: { self.handle(.capture) }, preferences: {
                        self.presentSettings(.general)
                        return self.settings!
                    })
                    NSApp.terminate(nil)
                } catch {
                    FileHandle.standardError.write(Data("S1 measurement failed: \(error)\n".utf8))
                    exit(1)
                }
            }
            return
        }

        if let index = args.firstIndex(where: { ["--measure-s2", "--measure-s3", "--measure-s4", "--measure-s5"].contains($0) }) {
            guard AppConfig.defaultsSuite != nil, args.indices.contains(index + 1) else {
                FileHandle.standardError.write(Data("Measurement needs an isolated suite and a mode.\n".utf8))
                exit(1)
            }
            let offline = args[index] == "--measure-s5" && args[index + 1] != "latency"
            guard offline || PermissionState.granted else {
                FileHandle.standardError.write(Data("Measurement needs an isolated suite and screen recording access.\n".utf8))
                exit(1)
            }
            Task {
                do {
                    if args[index] == "--measure-s6" {
                        try await measureS6(args[index + 1])
                        NSApp.terminate(nil)
                        return
                    }
                    if offline {
                        try await measureS5(args[index + 1])
                        NSApp.terminate(nil)
                        return
                    }
                    if args[index] == "--measure-s4", args[index + 1] != "latency" {
                        try await measureS4D(args[index + 1])
                        NSApp.terminate(nil)
                        return
                    }
                    let pins: (() -> PinManager)? = args[index] == "--measure-s3" ? { self.ensurePinManager() } : nil
                    try await measureEditing(args[index + 1], pins: pins, capture: { self.handle(.capture) }, preferences: { tab in
                        self.presentSettings(tab)
                        return self.settings!
                    })
                    NSApp.terminate(nil)
                } catch {
                    FileHandle.standardError.write(Data("\(args[index]) failed: \(error)\n".utf8))
                    exit(1)
                }
            }
            return
        }

        if CommandLine.arguments.contains("--recheck") || (!config.onboardingShown && !PermissionState.granted) {
            showGuide()
        }
    }

    func applicationShouldTerminate(_ sender: NSApplication) -> NSApplication.TerminateReply {
        return coordinator.endSessions { sender.reply(toApplicationShouldTerminate: true) }
    }

    func applicationWillTerminate(_ notification: Notification) {
        pins?.closeAll(preservingEdits: false)
    }

    func menuNeedsUpdate(_ menu: NSMenu) {
        defer { refreshMenu() }
        guard menu.items.isEmpty else { return }
        for (entry, action) in [(screenshot, HotkeyAction.capture), (recognize, .ocr),
                                (quick, .quickCapture), (picker, .colorPicker), (record, .record)] {
            entry.target = self
            entry.action = #selector(menuCapture(_:))
            entry.representedObject = action
        }
        pauseRecord.target = self
        pauseRecord.action = #selector(togglePause)
        endRecord.target = self
        endRecord.action = #selector(stopRecording)
        privacy.target = self
        privacy.action = #selector(menuPrivacy)
        pin.target = self
        pin.action = #selector(menuPinFromPasteboard)
        restorePins.target = self
        restorePins.action = #selector(menuRestorePins)
        delay.target = self
        permission.target = self
        permission.action = #selector(showGuide)
        disable.target = self
        disable.action = #selector(toggleHotkeys)
        preferences.target = self
        preferences.action = #selector(showSettings)
        preferences.keyEquivalent = ","
        quit.action = #selector(NSApplication.terminate(_:))
        quit.keyEquivalent = "q"
        menu.items = [screenshot, recognize, quick, delay, privacy, picker, record, pauseRecord, endRecord,
                      pin, restorePins, pinsGroup, .separator(), permission, disable, preferences, .separator(), quit]
    }

    private func title(_ key: String, for action: HotkeyAction) -> String {
        let binding = HotkeyBinding(AppConfig.shared[action])?.displayString ?? ""
        let name = L10n.tr(key).trimmingCharacters(in: CharacterSet(charactersIn: " :"))
        return name + (binding.isEmpty ? "" : "    " + binding)
    }

    private func refreshDelay() {
        let remaining = coordinator.countdown.secondsRemaining
        if remaining > 0 {
            delay.submenu = nil
            delay.action = #selector(cancelDelay)
            delay.title = L10n.format("M_DELAY_CANCEL", remaining)
            return
        }
        delay.title = title("M_DELAY_CAPTURE", for: .delayedCapture)
        delay.action = nil
        let choices = NSMenu()
        let seconds = AppConfig.shared.defaults.integer(forKey: "capture_delay")
        let presets = [3, 5, 10]
        for value in presets.contains(seconds) ? presets : [seconds] + presets {
            let entry = choices.addItem(withTitle: L10n.format("C_DELAY_SEC", value),
                                        action: #selector(menuCapture(_:)), keyEquivalent: "")
            entry.target = self
            entry.representedObject = HotkeyAction.delayedCapture
            entry.tag = value
        }
        delay.submenu = choices
    }

    private func refreshPinsSubmenu() {
        restorePins.title = L10n.tr("M_UNTHROUGH_PINS")
        restorePins.isHidden = pins?.hasClickThroughPins != true
        let count = pins?.count ?? 0
        guard count > 0 else {
            pinsGroup.isHidden = true
            pinsGroup.submenu = nil
            return
        }
        pinsGroup.isHidden = false
        pinsGroup.title = L10n.tr("TRAY_PINS")
        let sub = NSMenu()
        let toggleKey = (pins?.anyVisible == true) ? "M_HIDE_PINS" : "M_SHOW_PINS"
        let toggleItem = sub.addItem(withTitle: title(toggleKey, for: .togglePins),
                                     action: #selector(menuToggleAllPins), keyEquivalent: "")
        toggleItem.target = self
        let closeAllItem = sub.addItem(withTitle: L10n.tr("M_CLOSE_PINS"),
                                       action: #selector(menuCloseAllPins), keyEquivalent: "")
        closeAllItem.target = self
        pinsGroup.submenu = sub
    }

    @objc private func refreshMenu() {
        let state = coordinator.recording?.state
        for item in [screenshot, recognize, quick, delay, privacy, picker, pin, preferences, record] {
            item.isHidden = coordinator.isScrollActive || state != nil
        }
        record.title = title("P_RECORD", for: .record)
        pauseRecord.title = L10n.tr(state == .paused ? "REC_TRAY_RESUME" : "REC_TRAY_PAUSE")
        endRecord.title = title("REC_TRAY_END", for: .record)
        pauseRecord.isHidden = state?.live != true
        endRecord.isHidden = state?.live != true
        privacy.title = L10n.tr("PRIVACY_CAPTURE")
        screenshot.title = title("M_CAPTURE", for: .capture)
        recognize.title = title("SC_OCR", for: .ocr)
        quick.title = title("H_QUICK", for: .quickCapture)
        picker.title = title("P_PICKER", for: .colorPicker)
        pin.title = title("M_PIN", for: .pin)
        refreshDelay()
        refreshPinsSubmenu()
        permission.title = L10n.tr("MAC_PERM_MENU_WARN")
        permission.isHidden = PermissionState.granted
        disable.title = L10n.tr("M_DISABLE_HK")
        disable.state = hotkeys.isTemporarilyDisabled ? .on : .off
        preferences.title = L10n.tr("M_SETTINGS").replacingOccurrences(of: "...", with: "…")
        quit.title = L10n.tr("M_EXIT")
    }

    func installMainMenu() {
        let main = NSMenu()
        let appItem = NSMenuItem()
        let appMenu = NSMenu()
        let prefs = appMenu.addItem(withTitle: L10n.tr("M_SETTINGS").replacingOccurrences(of: "...", with: "…"),
                                    action: #selector(showSettings), keyEquivalent: ",")
        prefs.target = self
        appMenu.addItem(withTitle: L10n.tr("SC_CANCEL"), action: #selector(NSWindow.performClose(_:)), keyEquivalent: "w")
        appMenu.addItem(.separator())
        appMenu.addItem(withTitle: L10n.tr("M_EXIT"), action: #selector(NSApplication.terminate(_:)), keyEquivalent: "q")
        appItem.submenu = appMenu
        main.addItem(appItem)

        let editItem = NSMenuItem()
        let editMenu = NSMenu(title: "Edit")
        editMenu.addItem(withTitle: "Undo", action: #selector(EditActions.undo(_:)), keyEquivalent: "z")
        let redo = editMenu.addItem(withTitle: "Redo", action: #selector(EditActions.redo(_:)), keyEquivalent: "z")
        redo.keyEquivalentModifierMask = [.command, .shift]
        editMenu.addItem(.separator())
        editMenu.addItem(withTitle: "Cut", action: #selector(NSText.cut(_:)), keyEquivalent: "x")
        editMenu.addItem(withTitle: "Copy", action: #selector(NSText.copy(_:)), keyEquivalent: "c")
        editMenu.addItem(withTitle: "Paste", action: #selector(NSText.paste(_:)), keyEquivalent: "v")
        editMenu.addItem(withTitle: "Select All", action: #selector(NSText.selectAll(_:)), keyEquivalent: "a")
        editItem.submenu = editMenu
        main.addItem(editItem)
        NSApp.mainMenu = main
    }

    @objc func showSettings() {
        guard !coordinator.isOverlayActive else { return }
        presentSettings()
    }

    private func presentSettings(_ tab: SettingsWindowController.Tab? = nil) {
        guard coordinator.recording == nil, !coordinator.isScrollActive else { return }
        if let settings {
            settings.present(tab)
            return
        }
        let controller = SettingsWindowController()
        controller.onClose = { [weak self] in self?.settings = nil }
        controller.conflict = { [weak self] action in self?.hotkeys.status[action] == .conflict }
        controller.onRecording = { [weak self] active in
            guard let self else { return }
            if active {
                disabledBeforeRecording = hotkeys.isTemporarilyDisabled
                hotkeys.isTemporarilyDisabled = true
                return
            }
            hotkeys.isTemporarilyDisabled = disabledBeforeRecording!
            disabledBeforeRecording = nil
            refreshMenu()
        }
        settings = controller
        controller.present(tab)
    }

    @objc private func showGuide() {
        AppConfig.shared.onboardingShown = true
        guide.present()
    }

    private func restart() {
        let disabled = hotkeys.isTemporarilyDisabled
        hotkeys.isTemporarilyDisabled = true
        Task {
            do { try await PermissionState.restart() }
            catch {
                hotkeys.isTemporarilyDisabled = disabled
                NSApp.presentError(error)
            }
        }
    }

    @objc private func toggleHotkeys() {
        hotkeys.isTemporarilyDisabled.toggle()
        refreshMenu()
    }

    @objc private func cancelDelay() {
        coordinator.countdown.cancel()
    }

    func ensurePinManager() -> PinManager {
        if let pins { return pins }
        let manager = PinManager { LiveTextSession() }
        manager.scanQr = QrScanner.scan
        manager.detectPrivacy = PrivacyRedactor.detect
        manager.showToast = { OcrToastPanel.show($0, near: $1) }
        manager.makeEditor = { image, space, scale in
            let editor = AnnotationSession(baseImg: image, colorSpace: space, scale: scale, annotations: [], isPictureMode: true)
            editor?.makeOcrPanel = { OcrPanelController() }
            return editor
        }
        manager.onConfirmDiscard = OverlayDialogs.confirmExit
        manager.onStateChanged = { [weak self] in
            guard let self, !self.statusMenu.items.isEmpty else { return }
            self.refreshPinsSubmenu()
        }
        manager.throughHotkey = { [weak self] in
            guard self?.hotkeys.status[.pinThrough] == .registered else { return nil }
            return HotkeyBinding(AppConfig.shared[.pinThrough])?.displayString
        }
        manager.onSave = { [weak self] image, quartzCenter in
            try self?.coordinator.presentSaveDialog(image, quartzCenter: quartzCenter) == true
        }
        manager.onOpenPreferences = { [weak self] in self?.presentSettings(.pin) }
        pins = manager
        return manager
    }

    @objc private func menuPinFromPasteboard() {
        ensurePinManager().pinFromPasteboard()
    }

    @objc private func menuToggleAllPins() {
        pins?.toggleAllVisibility()
    }

    @objc private func menuRestorePins() {
        pins?.disableAllClickThrough()
    }

    @objc private func menuCloseAllPins() {
        pins?.closeAll()
    }

    @objc private func togglePause() { coordinator.recording?.togglePause() }
    @objc private func stopRecording() { coordinator.recording?.stop() }

    @objc private func menuPrivacy() {
        DispatchQueue.main.asyncAfter(deadline: .now() + .milliseconds(180)) {
            guard PermissionState.granted else {
                self.showGuide()
                return
            }
            self.coordinator.performOnSelection(.privacy)
        }
    }

    @objc private func menuCapture(_ sender: NSMenuItem) {
        let action = sender.representedObject as! HotkeyAction
        let seconds = sender.tag
        DispatchQueue.main.asyncAfter(deadline: .now() + .milliseconds(180)) { self.handle(action, seconds: seconds) }
    }

    private func handle(_ action: HotkeyAction, seconds: Int? = nil) {
        guard !coordinator.isScrollActive || action == .pinThrough else { return }
        if coordinator.recording != nil && action != .pinThrough {
            if action == .record { coordinator.toggleRecording() }
            return
        }
        switch action {
        case .pin:
            if coordinator.pinActiveOverlayIfNeeded() { return }
            ensurePinManager().pinFromPasteboard()
            return
        case .togglePins:
            pins?.toggleAllVisibility()
            return
        case .pinThrough:
            if pins?.hasClickThroughPins == true || !coordinator.isOverlayActive {
                pins?.handleThroughHotkey()
            }
            return
        case .capture, .captureAndCopy, .quickCapture, .delayedCapture, .colorPicker, .ocr, .ocrCopy, .record:
            break
        }
        guard PermissionState.granted else {
            showGuide()
            return
        }
        switch action {
        case .capture: coordinator.startCapture()
        case .captureAndCopy: coordinator.startCapture(mode: .copyOnSelect)
        case .quickCapture: coordinator.quickCapture()
        case .delayedCapture:
            coordinator.startCountdown(seconds: seconds ?? AppConfig.shared.defaults.integer(forKey: "capture_delay"))
        case .colorPicker: coordinator.startCapture(mode: .colorPicker)
        case .ocr: coordinator.performOnSelection(.ocrPanel)
        case .ocrCopy: coordinator.performOnSelection(.ocrCopy)
        case .record: coordinator.toggleRecording()
        case .pin, .togglePins, .pinThrough: break
        }
    }

    private func warn(_ keys: [String]) {
        if disabledBeforeRecording != nil { return }
        if AppConfig.defaultsSuite != nil && args.contains(where: { ["--measure-s3", "--measure-s4", "--measure-s5"].contains($0) }) {
            FileHandle.standardError.write(Data("Measurement hotkey conflict: \(keys)\n".utf8))
            return
        }
        let alert = NSAlert()
        alert.messageText = L10n.tr("HK_WARN_TITLE")
        alert.informativeText = L10n.tr("HK_WARN_HINT") + "\n\n" + keys.joined(separator: "\n")
        alert.addButton(withTitle: L10n.tr("OK_BTN"))
        alert.addButton(withTitle: L10n.tr("HK_WARN_EDIT"))
        NSApp.activate()
        if alert.runModal() == .alertSecondButtonReturn { presentSettings(.hotkeys) }
    }
}
