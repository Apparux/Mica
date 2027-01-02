import AppKit

@objc protocol EditActions {
    func undo(_ sender: Any?)
    func redo(_ sender: Any?)
}

@MainActor final class AppDelegate: NSObject, NSApplicationDelegate, NSMenuDelegate {
    let item = NSStatusBar.system.statusItem(withLength: NSStatusItem.squareLength)
    private lazy var screenshot = NSMenuItem()
    private lazy var recognize = NSMenuItem()
    private lazy var translate = NSMenuItem()
    private lazy var translateClipboard = NSMenuItem()
    private lazy var translateCapture = NSMenuItem()
    private lazy var privacy = NSMenuItem()
    private lazy var quick = NSMenuItem()
    private lazy var delay = NSMenuItem()
    private lazy var picker = NSMenuItem()
    private lazy var screenRuler = NSMenuItem()
    private lazy var edgeRuler = NSMenuItem()
    private lazy var crosshair = NSMenuItem()
    private lazy var shelfToggle = NSMenuItem()
    private lazy var shelfAdd = NSMenuItem()
    private lazy var shelfConfig = ShelfConfig.shared
    private lazy var rulerConfig = RulerConfig(defaults: AppConfig.shared.defaults)
    private(set) var edges: EdgeRulerController?
    private(set) var cross: CrosshairOverlayController?
    private var pendingRuler: DispatchWorkItem?
    private lazy var record = NSMenuItem()
    private lazy var pauseRecord = NSMenuItem()
    private lazy var endRecord = NSMenuItem()
    private lazy var pin = NSMenuItem()
    private lazy var pinsGroup = NSMenuItem()
    private lazy var restorePins = NSMenuItem()
    private lazy var restoreClosedPins = NSMenuItem()
    private lazy var permission = NSMenuItem()
    private lazy var disable = NSMenuItem()
    private lazy var preferences = NSMenuItem()
    private lazy var update = NSMenuItem()
    private lazy var about = NSMenuItem()
    private(set) var settings: SettingsWindowController?
    private(set) var translateWindow: TranslateWindowController?
    private(set) var translatePictureCard: TranslatePictureCardController?
#if MICA_SELF_TEST
    var s8bMenuCaptureObserver: ((HotkeyAction, Int?) -> Void)?
    static var s8bMenuCaptureSelector: Selector { #selector(menuCapture(_:)) }
#endif
    var installation: Task<Void, Never>?
    var installationGeneration = 0
    var editingPin: Bool { pins?.pins.contains(where: \.isEditing) == true }
    private(set) var updateCheckTask: Task<Void, Never>?
    private(set) var updateNotice: UpdateNoticePanel?
    private var updateState = UpdateState.idle {
        didSet {
            settings?.updateState = updateState
            if !statusMenu.items.isEmpty { refreshUpdateTitle() }
        }
    }
    var availableUpdate: UpdateRelease? { updateState.release }
    private var pins: PinManager?
    var cliServer: CliIpcTransport.Server?
    var cliRecording: CliRecording?
    var cliCapturing = false
    lazy var cliBoard = NSPasteboard.general
    private var shelf: ShelfControlling?
    private(set) var shelfOcrPanel: OcrPanelController?
    private var disabledBeforeRecording: Bool?
    private lazy var quit = NSMenuItem()
    let hotkeys = GlobalHotkeyManager()
    let statusMenu = NSMenu()
    private(set) lazy var coordinator: CaptureCoordinator = {
        let capture = CaptureCoordinator()
        capture.canStopRecording = { [weak self] in
            guard let self else { return false }
            return (item.isVisible && item.button?.window?.isVisible == true) || hotkeys.canStopRecording
        }
        capture.onRecordChange = { [weak self] in
            guard let self else { return }
            if self.coordinator.recording?.state == .ready { self.settings?.close() }
            if !self.statusMenu.items.isEmpty { self.refreshMenu() }
        }
        capture.onActivityChange = { [weak self] in self?.shelf?.updateTrigger() }
        capture.onShelfOutput = { [weak self] image in self?.autoShelf(image) }
        capture.onTranslateOCR = { [weak self] image, space, lines, frame in
            self?.presentPictureTranslation(image, colorSpace: space, lines: lines, beside: frame)
        }
        capture.session.makeTranslationCard = { [weak session = capture.session] in
            let card = TranslatePictureCardController(store: .shared, ocr: OcrXpcClient.shared) { [weak session] _ in
                session?.pinImage()
            }
            card.onCopy = { [weak session] in session?.copyImage() }
            card.onSave = { [weak session] in session?.save() }
            card.pasteboard = session?.pasteboard ?? .general
            return card
        }
        return capture
    }()
    private lazy var guide = PermissionGuideWindowController { [weak self] in self?.restart() }

    func applicationDidFinishLaunching(_ notification: Notification) {
        PermissionState.recordLaunchIdentity()
        let config = AppConfig.shared
        config.applyTheme()
        installMainMenu()
        let icon = NSImage(systemSymbolName: "camera.viewfinder", accessibilityDescription: "Mica")
        icon?.isTemplate = true
        item.button?.image = icon
        item.button?.setAccessibilityLabel("Mica")
        item.button?.setAccessibilityHelp(L10n.tr("TAGLINE"))

        statusMenu.delegate = self
        coordinator.countdown.onChange = { [weak self] in
            self?.refreshDelay()
            self?.shelf?.updateTrigger()
        }
        coordinator.visiblePinWindowIDs = { [weak self] in self?.pins?.visibleWindowIDs ?? [] }
        coordinator.onPin = { [weak self] img, space, scale, frame, text, codes in
            guard let self else { return false }
            let zoom = self.coordinator.isScrollActive ? Float(frame.width * scale / CGFloat(img.raw.w)) : 1
            return self.ensurePinManager().addCapturePin(img: img, colorSpace: space, originScale: scale, frame: frame,
                                                        initialZoom: zoom, text: text, codes: codes) != nil
        }
        item.menu = statusMenu
        NotificationCenter.default.addObserver(self, selector: #selector(refreshMenu),
                                               name: .micaLanguageDidChange, object: nil)
        NotificationCenter.default.addObserver(self, selector: #selector(shelfConfigChanged),
                                               name: .micaConfigDidChange, object: nil)
        hotkeys.onTrigger = { [weak self] action in self?.handle(action) }
        hotkeys.hasClickThroughPins = { [weak self] in self?.pins?.hasClickThroughPins == true }
        hotkeys.onConflict = { [weak self] keys in self?.warn(keys) }
        hotkeys.registerHotkeys()
        applyRulers()
        applyShelf()

        #if MICA_SELF_TEST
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

        if let index = args.firstIndex(where: { ["--measure-s2", "--measure-s3", "--measure-s4", "--measure-s5", "--measure-s6", "--measure-s7", "--measure-s8", "--measure-s9"].contains($0) }) {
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
                    if args[index] == "--measure-s9" {
                        switch args[index + 1] {
                        case "m3":
                            try await measureS6("record-stress", host: self) {
                                try await measureS9Round(host: self)
                            }
                        case "m3-record": try await measureS6("record-only-stress", host:self)
                        case "m4":
                            try await measureEditing("latency", pins:nil, capture:{ self.handle(.capture) }, preferences:{ tab in
                                self.presentSettings(tab)
                                return self.settings!
                            })
                        case "m5", "cpu": try await measureS8CPU()
                        default: throw AnnotationFailure(check: "unknown S9 measurement")
                        }
                        NSApp.terminate(nil)
                        return
                    }
                    if args[index] == "--measure-s8" {
                        switch args[index + 1] {
                        case "m3": try await measureS6("record-stress", host:self, afterSettings:measureS8Round)
                        case "m3-record": try await measureS6("record-only-stress", host:self)
                        case "m4":
                            try await measureEditing("latency", pins:nil, capture:{ self.handle(.capture) }, preferences:{ tab in
                                self.presentSettings(tab)
                                return self.settings!
                            })
                        case "m5": try await measureS8CPU()
                        default: throw AnnotationFailure(check:"unknown S8 measurement")
                        }
                        NSApp.terminate(nil)
                        return
                    }
                    if args[index] == "--measure-s7" {
                        switch args[index + 1] {
                        case "m2":
                            return
                        case "m3":
                            var checkedUpdate = false
                            try await measureS6("record-stress", host: self, afterSettings: {
                                guard !checkedUpdate else { return }
                                checkedUpdate = true
                                try await checkS7MockUpdateForMeasure()
                            })
                        case "m3-record":
                            try await measureS6("record-only-stress", host: self)
                        case "m4":
                            try await measureEditing("latency", pins: nil, capture: { self.handle(.capture) }, preferences: { tab in
                                self.presentSettings(tab)
                                return self.settings!
                            })
                        case "m5":
                            self.presentSettings(.general)
                            try await checkS7B(suite: AppConfig.defaultsSuite!)
                            self.settings?.close()
                            try await measureS6("cpu", host: self)
                        default:
                            throw AnnotationFailure(check: "unknown S7 measurement \(args[index + 1])")
                        }
                        NSApp.terminate(nil)
                        return
                    }
                    if args[index] == "--measure-s6" {
                        if args[index + 1] == "latency" {
                            try await measureEditing("latency", pins: nil, capture: { self.handle(.capture) }, preferences: { tab in
                                self.presentSettings(tab)
                                return self.settings!
                            })
                        } else {
                            try await measureS6(args[index + 1], host: self)
                        }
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
        #endif

        NotificationCenter.default.addObserver(self, selector: #selector(installUpdate(_:)), name: UpdateConfig.install, object: nil)
        NotificationCenter.default.addObserver(self, selector: #selector(cancelInstallation), name: UpdateConfig.cancelInstall, object: nil)
        do { try startCliServer() }
        catch { NSLog("Mica IPC: %@", error.localizedDescription) }
        if args.contains("-mica-once") { return }
        if Self.shouldCheckAtLaunch(args) { checkUpdates(automatic: true) }
        if CommandLine.arguments.contains("--recheck") || (!config.onboardingShown && !PermissionState.granted) {
            showGuide()
        }
    }

    func applicationShouldTerminate(_ sender: NSApplication) -> NSApplication.TerminateReply {
        return coordinator.endSessions { sender.reply(toApplicationShouldTerminate: true) }
    }

    func applicationWillTerminate(_ notification: Notification) {
        cancelInstallation()
        NotificationCenter.default.removeObserver(self)
        cliServer = nil
        updateCheckTask?.cancel()
        updateCheckTask = nil
        updateNotice?.close()
        translateWindow?.close()
        translatePictureCard?.close()
        pendingRuler?.cancel()
        edges?.close()
        cross?.close()
        shelf?.close()
        pins?.closeAll(preservingEdits: false)
        PinRecallStore.shared.finish()
    }

    func menuNeedsUpdate(_ menu: NSMenu) {
        refreshPinsSubmenu()
        defer { refreshMenu() }
        guard menu.items.isEmpty else { return }
        for (entry, action) in [(screenshot, HotkeyAction.capture), (recognize, .ocr),
                                (quick, .quickCapture), (picker, .colorPicker), (record, .record),
                                (translateCapture, .translateCapture)] {
            entry.target = self
            entry.action = #selector(menuCapture(_:))
            entry.representedObject = action
        }
        translate.target = self
        translate.action = #selector(menuTranslate)
        translateClipboard.target = self
        translateClipboard.action = #selector(menuTranslateClipboard)
        pauseRecord.target = self
        pauseRecord.action = #selector(togglePause)
        endRecord.target = self
        endRecord.action = #selector(stopRecording)
        screenRuler.target = self
        screenRuler.action = #selector(measureScreen)
        edgeRuler.target = self
        edgeRuler.action = #selector(toggleEdges)
        crosshair.target = self
        crosshair.action = #selector(toggleCrosshair)
        shelfToggle.target = self
        shelfToggle.action = #selector(menuToggleShelf)
        shelfAdd.target = self
        shelfAdd.action = #selector(menuAddClipboardToShelf)
        privacy.target = self
        privacy.action = #selector(menuPrivacy)
        pin.target = self
        pin.action = #selector(menuPinFromPasteboard)
        restorePins.target = self
        restorePins.action = #selector(menuRestorePins)
        restoreClosedPins.target = self
        restoreClosedPins.action = #selector(menuRestoreClosedPins)
        delay.target = self
        permission.target = self
        permission.action = #selector(showGuide)
        disable.target = self
        disable.action = #selector(toggleHotkeys)
        preferences.target = self
        preferences.action = #selector(showSettings)
        preferences.keyEquivalent = ","
        update.target = self
        update.action = #selector(menuUpdate)
        about.target = self
        about.action = #selector(showAbout)
        quit.action = #selector(NSApplication.terminate(_:))
        quit.keyEquivalent = "q"
        menu.items = [screenshot, recognize, translate, translateClipboard, translateCapture,
                      quick, delay, privacy, picker, record, pauseRecord, endRecord,
                      pin, restorePins, restoreClosedPins, pinsGroup, .separator(), screenRuler, edgeRuler, crosshair,
                      .separator(), shelfToggle, shelfAdd, .separator(), permission, disable, preferences,
                      update, about, .separator(), quit]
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
        restoreClosedPins.title = L10n.tr("M_PIN_RECALL")
        restoreClosedPins.isHidden = !PinRecallStore.shared.hasClosedEntries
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
        item.button?.setAccessibilityHelp(L10n.tr("TAGLINE"))
        let state = coordinator.recording?.state
        for item in [screenshot, recognize, translate, translateClipboard, translateCapture, quick, delay,
                     privacy, picker, pin, preferences, record, screenRuler,
                     edgeRuler, crosshair, shelfToggle, shelfAdd] {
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
        translate.title = title("TR_TRANSLATE", for: .translate)
        translateClipboard.title = title("TR_CLIPBOARD", for: .translateClipboard)
        translateCapture.title = title("TR_CAPTURE", for: .translateCapture)
        quick.title = title("H_QUICK", for: .quickCapture)
        picker.title = title("P_PICKER", for: .colorPicker)
        screenRuler.title = L10n.tr("SC_RULER")
        edgeRuler.title = L10n.tr("SC_EDGE_RULER")
        edgeRuler.state = edges == nil ? .off : .on
        crosshair.title = L10n.tr("SC_EDGE_CROSS")
        crosshair.state = cross == nil ? .off : .on
        shelfToggle.title = title("M_SHELF_TOGGLE", for: .shelfToggle)
        shelfAdd.title = title("M_SHELF_ADD", for: .shelfAdd)
        shelfToggle.isEnabled = shelfConfig.enabled
        shelfAdd.isEnabled = shelfConfig.enabled
        pin.title = title("M_PIN", for: .pin)
        refreshDelay()
        refreshPinsSubmenu()
        permission.title = PermissionState.granted ? L10n.tr("MAC_PERMISSIONS") + "…" : L10n.tr("MAC_PERM_MENU_WARN")
        permission.isHidden = preferences.isHidden
        disable.title = L10n.tr("M_DISABLE_HK")
        disable.state = hotkeys.isTemporarilyDisabled ? .on : .off
        preferences.title = L10n.tr("M_SETTINGS").replacingOccurrences(of: "...", with: "…")
        about.title = L10n.tr("M_ABOUT")
        about.isHidden = preferences.isHidden
        refreshUpdateTitle()
        quit.title = L10n.tr("M_EXIT")
    }

    static func shouldCheckAtLaunch(_ arguments: [String]) -> Bool {
        #if MICA_SELF_TEST
        if arguments.contains(where: { $0 == "--self-test" || $0.hasPrefix("--measure-") }) { return false }
        #endif
        return UpdateConfig.shared.autoUpdate
    }

    private func refreshUpdateTitle() {
        let title = availableUpdate.map { L10n.format("M_UPDATE_AVAIL", $0.tag) } ?? (L10n.tr("M_UPDATE") + "…")
        update.title = title.replacingOccurrences(of: "...", with: "…")
        update.isHidden = preferences.isHidden
    }

    func frontIsFullscreen() -> Bool {
        guard let pid = NSWorkspace.shared.frontmostApplication?.processIdentifier,
              let windows = CGWindowListCopyWindowInfo([.optionOnScreenOnly, .excludeDesktopElements],
                                                        kCGNullWindowID) as? [NSDictionary] else { return true }
        return windows.contains { window in
            guard window[kCGWindowOwnerPID] as? pid_t == pid, window[kCGWindowLayer] as? Int == 0,
                  let bounds = window[kCGWindowBounds] as? NSDictionary,
                  let rect = CGRect(dictionaryRepresentation: bounds) else { return false }
            return NSScreen.screens.contains { screen in
                var area = CGDisplayBounds(screen.displayID)
                area.origin.y += screen.safeAreaInsets.top
                area.size.height -= screen.safeAreaInsets.top
                return rect.contains(area)
            }
        }
    }

    var captureBusy: Bool {
        cliCapturing || cliRecording != nil || coordinator.isOverlayActive || coordinator.isQuickCapturing || coordinator.recording != nil ||
        coordinator.isScrollActive || coordinator.countdown.secondsRemaining > 0 || NSApp.modalWindow != nil ||
        NSApp.windows.contains { $0.attachedSheet != nil }
    }

    func checkUpdates(automatic: Bool, checker: UpdateChecker = UpdateChecker()) {
        updateCheckTask?.cancel()
        if !automatic {
            updateNotice?.close()
            updateState = .checking
        }
        updateCheckTask = Task { [weak self] in
            if automatic { try? await Task.sleep(for: .seconds(15)) }
            guard !Task.isCancelled else { return }
            guard !automatic || UpdateConfig.shared.autoUpdate else {
                self?.updateCheckTask = nil
                return
            }
            let result = await checker.check()
            guard !Task.isCancelled, let self else { return }
            updateCheckTask = nil
            if automatic {
                receivedAutomaticUpdate(result, fullscreen: frontIsFullscreen())
                return
            }
            updateState = result
        }
    }

    func receivedAutomaticUpdate(_ result: UpdateState, fullscreen: @autoclosure () -> Bool) {
        guard let release = result.release, UpdateConfig.shared.autoUpdate,
              release.tag != UpdateConfig.shared.skipUpdate else { return }
        updateState = result
        if release.dmg != nil, UpdateConfig.shared.autoInstall, MacSignatureVerifier.canInstall {
            if scheduleUpdate(release, automatic: true) { return }
        }
        guard !captureBusy, !fullscreen() else { return }
        showUpdate(release)
    }

    func showUpdate(_ release: UpdateRelease) {
        guard let screen = NSScreen.main ?? NSScreen.screens.first else { return }
        updateNotice?.close()
        let notice = UpdateNoticePanel(release, on: screen)
        notice.onSkip = { [weak self] in self?.updateState = .idle }
        notice.onClose = { [weak self] in self?.updateNotice = nil }
        updateNotice = notice
        notice.orderFrontRegardless()
    }

    @objc private func menuUpdate() {
        guard !captureBusy else { return }
        if let availableUpdate {
            showUpdate(availableUpdate)
            updateNotice?.makeKey()
            return
        }
        showAbout()
        checkUpdates(automatic: false)
    }

    @objc private func showAbout() {
        guard !captureBusy else { return }
        presentSettings(.general)
        if let view = settings?.window?.contentView as? GeneralSettingsView {
            view.window?.makeFirstResponder(view.checkButton)
        }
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

    func presentSettings(_ tab: SettingsWindowController.Tab? = nil) {
        guard coordinator.recording == nil, !coordinator.isScrollActive else { return }
        if let settings {
            settings.present(tab)
            return
        }
        let controller = SettingsWindowController()
        controller.translateStore = TranslateStore.shared
        controller.onClearCaptureHistory = {
            OverlayHistoryStore.shared.clear(savePath: AppConfig.shared.defaults.string(forKey: "save_dir")!)
        }
        controller.onClearPinRecall = { PinRecallStore.shared.clear() }
        controller.onClose = { [weak self] in self?.settings = nil }
        controller.updateState = updateState
        controller.onCheck = { [weak self] in self?.checkUpdates(automatic: false) }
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
        manager.makeEditor = { [weak self] image, space, scale in
            let editor = AnnotationSession(baseImg: image, colorSpace: space, scale: scale, annotations: [], isPictureMode: true)
            editor?.makeOcrPanel = { [weak self] in
                let panel = OcrPanelController()
                panel.onTranslate = { [weak self, weak panel] image, space, lines, frame in
                    panel?.close()
                    self?.presentPictureTranslation(image, colorSpace: space, lines: lines, beside: frame)
                }
                return panel
            }
            return editor
        }
        manager.onConfirmDiscard = OverlayDialogs.confirmExit
        manager.onManualClose = { [weak self] image in self?.autoShelf(image) }
        manager.onSendToShelf = { [weak self] image in self?.ensureShelf().add(image, reveal: true) == true }
        manager.onDragEnded = { [weak self] pin, point in
            guard let self, self.shelfConfig.enabled,
                  self.ensureShelf().dropPin(pin.baseCGImage, at: point) else { return }
            pin.closePin(autoShelf: false)
        }
        manager.onStateChanged = { [weak self] in
            guard let self else { return }
            self.hotkeys.pinsChanged()
            if self.statusMenu.items.isEmpty { return }
            self.refreshPinsSubmenu()
        }
        manager.throughHotkey = { [weak self] in
            guard self?.hotkeys.status[.pinThrough] == .registered else { return nil }
            return HotkeyBinding(AppConfig.shared[.pinThrough])?.displayString
        }
        manager.onSave = { [weak self] image, quartzCenter in
            guard let self else { return false }
            return try self.coordinator.presentSaveDialog(image, quartzCenter: quartzCenter)
        }
        manager.onOpenPreferences = { [weak self] in self?.presentSettings(.pin) }
        pins = manager
        return manager
    }

    func ensureShelf() -> ShelfControlling {
        if let shelf { return shelf }
        let config = shelfConfig
        let controller = ShelfPanelController(config: config,
            store: ShelfStore(defaults: AppConfig.shared.defaults, maximum: { config.maximum }),
            isBusy: { [weak self] in self?.captureBusy ?? true },
            fullscreen: { [weak self] in self?.frontIsFullscreen() ?? true },
            onPinImage: { [weak self] in self?.ensurePinManager().addImage($0) != nil },
            onOCRImage: { [weak self] image in
                guard let self, let owned = MicaSurface.copyToOwnedImg(image) else { return }
                self.shelfOcrPanel?.close()
                let panel = OcrPanelController()
                panel.onTranslate = { [weak self, weak panel] source, space, lines, frame in
                    panel?.close()
                    self?.presentPictureTranslation(source, colorSpace: space, lines: lines, beside: frame)
                }
                panel.onClose = { [weak self, weak panel] _ in
                    if self?.shelfOcrPanel === panel { self?.shelfOcrPanel = nil }
                }
                self.shelfOcrPanel = panel
                panel.show(owned.img, space: owned.colorSpace,
                           beside: CGRect(origin: NSEvent.mouseLocation, size: CGSize(width: 1, height: 1)),
                           pasteboard: .general, direct: false)
            })
        shelf = controller
        return controller
    }

    private func autoShelf(_ image: CGImage) {
        guard shelfConfig.enabled, shelfConfig.autoCapture else { return }
        _ = ensureShelf().add(image, reveal: false)
    }

    private func applyShelf() {
        if shelfConfig.enabled { _ = ensureShelf() }
        shelf?.updateTrigger()
    }

    @objc private func shelfConfigChanged(_ notification: Notification) {
        guard let key = notification.userInfo?["key"] as? String, key.hasPrefix("shelf_") else { return }
        if key == "shelf_max_items" || key == "shelf_defaults" { shelf?.updateMaximum() }
        if key == "shelf_enabled" || key == "shelf_defaults" { applyShelf() }
        if !statusMenu.items.isEmpty { refreshMenu() }
    }

    @objc private func menuToggleShelf() { ensureShelf().toggle() }
    @objc private func menuAddClipboardToShelf() { _ = ensureShelf().addClipboardImage() }

    @objc private func menuPinFromPasteboard() {
        ensurePinManager().pinFromPasteboard()
    }

    @objc private func menuToggleAllPins() {
        pins?.toggleAllVisibility()
    }

    @objc private func menuRestorePins() {
        pins?.disableAllClickThrough()
    }

    @objc private func menuRestoreClosedPins() {
        PinRecallStore.shared.restoreLastClosed(into: ensurePinManager())
    }

    @objc private func menuCloseAllPins() {
        pins?.closeAll()
    }

    @objc private func togglePause() { coordinator.recording?.togglePause() }
    @objc private func stopRecording() { coordinator.recording?.stop() }

    @objc private func measureScreen() {
        pendingRuler?.cancel()
        let serial = coordinator.captureSerial
        let action = DispatchWorkItem { [weak self] in
            guard let self else { return }
            self.pendingRuler = nil
            guard self.coordinator.captureSerial == serial, !self.captureBusy else { return }
            guard PermissionState.granted else { return self.showGuide() }
            self.coordinator.startCapture(mode: .ruler)
        }
        pendingRuler = action
        DispatchQueue.main.asyncAfter(deadline: .now() + .milliseconds(180), execute: action)
    }

    @objc private func toggleEdges() {
        rulerConfig.edges.toggle()
        applyRulers()
        refreshMenu()
    }

    @objc private func toggleCrosshair() {
        rulerConfig.crosshair.toggle()
        applyRulers()
        refreshMenu()
    }

    func setRuler(crosshair: Bool, show: Bool) {
        if crosshair { rulerConfig.crosshair = show }
        if !crosshair { rulerConfig.edges = show }
        applyRulers()
    }

    private func applyRulers() {
        if rulerConfig.edges && edges == nil { edges = EdgeRulerController() }
        if !rulerConfig.edges {
            edges?.close()
            edges = nil
        }
        if rulerConfig.crosshair && cross == nil { cross = CrosshairOverlayController(rgb: rulerConfig.crossColor) }
        if !rulerConfig.crosshair {
            cross?.close()
            cross = nil
        }
    }

    @objc private func menuPrivacy() {
        DispatchQueue.main.asyncAfter(deadline: .now() + .milliseconds(180)) {
            guard PermissionState.granted else {
                self.showGuide()
                return
            }
            self.coordinator.performOnSelection(.privacy)
        }
    }

    @objc private func menuTranslate() { presentTranslationWindow() }

    @objc private func menuTranslateClipboard() { translateClipboardText(from: .general) }

    func translateClipboardText(from board: NSPasteboard) {
        let text = board.string(forType: .string) ?? ""
        let empty = text.trimmingCharacters(in: .whitespacesAndNewlines).isEmpty
        presentTranslationWindow(prefill: text, clipboardUnavailable: empty)
        if !empty { translateWindow?.translateNow() }
    }

    private func presentPictureTranslation(_ image: OwnedImg, colorSpace: CGColorSpace,
                                           lines: [TranslateOcrLine], beside frame: CGRect) {
        guard let cgImage = MicaSurface.makeCGImage(from: image, colorSpace: colorSpace) else { return }
        translatePictureCard?.close()
        let card = TranslatePictureCardController(store: .shared, ocr: OcrXpcClient.shared) { [weak self] image in
            _ = self?.ensurePinManager().addImage(image)
        }
        card.onClose = { [weak self] in self?.translatePictureCard = nil }
        translatePictureCard = card
        card.present(cgImage, lines: lines, beside: frame)
    }

    private func presentTranslationWindow(prefill: String? = nil, clipboardUnavailable: Bool = false) {
        if translateWindow == nil {
            let controller = TranslateWindowController(store: TranslateStore.shared)
            controller.onClose = { [weak self, weak controller] in
                if self?.translateWindow === controller { self?.translateWindow = nil }
            }
            controller.onOpenSettings = { [weak self] in self?.presentSettings(.translate) }
            translateWindow = controller
        }
        translateWindow?.present(prefill: prefill, clipboardUnavailable: clipboardUnavailable)
    }

    @objc private func menuCapture(_ sender: NSMenuItem) {
        let action = sender.representedObject as! HotkeyAction
        let seconds = sender.tag
        DispatchQueue.main.asyncAfter(deadline: .now() + .milliseconds(180)) {
            #if MICA_SELF_TEST
            if let observer = self.s8bMenuCaptureObserver {
                observer(action, seconds)
                return
            }
            #endif
            self.handle(action, seconds: seconds)
        }
    }

    func handle(_ action: HotkeyAction, seconds: Int? = nil) {
        guard !cliCapturing, cliRecording == nil else { return }
        guard !coordinator.isScrollActive || action == .pinThrough else { return }
        if coordinator.recording != nil && action != .pinThrough {
            if action == .record { coordinator.toggleRecording() }
            return
        }
        switch action {
        case .translate:
            presentTranslationWindow()
            return
        case .translateClipboard:
            menuTranslateClipboard()
            return
        case .shelfToggle:
            guard shelfConfig.enabled else { return }
            ensureShelf().toggle()
            return
        case .shelfAdd:
            guard shelfConfig.enabled else { return }
            _ = ensureShelf().addClipboardImage()
            return
        case .pin:
            if coordinator.pinActiveOverlayIfNeeded() { return }
            ensurePinManager().pinFromPasteboard()
            return
        case .pinRestore:
            guard PinConfig.shared.pinRecall else { return }
            PinRecallStore.shared.restoreLastClosed(into: ensurePinManager())
            return
        case .togglePins:
            pins?.toggleAllVisibility()
            return
        case .pinThrough:
            if pins?.hasClickThroughPins == true || !coordinator.isOverlayActive {
                pins?.handleThroughHotkey()
            }
            return
        case .capture, .captureAndCopy, .quickCapture, .delayedCapture, .colorPicker, .ocr, .ocrCopy, .record,
             .translateCapture:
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
        case .translateCapture: coordinator.performOnSelection(.translatePicture)
        case .record: coordinator.toggleRecording()
        case .pin, .togglePins, .pinThrough, .shelfToggle, .shelfAdd,
             .translate, .translateClipboard, .pinRestore: break
        }
    }

    private func warn(_ keys: [String]) {
        if disabledBeforeRecording != nil { return }
        #if MICA_SELF_TEST
        if AppConfig.defaultsSuite != nil && args.contains(where: { ["--measure-s3", "--measure-s4", "--measure-s5", "--measure-s6", "--measure-s7", "--measure-s8", "--measure-s9"].contains($0) }) {
            FileHandle.standardError.write(Data("Measurement hotkey conflict: \(keys)\n".utf8))
            return
        }
        #endif
        let alert = NSAlert()
        alert.messageText = L10n.tr("HK_WARN_TITLE")
        alert.informativeText = L10n.tr("HK_WARN_HINT") + "\n\n" + keys.joined(separator: "\n")
        alert.addButton(withTitle: L10n.tr("OK_BTN"))
        alert.addButton(withTitle: L10n.tr("HK_WARN_EDIT"))
        NSApp.activate()
        if alert.runModal() == .alertSecondButtonReturn { presentSettings(.hotkeys) }
    }
}
