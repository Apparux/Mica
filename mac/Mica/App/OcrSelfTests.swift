import AppKit
import Carbon
import MicaCore
import MicaOCRProtocol

private func checkServiceAbsent() throws {
    let process = Process()
    process.executableURL = URL(fileURLWithPath: "/usr/bin/pgrep")
    process.arguments = ["-x", "MicaOCRService"]
    try process.run()
    process.waitUntilExit()
    try requireAnnotation(process.terminationStatus == 1, "MicaOCRService still running")
}

private func ocrImage(width: Int, height: Int, space: CGColorSpace, grid: Bool = false,
                      font: NSFont = .systemFont(ofSize: 40), lines: [(String, Int, Int)]) throws -> OwnedImg {
    guard let image = OwnedImg(width: width, height: height),
          let context = CGContext(data: image.raw.px, width: width, height: height,
                                  bitsPerComponent: 8, bytesPerRow: width * 4, space: space,
                                  bitmapInfo: CGBitmapInfo.byteOrder32Little.rawValue | CGImageAlphaInfo.premultipliedFirst.rawValue)
    else { throw AnnotationFailure(check: "OCR test bitmap") }
    context.setFillColor(CGColor(gray: 1, alpha: 1))
    context.fill(CGRect(x: 0, y: 0, width: width, height: height))
    context.setFillColor(CGColor(gray: 0, alpha: 1))
    if grid {
        for x in stride(from: 40, through: 1240, by: 400) {
            context.fill(CGRect(x: x, y: 40, width: 2, height: 402))
        }
        for y in stride(from: 40, through: 440, by: 100) {
            context.fill(CGRect(x: 40, y: y, width: 1202, height: 2))
        }
    }
    for (text, x, y) in lines {
        let label = NSAttributedString(string: text, attributes: [.font: font, .foregroundColor: NSColor.black])
        context.textPosition = CGPoint(x: x, y: height - y)
        CTLineDraw(CTLineCreateWithAttributedString(label), context)
    }
    return image
}

private func verifyWire(_ out: OwnedOcrOut, image: OwnedImg) throws {
    try requireAnnotation(out.raw.n > 0 && out.raw.chars.n == out.raw.centers.n, "missing centers")
    for line in UnsafeBufferPointer(start: out.raw.line, count: Int(out.raw.n)) {
        try requireAnnotation(line.rc.right <= image.raw.w && line.rc.bottom <= image.raw.h, "out of image")
    }
    let pixels = CGSize(width: Int(image.raw.w), height: Int(image.raw.h))
    guard let text = OwnedPinText(out, pixelSize: pixels) else { throw AnnotationFailure(check: "valid_wire") }
    print("PASS pin_text_pack → pin_text_from_wire bytes=\(text.wireSize) lines=\(out.raw.n) centers=chars=\(out.raw.chars.n)")
}

private func ocrTable(space: CGColorSpace) throws -> (OwnedImg, String) {
    let cells = [["Product", "Color", "Quantity"], ["Apple", "Green", "Three"],
                 ["Banana", "Yellow", "Five"], ["Cherry", "Red", "Seven"]]
    let grid = try ocrImage(width: 1280, height: 480, space: space, grid: true,
                            lines: cells.enumerated().flatMap { row, values in
        values.enumerated().map { col, text in (text, 80 + col * 400, 105 + row * 100) }
    })
    let tsv = cells.map { $0.joined(separator: "\t") }.joined(separator: "\r\n")
    return (grid, tsv)
}

private func ocrDocumentImage(space: CGColorSpace) throws -> OwnedImg {
    // Match the four columns and baselines of Probe5.document().
    let rows = (1...44).flatMap { row -> [(String, Int, Int)] in
        let number = String(format: "%03d", row)
        return [
            ("\(number)   屏幕文字识别与内存测试，检查每行的识别结果。", 40, row * 32),
            ("English sample \(number)   Capture and review the monthly report.", 640, row * 32),
            ("日本語の文書から文字を読み取り、結果を確認します。", 1320, row * 32),
            ("\(2020 + row) / 12 / 23       \(row * 136)       \(row * 87).50       \(row + 40)%", 1930, row * 32)
        ]
    }
    return try ocrImage(width: 2560, height: 1440, space: space, font: NSFont(name: "PingFangSC-Regular", size: 21)!, lines: rows)
}

private func largeOcrTable(space: CGColorSpace) throws -> (OwnedImg, String) {
    let (small, tsv) = try ocrTable(space: space)
    let image = OwnedImg(width: 2560, height: 1440)!
    guard let source = MicaSurface.makeCGImage(from: small, colorSpace: space),
          let context = CGContext(data: image.raw.px, width: 2560, height: 1440,
                                  bitsPerComponent: 8, bytesPerRow: 2560 * 4, space: space,
                                  bitmapInfo: CGBitmapInfo.byteOrder32Little.rawValue | CGImageAlphaInfo.premultipliedFirst.rawValue)
    else { throw AnnotationFailure(check: "S4 table bitmap") }
    context.setFillColor(CGColor(gray: 1, alpha: 1))
    context.fill(CGRect(x: 0, y: 0, width: 2560, height: 1440))
    context.interpolationQuality = .high
    context.draw(source, in: CGRect(x: 160, y: 240, width: 2240, height: 840))
    return (image, tsv)
}

private func largeCodeImage() -> OwnedImg {
    let image = OwnedImg(width: 2560, height: 1440)!
    image.raw.px.update(repeating: 0xffffffff, count: 2560 * 1440)
    let codes = codePage([0, 12])
    for y in 0..<600 {
        memcpy(image.raw.px + (420 + y) * 2560 + 830, codes.raw.px + y * 900, 900 * 4)
    }
    return image
}

private func privacyChatImage(space: CGColorSpace) throws -> OwnedImg {
    let image = try ocrImage(width: 2560, height: 1440, space: space, lines: [
        ("小明", 254, 160), ("手机号 13812345678", 254, 240), ("IP 192.168.1.22", 254, 320),
        ("IP 2001:db8::1234", 254, 400), ("wxid_micatest", 254, 480),
        ("验证码 867321", 254, 560), ("https://example.com/123456789", 254, 640)
    ])
    for (x, y, color) in [(120, 120, UInt32(0xff1269ad)), (1560, 970, UInt32(0xffd89b45))] {
        for row in y..<(y + 110) {
            image.raw.px.advanced(by: row * 2560 + x).initialize(repeating: color, count: 110)
        }
    }
    return image
}

@MainActor func checkS4D(suite: String) throws {
    let config = AppConfig.shared
    let defaults = config.defaults
    let saved = defaults.persistentDomain(forName: suite)
    let previousLanguage = config.lang
    defaults.removePersistentDomain(forName: suite)
    defer {
        defaults.removePersistentDomain(forName: suite)
        if let saved { defaults.setPersistentDomain(saved, forName: suite) }
        config.lang = previousLanguage
    }

    try requireAnnotation(defaults.object(forKey: "capture_live_text") == nil &&
                          defaults.object(forKey: "pin_live_text") == nil &&
                          defaults.object(forKey: "qr_detect") == nil &&
                          defaults.object(forKey: "privacy_whole_line") == nil, "OCR settings loaded at startup")
    try requireAnnotation(HotkeyAction.allCases.map(\.rawValue) ==
                          ["hotkey", "copy_hotkey", "quick_hotkey", "delay_hotkey", "pick_hotkey",
                           "ocr_hotkey", "ocr_copy_hotkey", "pin_hotkey", "toggle_hotkey", "through_hotkey", "record_hotkey"],
                          "eleven hotkey actions")

    let settings = SettingsWindowController()
    defer { settings.close() }
    settings.present(.general)
    guard let window = settings.window else { throw AnnotationFailure(check: "S4 settings window") }
    for language in L10n.languages {
        config.lang = language
        settings.select(.ocr)
        window.layoutIfNeeded()
        let buttons = settings.tabButtons
        try requireAnnotation(buttons.count == 8, "eight tabs \(language)")
        var previousMaxX: CGFloat = 0
        for button in buttons {
            let needed = ceil((button.title as NSString).size(withAttributes: [.font: button.font!]).width)
            let inWindow = button.convert(button.bounds, to: nil)
            try requireAnnotation(inWindow.minX >= 60 && inWindow.maxX <= window.frame.width - 8 &&
                                  inWindow.minX >= previousMaxX && button.bounds.width >= needed,
                                  "tab clipping or overlap \(language) \(button.title) \(inWindow)")
            previousMaxX = inWindow.maxX
        }
        guard let page = window.contentView as? OcrSettingsView else {
            throw AnnotationFailure(check: "OcrSettingsView \(language)")
        }
        try requireAnnotation(window.title == L10n.tr("TAB_OCR") && page.captureOption.title == L10n.tr("C_CAPTURE_LIVE_TEXT") &&
                              page.pinOption.title == L10n.tr("G_PIN_LIVE_TEXT") &&
                              page.qrOption.title == L10n.tr("MAC_QR_DETECT"), "localized OCR controls \(language)")
        func verifyBounds(_ view: NSView) throws {
            guard !view.isHidden else { return }
            if view !== page {
                try requireAnnotation(page.bounds.insetBy(dx: -1.5, dy: -1.5).contains(view.convert(view.bounds, to: page)),
                                      "OCR control outside page \(language) \(type(of: view))")
            }
            if let button = view as? NSButton, !(view is NSPopUpButton), !button.title.isEmpty {
                let font = button.font ?? .systemFont(ofSize: 13)
                let needed = ceil((button.title as NSString).size(withAttributes: [.font: font]).width)
                try requireAnnotation(button.bounds.width + 4 >= needed,
                                      "OCR label clipped \(language) \(button.title)")
            }
            if let popup = view as? NSPopUpButton, let item = popup.selectedItem {
                let needed = ceil((item.title as NSString).size(withAttributes: [.font: popup.font!]).width) + 20
                try requireAnnotation(popup.bounds.width >= needed, "privacy range clipped \(language)")
            }
            for child in view.subviews { try verifyBounds(child) }
        }
        try verifyBounds(page)
        try requireAnnotation(page.captureOption.state == .on && page.pinOption.state == .on &&
                              page.qrOption.state == .on && page.privacyRange.indexOfSelectedItem == 0,
                              "OCR defaults \(language)")
        print("PASS eight preference tabs, OCR page bounds and localized labels \(language)")
    }

    config.lang = "zh-Hans"
    settings.select(.ocr)
    let page = window.contentView as! OcrSettingsView
    page.captureOption.performClick(nil)
    page.pinOption.performClick(nil)
    page.qrOption.performClick(nil)
    page.privacyRange.selectItem(at: 1)
    NSApp.sendAction(page.privacyRange.action!, to: page.privacyRange.target, from: page.privacyRange)
    try requireAnnotation(!OcrConfig.shared.captureLiveText && !OcrConfig.shared.pinLiveText &&
                          !OcrConfig.shared.qrDetect && OcrConfig.shared.privacyWholeLine &&
                          page.captureOption.state == .off && page.pinOption.state == .off &&
                          page.qrOption.state == .off && page.privacyRange.indexOfSelectedItem == 1,
                          "OCR controls update configuration")
    page.resetPage()
    try requireAnnotation(OcrConfig.shared.captureLiveText && OcrConfig.shared.pinLiveText && OcrConfig.shared.qrDetect &&
                          !OcrConfig.shared.privacyWholeLine && page.captureOption.state == .on &&
                          page.pinOption.state == .on && page.qrOption.state == .on &&
                          page.privacyRange.indexOfSelectedItem == 0, "OCR reset defaults")
    OcrConfig.shared.pinLiveText = false
    try requireAnnotation(page.pinOption.state == .off, "pin menu to settings synchronization")
    OcrConfig.shared.pinLiveText = true
    try requireAnnotation(page.pinOption.state == .on, "settings pin synchronization")

    settings.select(.hotkeys)
    guard let hotkeys = window.contentView as? HotkeysSettingsView else {
        throw AnnotationFailure(check: "hotkey settings")
    }
    for action in HotkeyAction.allCases { config[action] = "Cmd+R" }
    hotkeys.resetPage()
    try requireAnnotation(HotkeyAction.allCases.map { config[$0] } ==
                          ["Ctrl+Alt+A", "none", "none", "none", "none", "none", "none", "Ctrl+Alt+P", "none", "none", "none"],
                          "eleven hotkey reset defaults")

    let builtIn = HotkeysSettingsView.builtInShortcuts()
    for key in ["⌘O", "⇧⌘C", "⇧⌘O", "⌘A"] {
        try requireAnnotation(builtIn.contains { $0.keys == key && !$0.description.isEmpty }, "built-in shortcut \(key)")
    }
    let delegate = AppDelegate()
    delegate.menuNeedsUpdate(delegate.statusMenu)
    guard let recognizeItem = delegate.statusMenu.item(withTitle: L10n.tr("SC_OCR")),
          let privacyItem = delegate.statusMenu.item(withTitle: L10n.tr("PRIVACY_CAPTURE")) else {
        throw AnnotationFailure(check: "recognition and privacy menu entries")
    }
    try requireAnnotation(recognizeItem.target === delegate && recognizeItem.action != nil,
                          "recognition menu entry")
    try requireAnnotation(privacyItem.target === delegate && privacyItem.action != nil,
                          "privacy menu entry")
    print("PASS four OCR settings, live notifications, defaults reset, OCR and privacy menu entries, built-in shortcuts")
    try checkSelectionGuards()
}

@MainActor private func checkSelectionGuards() throws {
    let coordinator = CaptureCoordinator()
    let overlay = coordinator.session
    let image = codePage([0, 12])
    let actions: [AnnotationAction] = [.ocrPanel, .ocrCopy, .privacy]
    for mode in [OverlayMode.colorPicker, .copyOnSelect] {
        _ = try showSelection(image, coordinator: coordinator, mode: mode, scale: 1)
        for action in actions { overlay.performOnSelection(action) }
        try requireAnnotation(overlay.pendingSelectionAction == nil && overlay.editor == nil, "OCR in \(mode)")
        overlay.teardown()
    }
    let window = try showSelection(image, coordinator: coordinator, scale: 1)
    defer { overlay.teardown() }
    let board = NSPasteboard.withUniqueName()
    defer { board.releaseGlobally() }
    let driver = try selectLiveArea(window, area: CGRect(x: 40, y: 90, width: 760, height: 390),
                                    requests: LiveTextRequests(), board: board)
    let editor = driver.editor
    let forward = editor.onAction
    var dispatched = 0
    editor.onAction = { action in
        switch action {
        case .ocrPanel, .ocrCopy, .privacy: dispatched += 1
        default: forward?(action)
        }
    }
    func blocked() -> Bool {
        for action in actions { overlay.performOnSelection(action) }
        return dispatched == 0 && overlay.pendingSelectionAction == nil && !editor.hasMarks
    }
    var modalBlocked = false
    overlay.onSave = { _, _ in
        modalBlocked = !window.isVisible && blocked()
        return false
    }
    overlay.save()
    overlay.onSave = nil
    try requireAnnotation(modalBlocked && window.isVisible && overlay.hasActiveEscapeHotKey, "OCR during save")
    func overlayMouse(_ type: NSEvent.EventType, _ point: CGPoint) -> NSEvent {
        let location = CGPoint(x: driver.origin.x + point.x,
                               y: driver.panel.frame.height - driver.origin.y - point.y)
        return NSEvent.mouseEvent(with: type, location: location, modifierFlags: .option,
                                  timestamp: ProcessInfo.processInfo.systemUptime,
                                  windowNumber: driver.panel.windowNumber, context: nil,
                                  eventNumber: 1, clickCount: 1, pressure: 1)!
    }
    let point = CGPoint(x: 350, y: 230)
    overlay.down(overlayMouse(.leftMouseDown, point))
    try requireAnnotation(overlay.isDraggingSelection && blocked(), "OCR during selection drag")
    overlay.up(overlayMouse(.leftMouseUp, CGPoint(x: point.x + 20, y: point.y + 12)))
    try requireAnnotation(!overlay.isDraggingSelection, "selection drag finished")
    editor.selectTool(T_PEN)
    driver.mouse(.leftMouseDown, point)
    try requireAnnotation(editor.isDrawing && blocked() && editor.isDrawing, "OCR during stroke")
    overlay.escape()
    editor.onAction?(.sample)
    try requireAnnotation(overlay.isSampling && blocked() && overlay.isSampling, "OCR during sampling")
    overlay.escape()
    editor.selectTool(T_TEXT)
    driver.drag(point, point)
    guard let text = editor.textEditor else { throw AnnotationFailure(check: "selection text") }
    text.setMarkedText("nihao", selectedRange: NSRange(location: 5, length: 0),
                       replacementRange: NSRange(location: NSNotFound, length: 0))
    try requireAnnotation(blocked() && text.hasMarkedText() && window.firstResponder === text &&
                          !overlay.hasActiveEscapeHotKey, "OCR during IME composition")
    text.insertText("你好", replacementRange: text.markedRange())
    overlay.performOnSelection(.ocrPanel)
    try requireAnnotation(dispatched == 1 && !editor.isEditingText && editor.history.annotations.first?.text == "你好",
                          "commit Chinese text before OCR")
    print("PASS selection OCR/copy/privacy blocked in picker, copy-on-select, save, drag, stroke, sampling, IME and accepted after commit")
}

@MainActor func checkS4DDesktop(suite: String) async throws {
    try requireAnnotation(PermissionState.granted && NSScreen.screens.count == 2, "requires screen recording and two displays")
    let config = AppConfig.shared
    let saved = config.defaults.persistentDomain(forName: suite)
    defer {
        config.defaults.removePersistentDomain(forName: suite)
        if let saved { config.defaults.setPersistentDomain(saved, forName: suite) }
    }
    config[.capture] = "none"
    config[.pin] = "none"
    config[.ocr] = "Ctrl+Alt+Shift+7"
    config[.ocrCopy] = "Ctrl+Alt+Shift+9"
    let delegate = AppDelegate()
    delegate.applicationDidFinishLaunching(Notification(name: NSApplication.didFinishLaunchingNotification))
    print("Testing Carbon OCR \(config[.ocr]) / copy \(config[.ocrCopy])")
    let menu = delegate.statusMenu
    delegate.menuNeedsUpdate(menu)
    guard let recognize = menu.items.firstIndex(where: { $0.representedObject as? HotkeyAction == .ocr }),
          let privacy = menu.items.firstIndex(where: { $0.title == L10n.tr("PRIVACY_CAPTURE") }) else {
        throw AnnotationFailure(check: "S4 desktop status menu")
    }

    // Exercise the installed Carbon handler without posting keyboard input to other applications.
    func hotkey(_ action: HotkeyAction) throws {
        try requireAnnotation(delegate.hotkeys.status[action] == .registered, "Carbon registration \(action)")
        var event: EventRef?
        let result = CreateEvent(nil, OSType(kEventClassKeyboard), UInt32(kEventHotKeyPressed),
                                 GetCurrentEventTime(), 0, &event)
        guard result == noErr, let event else { throw AnnotationFailure(check: "create hotkey event") }
        defer { ReleaseEvent(event) }
        var key = EventHotKeyID(signature: 0x4D494341, id: UInt32(HotkeyAction.allCases.firstIndex(of: action)!))
        try requireAnnotation(SetEventParameter(event, EventParamName(kEventParamDirectObject),
                              EventParamType(typeEventHotKeyID), MemoryLayout<EventHotKeyID>.size, &key) == noErr &&
                              SendEventToEventTarget(event, GetApplicationEventTarget()) == noErr, "Carbon delivery \(action)")
    }

    let board = NSPasteboard.withUniqueName()
    defer { board.releaseGlobally() }
    let manager = delegate.ensurePinManager()
    let space = CGColorSpace(name: CGColorSpace.sRGB)!
    for screen in NSScreen.screens {
        let label = "\(screen.localizedName) \(screen.backingScaleFactor)x"
        let image = try ocrImage(width: 720, height: 360, space: space, lines: [
            ("Welcome", 80, 90), ("IP 192.168.1.22", 80, 190), ("手机号 13812345678", 80, 290)
        ])
        let frame = CGRect(x: screen.frame.midX - 360, y: screen.frame.midY - 180, width: 720, height: 360)
        guard let pin = manager.addCapturePin(img: image, colorSpace: space, originScale: 1, frame: frame) else {
            throw AnnotationFailure(check: "desktop OCR fixture pin")
        }
        defer { manager.closeAll(preservingEdits: false) }
        let settings = SettingsWindowController()
        settings.present(.ocr)
        let page = settings.window!.contentView as! OcrSettingsView
        page.captureOption.performClick(nil)
        page.qrOption.performClick(nil)
        page.privacyRange.selectItem(at: 1)
        NSApp.sendAction(page.privacyRange.action!, to: page.privacyRange.target, from: page.privacyRange)
        try requireAnnotation(!OcrConfig.shared.captureLiveText && !OcrConfig.shared.qrDetect &&
                              OcrConfig.shared.privacyWholeLine, "OCR live settings")
        page.pinOption.performClick(nil)
        try requireAnnotation(pin.buildContextMenu().item(withTitle: L10n.tr("G_PIN_LIVE_TEXT"))?.state == .off,
                              "OCR setting to pin menu")
        try performPinMenu(pin, "G_PIN_LIVE_TEXT")
        try requireAnnotation(page.pinOption.state == .on, "pin menu to open OCR settings")
        page.resetPage()
        try requireAnnotation(OcrConfig.shared.captureLiveText && OcrConfig.shared.pinLiveText &&
                              OcrConfig.shared.qrDetect && !OcrConfig.shared.privacyWholeLine, "reset OCR page")
        settings.close()
        pin.panel.displayIfNeeded()
        CATransaction.flush()
        try await Task.sleep(for: .milliseconds(250))
        let area = frame.offsetBy(dx: -screen.frame.minX, dy: -screen.frame.minY).insetBy(dx: 12, dy: 12)

        func selectPin() async throws -> EditCheck {
            try await waitForText("dual-screen freeze") {
                NSApp.windows.compactMap { $0 as? OverlayPanel }.filter(\.isVisible).count == 2
            }
            guard let window = NSApp.windows.compactMap({ $0 as? OverlayPanel }).first(where: { $0.isVisible && $0.screen == screen })
            else { throw AnnotationFailure(check: "missing \(label) overlay") }
            return try selectLiveArea(window, area: area, requests: LiveTextRequests(), board: board)
        }

        for fromMenu in [true, false] {
            board.clearContents()
            if fromMenu { menu.performActionForItem(at: recognize) }
            if !fromMenu { try hotkey(.ocr) }
            let driver = try await selectPin()
            try await waitForText("automatic OCR") { driver.editor.ocrPanel != nil }
            let panel = try await readyPanel(driver.editor)
            try requireAnnotation(panel.editor.string.contains("Welcome"), "desktop OCR text \(label)")
            let overlay = driver.panel.canvas.session!
            driver.panel.makeKey()
            try requireAnnotation(panel.isFloatingPanel && !panel.isKeyWindow && overlay.hasActiveEscapeHotKey,
                                  "temporary OCR focus loss")
            overlay.focus()
            try requireAnnotation(panel.isKeyWindow && panel.firstResponder === panel.editor &&
                                  !overlay.hasActiveEscapeHotKey, "visible OCR reclaims focus")
            panel.close()
            if fromMenu {
                try driver.key(kVK_ANSI_C, [.command, .shift])
                guard let direct = driver.editor.ocrPanel, !direct.isVisible else {
                    throw AnnotationFailure(check: "background OCR copy")
                }
                overlay.focus()
                try requireAnnotation(!direct.hasFocus && overlay.hasActiveEscapeHotKey, "hidden OCR took focus")
                driver.panel.makeKey()
                try driver.key(kVK_ANSI_O, .command)
                let visible = try await readyPanel(driver.editor)
                try requireAnnotation(visible !== direct && visible.editor.string.contains("Welcome") &&
                                      board.string(forType: .string) == nil, "single Cmd O replaces direct copy")
                visible.sendEvent(ocrKey(visible, kVK_ANSI_O, .command))
                try requireAnnotation(driver.editor.ocrPanel == nil && driver.panel.isKeyWindow &&
                                      overlay.hasActiveEscapeHotKey, "Cmd O closes visible panel")
                try hotkey(.ocrCopy)
                try await waitForText("copy current selection") { !driver.panel.isVisible }
                try requireAnnotation(board.string(forType: .string)?.contains("Welcome") == true, "copied OCR")
                continue
            }
            driver.editor.selectTool(T_PEN)
            let point = CGPoint(x: 140, y: 85)
            driver.mouse(.leftMouseDown, point)
            try hotkey(.ocr)
            try hotkey(.ocrCopy)
            try requireAnnotation(driver.editor.isDrawing && driver.editor.ocrPanel == nil &&
                                  overlay.pendingSelectionAction == nil, "Carbon during stroke")
            overlay.escape()
            driver.editor.selectTool(T_NONE)
            menu.performActionForItem(at: privacy)
            try await waitForText("privacy on current selection") { driver.editor.hasMarks }
            driver.panel.canvas.session!.teardown()
        }
        board.clearContents()
        try hotkey(.ocrCopy)
        let copy = try await selectPin()
        try await waitForText("direct copy") { !copy.panel.isVisible }
        try requireAnnotation(board.string(forType: .string)?.contains("Welcome") == true, "direct OCR text")
        menu.performActionForItem(at: privacy)
        let masked = try await selectPin()
        try await waitForText("automatic privacy") { masked.editor.hasMarks }
        try requireAnnotation(masked.panel.canvas.session!.pendingSelectionAction == nil, "menu privacy consumed")
        try masked.key(kVK_ANSI_Z, .command)
        try requireAnnotation(!masked.editor.hasMarks, "undo privacy batch")
        try hotkey(.ocr)
        let current = try await readyPanel(masked.editor)
        try requireAnnotation(current.editor.string.contains("Welcome"), "recognize current selection")
        current.close()
        masked.panel.canvas.session!.teardown()
        print("PASS \(label) floating OCR focus / Carbon Esc, direct copy → Cmd O → toggle, Carbon blocked during stroke")
        print("PASS \(label) pin menu ↔ OCR settings, status menu OCR/privacy, registered Carbon OCR/copy, new and existing selection, privacy undo")
    }
    try await Task.sleep(for: .seconds(6))
    try checkServiceAbsent()
}

@MainActor private func checkDocument(_ out: OwnedOcrOut, text: String) throws {
    let lines = UnsafeBufferPointer(start: out.raw.line, count: Int(out.raw.n))
    let live = LiveTextSession()
    guard let pin = OwnedPinText(out, pixelSize: CGSize(width: 2560, height: 1440)) else {
        throw AnnotationFailure(check: "document PinText")
    }
    live.text = pin
    live.selectAll()
    let copied = live.copySelection() ?? ""
    try requireAnnotation(lines.count >= 44, "44-row document")
    var verifiedCharacters = 0
    for token in ["屏幕文字识别", "English", "日本語"] {
        guard text.contains(token), copied.contains(token) else {
            throw AnnotationFailure(check: "missing \(token) in OCR or PinText: \(text.prefix(240))")
        }
        for line in lines {
            let chars = UnsafeBufferPointer(start: out.raw.chars.p + Int(line.text), count: Int(line.len))
            let range = (String(decoding: chars, as: UTF16.self) as NSString).range(of: token)
            if range.location == NSNotFound { continue }
            for offset in range.location..<NSMaxRange(range) {
                let center = out.raw.centers.p[Int(line.text) + offset]
                let u = Float(center) / 65535
                let (a, b, _, d) = line.quad
                let x = Float(a.x + d.x) / 2 + u * Float(b.x - a.x)
                let y = Float(a.y + d.y) / 2 + u * Float(b.y - a.y)
                var pos = PinPos()
                let word = token == "English" ? token : String(decoding: [chars[offset]], as: UTF16.self)
                try requireAnnotation(pin_text_locate(pin.handle, x, y, false, &pos) &&
                                      (pos.ch == offset || pos.ch == offset + 1) &&
                                      live.beginSelection(at: CGPoint(x: CGFloat(x), y: CGFloat(y)), word: true) &&
                                      live.copySelection() == word, "locate/word/copy \(token) at \(offset)")
                let start = PinPos(line: pos.line, ch: Int32(offset))
                pin_text_select(pin.handle, start, PinPos(line: pos.line, ch: start.ch + 1))
                try requireAnnotation(live.copySelection() == String(decoding: [chars[offset]], as: UTF16.self),
                                      "single character \(offset) in \(token)")
                verifiedCharacters += 1
            }
            break
        }
    }
    try requireAnnotation(verifiedCharacters == 16, "expected 16 multilingual character checks")
}

@MainActor func measureS4D(_ mode: String) async throws {
    func sample(_ phase: String) async throws {
        print("PHASE=\(phase) pid=\(getpid())")
        fflush(stdout)
        let ack = await Task.detached { readLine() }.value
        try requireAnnotation(ack == "sampled", "S4 sampling handshake \(phase)")
    }

    func recognize(_ document: OwnedImg, table: OwnedImg, expectedTSV: String) async throws -> (Double, Int32) {
        let client = OcrXpcClient.shared
        let space = CGColorSpace(name: CGColorSpace.sRGB)!
        let start = ContinuousClock.now
        let (out, text) = try await client.recognize(document, space: space)
        let (_, grid) = try await client.recognize(table, space: space)
        let duration = (ContinuousClock.now - start).components
        try checkDocument(out, text: text.plain)
        let markdown = ["| Product | Color | Quantity |", "| --- | --- | --- |", "| Apple | Green | Three |",
                        "| Banana | Yellow | Five |", "| Cherry | Red | Seven |"].joined(separator: "\r\n")
        try requireAnnotation(grid.tableTSV == expectedTSV && grid.markdown == markdown, "exact TSV and Markdown")
        return (Double(duration.seconds) * 1000 + Double(duration.attoseconds) / 1e15, out.raw.n)
    }

    func stress() async throws {
        let space = CGColorSpace(name: CGColorSpace.sRGB)!
        let document = try ocrDocumentImage(space: space)
        let (table, expectedTSV) = try largeOcrTable(space: space)
        let codes = largeCodeImage()
        let privacy = try privacyChatImage(space: space)
        defer { withExtendedLifetime((document, table, codes, privacy)) {} }
        for round in 1...20 {
            _ = try await recognize(document, table: table, expectedTSV: expectedTSV)
            try requireAnnotation((await QrScanner.scan(codes)).count == 2, "M3 QR and barcode \(round)")
            try requireAnnotation(try await PrivacyRedactor.detect(privacy, space: space).count >= 5,
                                  "M3 privacy masks \(round)")

            let settings = SettingsWindowController()
            settings.present(.ocr)
            settings.window?.displayIfNeeded()
            guard let page = settings.window?.contentView as? OcrSettingsView else {
                throw AnnotationFailure(check: "M3 OCR preferences page")
            }
            page.captureOption.performClick(nil)
            page.pinOption.performClick(nil)
            page.qrOption.performClick(nil)
            page.privacyRange.selectItem(at: 1)
            NSApp.sendAction(page.privacyRange.action!, to: page.privacyRange.target, from: page.privacyRange)
            page.resetPage()
            try requireAnnotation(page.captureOption.state == .on && page.pinOption.state == .on &&
                                  page.qrOption.state == .on && page.privacyRange.indexOfSelectedItem == 0,
                                  "M3 OCR preference cycle \(round)")
            settings.close()
            print("ROUND=\(round) xpc=PASS pin_text=PASS table=PASS qr_barcode=PASS privacy=PASS settings=PASS")
            fflush(stdout)
        }
        try await sample("PEAK")
    }

    if mode == "ocr-stress" {
        try await Task.sleep(for: .seconds(10))
        try await sample("BASELINE")
        try await stress()
        let end = ContinuousClock.now
        try await Task.sleep(until: end + .seconds(6), clock: .continuous)
        try await sample("IDLE_6S")
        try await Task.sleep(until: end + .seconds(30), clock: .continuous)
        try await sample("IDLE_30S")
        return
    }

    let space = CGColorSpace(name: CGColorSpace.sRGB)!
    let document = try ocrDocumentImage(space: space)
    if mode == "accuracy" {
        let (table, expectedTSV) = try largeOcrTable(space: space)
        var durations = [Double]()
        for round in 1...10 {
            let (elapsed, count) = try await recognize(document, table: table, expectedTSV: expectedTSV)
            durations.append(elapsed)
            print(String(format: "M6_SAMPLE=%02d ms=%.3f lines=%d pin_text=PASS table=PASS", round, elapsed, count))
        }
        let sorted = durations.sorted()
        let p50 = (sorted[4] + sorted[5]) / 2
        let p95 = sorted[min(sorted.count - 1, Int(ceil(Double(sorted.count) * 0.95)) - 1)]
        print(String(format: "M6 p50_ms=%.3f p95_ms=%.3f max_ms=%.3f accuracy=100%%", p50, p95, sorted.last!))
        try await Task.sleep(for: .seconds(6))
        try checkServiceAbsent()
        return
    }

    if mode == "cpu" {
        let (out, text) = try await OcrXpcClient.shared.recognize(document, space: space)
        try checkDocument(out, text: text.plain)
        try await Task.sleep(for: .seconds(5))
        try await sample("CPU_START")
        try await Task.sleep(for: .seconds(10))
        try await sample("CPU_END")
        return
    }

    throw AnnotationFailure(check: "unknown S4 measurement mode \(mode)")
}

@MainActor func checkS4A(suite: String, desktop: Bool) async throws {
    try checkServiceAbsent()
    print("PASS startup pid=\(getpid()) pgrep -x MicaOCRService empty")
    let defaults = AppConfig.shared.defaults
    let saved = defaults.persistentDomain(forName: suite)
    defaults.removePersistentDomain(forName: suite)
    defer {
        defaults.removePersistentDomain(forName: suite)
        if let saved { defaults.setPersistentDomain(saved, forName: suite) }
    }
    let space = CGColorSpace(name: CGColorSpace.sRGB)!
    let mixed = try ocrImage(width: 2560, height: 1440, space: space, lines: [
        ("中文文字识别测试", 120, 180), ("Welcome to Mica", 120, 720), ("こんにちは世界", 120, 1240)
    ])
    let (grid, tsv) = try ocrTable(space: space)
    let client = OcrXpcClient(idleTimeoutMs: 1200)
    let pid = try await client.ping()
    try requireAnnotation(pid > 0 && pid != getpid(), "XPC ping")
    print("PASS NSXPCConnection ping pid=\(pid)")
    weak var released: OwnedOcrOut?
    do {
        let (out, result) = try await client.recognize(mixed, space: space)
        released = out
        try verifyWire(out, image: mixed)
        let text = result.plain.replacingOccurrences(of: " ", with: "")
        print("Vision 2560x1440 IOSurface: \(text.debugDescription)")
        try requireAnnotation(text.contains("中文") && text.contains("WelcometoMica") && text.contains("こんにちは"), "trilingual recall")
    }
    try requireAnnotation(released == nil, "retained OCR result")
    print("PASS zh/en/ja + OwnedOcrOut released")
    let (table, output) = try await client.recognize(grid, space: space)
    try verifyWire(table, image: grid)
    print("Vision grid: \(output.plain.debugDescription) TSV=\(String(describing: output.tableTSV))")
    try requireAnnotation(output.tableTSV == tsv && output.markdown?.hasPrefix("| Product | Color | Quantity |\r\n| --- | --- | --- |") == true &&
        OcrXpcClient.markdown("a|b\tc\r\nd") == "| a\\|b | c |\r\n| --- | --- |\r\n| d |  |", "TSV / Markdown")
    print("PASS grid TSV, Markdown escaped pipes and ragged row padding")
    let tall = try ocrImage(width: 900, height: 5100, space: space, lines: [
        ("Morning", 60, 110), ("Sunlight", 60, 1580), ("Evening", 60, 3080), ("Midnight", 60, 4970)
    ])
    let (bands, longText) = try await client.recognize(tall, space: space, background: true)
    try verifyWire(bands, image: tall)
    try requireAnnotation(longText.plain == "Morning\r\nSunlight\r\nEvening\r\nMidnight", "bands \(longText.plain)")
    print("PASS ocr_bands + ocr_add_band 900x5100 four lines, no duplicates")
    let pending = Task { try await client.recognize(mixed, space: space) }
    let deadline = ContinuousClock.now + .seconds(2)
    while !(await client.hasPendingRequest) && ContinuousClock.now < deadline { await Task.yield() }
    try requireAnnotation(await client.hasPendingRequest, "no request in flight")
    pending.cancel()
    do {
        _ = try await pending.value
        throw AnnotationFailure(check: "cancel")
    } catch is CancellationError {
        print("PASS cancel(requestID:) in flight")
    }
    let before = try await client.ping()
    try requireAnnotation(before > 0 && before != getpid() && kill(before, SIGKILL) == 0, "kill -9")
    print("kill -9 \(before)")
    try await Task.sleep(for: .milliseconds(200))
    let (_, rebuilt) = try await client.recognize(grid, space: space)
    let after = try await client.ping()
    try requireAnnotation(after > 0 && after != before && after != getpid() && rebuilt.tableTSV == tsv, "restart")
    print("PASS rebuilt pid=\(after) TSV identical")
    let board = NSPasteboard.withUniqueName()
    defer { board.releaseGlobally() }
    try await checkOcrPanel(client, grid: grid, space: space, expected: output, board: board)
    try requireAnnotation(try await client.ping() == after, "panel service PID")
    try await Task.sleep(for: .milliseconds(2500))
    try requireAnnotation(kill(after, 0) != 0 && errno == ESRCH, "idle PID still alive")
    try checkServiceAbsent()
    print("PASS idle 1200 ms, 2.5 s later pid=\(after) gone, pgrep -x MicaOCRService empty")
    let short = OcrXpcClient(idleTimeoutMs: 500)
    let original = try await short.ping()
    let interrupted = Task { try await short.recognize(grid, space: space) }
    try await waitForText("request before interruption") { await short.hasPendingRequest }
    try requireAnnotation(original > 0 && original != getpid() && kill(original, SIGKILL) == 0, "interrupt OCR in flight")
    let (_, recovered) = try await interrupted.value
    let replacement = try await short.ping()
    try requireAnnotation(replacement > 0 && replacement != original && recovered.tableTSV == tsv, "in-flight recovery")
    for index in 0..<6 {
        try await Task.sleep(for: .milliseconds(500))
        if index.isMultiple(of: 2) {
            try requireAnnotation(try await short.ping() > 0, "idle boundary ping \(index)")
        }
        let (_, result) = try await short.recognize(grid, space: space)
        try requireAnnotation(result.tableTSV == tsv, "idle boundary TSV \(index)")
    }
    try await Task.sleep(for: .milliseconds(1500))
    try checkServiceAbsent()
    print("PASS in-flight XPC restart, 6/6 idle boundary 500 ms ping / OCR, identical TSV, service gone")
    if desktop { try await checkOcrDesktop(board, tsv: tsv) }
}

@MainActor private func ocrKey(_ window: NSWindow, _ code: Int, _ flags: NSEvent.ModifierFlags = []) -> NSEvent {
    NSEvent.keyEvent(with: .keyDown, location: .zero, modifierFlags: flags,
                     timestamp: ProcessInfo.processInfo.systemUptime, windowNumber: window.windowNumber,
                     context: nil, characters: "", charactersIgnoringModifiers: "", isARepeat: false,
                     keyCode: UInt16(code))!
}

@MainActor private func readyPanel(_ editor: AnnotationSessionControlling) async throws -> OcrPanelController {
    guard let panel = editor.ocrPanel as? OcrPanelController else { throw AnnotationFailure(check: "no OCR panel") }
    let deadline = ContinuousClock.now + .seconds(16)
    while !panel.copyButton.isEnabled {
        if .now > deadline { throw AnnotationFailure(check: "OCR panel not ready") }
        try await Task.sleep(for: .milliseconds(20))
    }
    try requireAnnotation(panel.isVisible && panel.isKeyWindow && panel.firstResponder === panel.editor &&
                          panel.screen!.visibleFrame.contains(panel.frame), "OCR panel placement / focus \(panel.frame)")
    return panel
}

@MainActor private func checkOcrPanel(_ client: OcrXpcClient, grid: OwnedImg, space: CGColorSpace,
                                      expected: OcrTextOutput, board: NSPasteboard) async throws {
    let area = NSScreen.screens[0].visibleFrame.insetBy(dx: 20, dy: 20)
    let frame = CGRect(x: area.minX, y: area.midY - 120, width: 640, height: 240)
    let delegate = AppDelegate()
    let manager = delegate.ensurePinManager()
    manager.pasteboard = board
    defer { manager.closeAll() }
    guard let pin = manager.addCapturePin(img: grid, colorSpace: space, originScale: 2, frame: frame)
    else { throw AnnotationFailure(check: "OCR pin") }
    pin.beginEditing()
    guard let controller = pin.editorController, let editor = controller.editor as? AnnotationSession
    else { throw AnnotationFailure(check: "pin editor") }
    editor.makeOcrPanel = { OcrPanelController(service: client) }
    try requireAnnotation(pin.handleKeyDown(ocrKey(pin.panel, kVK_ANSI_O, .command)), "pin Cmd O")
    let panel = try await readyPanel(editor)
    let buttons = panel.contentView!.subviews.compactMap { $0 as? NSButton }
    try requireAnnotation(panel.frame.minX > frame.maxX && buttons == [panel.table, panel.markdown, panel.dismiss, panel.copyButton] &&
                          !panel.table.isHidden && !panel.markdown.isHidden && panel.editor.string == expected.tableTSV &&
                          panel.editor.defaultParagraphStyle?.tabStops.count == 3 &&
                          panel.editor.enclosingScrollView?.hasHorizontalScroller == true, "pin table layout / actions")
    try press(panel.markdown)
    try requireAnnotation(panel.editor.string == expected.markdown && panel.editor.font?.isFixedPitch == true &&
                          panel.editor.backgroundColor.brightnessComponent < 0.3, "Markdown style")
    panel.editor.insertText("Edited", replacementRange: NSRange(location: 0, length: 0))
    let edited = panel.editor.string
    try press(panel.markdown)
    try requireAnnotation(panel.editor.string == expected.plain && panel.editor.textContainer?.widthTracksTextView == true,
                          "plain wrapping")
    try press(panel.table)
    try requireAnnotation(panel.editor.string == expected.tableTSV, "TSV draft")
    try press(panel.markdown)
    panel.sendEvent(ocrKey(panel, kVK_Return, .control))
    try requireAnnotation(edited.hasPrefix("Edited") && board.string(forType: .string) == edited && !panel.isVisible &&
                          editor.ocrPanel == nil && pin.panel.isKeyWindow && pin.panel.firstResponder === controller.canvasView,
                          "Ctrl Return edited copy / pin focus")
    try requireAnnotation(pin.handleKeyDown(ocrKey(pin.panel, kVK_ANSI_O, .control)), "pin Ctrl O")
    let second = try await readyPanel(editor)
    let right = frame.offsetBy(dx: area.maxX - frame.maxX, dy: 0)
    second.show(grid, space: space, beside: right, pasteboard: board, direct: false)
    try requireAnnotation(second.frame.maxX < right.minX, "place left")
    second.show(grid, space: space, beside: area, pasteboard: board, direct: false)
    try requireAnnotation(area.contains(second.frame) && second.frame.maxX > area.midX, "place inside")
    try press(second.dismiss)
    try requireAnnotation(editor.ocrPanel == nil && pin.panel.isKeyWindow && pin.panel.firstResponder === controller.canvasView,
                          "dismiss / focus")
    print("PASS pin Cmd/Ctrl O, right/left/inside, TSV stops + scroll, Markdown code, wrap, four buttons (no translation), edited Ctrl Return + dismiss restore focus")
}

@MainActor private func checkOcrDesktop(_ board: NSPasteboard, tsv: String) async throws {
    let screens = NSScreen.screens
    let geometry = DisplayGeometry(screens: screens)
    let coordinator = CaptureCoordinator()
    let pages = ScreenCapturer.windowCandidates().filter { $0.title.contains("Mica S4A") }
    for screen in screens {
        let bounds = geometry.toQuartz(screen.frame)
        guard let page = pages.first(where: { bounds.contains($0.quartzBounds) })?.quartzBounds
        else { throw AnnotationFailure(check: "open the Mica S4A fixture on \(screen.localizedName)") }
        let grid = CGRect(x: page.minX + 30 - bounds.minX, y: page.maxY - 310 - bounds.minY, width: 700, height: 260)
        for direct in [false, true] {
            board.clearContents()
            coordinator.startCapture()
            let deadline = ContinuousClock.now + .seconds(8)
            while NSApp.windows.compactMap({ $0 as? OverlayPanel }).filter(\.isVisible).count < screens.count {
                if .now > deadline { throw AnnotationFailure(check: "desktop capture") }
                try await Task.sleep(for: .milliseconds(20))
            }
            guard let window = NSApp.windows.compactMap({ $0 as? OverlayPanel }).first(where: { $0.isVisible && $0.screen == screen }),
                  let overlay = window.canvas.session else { throw AnnotationFailure(check: "capture window") }
            defer { overlay.teardown() }
            overlay.pasteboard = board
            window.makeKey()
            let area = grid.offsetBy(dx: 0, dy: direct ? 0 : -300)
            func mouse(_ type: NSEvent.EventType, x: CGFloat, y: CGFloat) {
                let location = CGPoint(x: x, y: bounds.height - y)
                NSApp.sendEvent(NSEvent.mouseEvent(with: type, location: location, modifierFlags: [],
                                                  timestamp: ProcessInfo.processInfo.systemUptime,
                                                  windowNumber: window.windowNumber, context: nil, eventNumber: 1,
                                                  clickCount: 1, pressure: 1)!)
            }
            mouse(.leftMouseDown, x: area.minX, y: area.minY)
            mouse(.leftMouseDragged, x: area.maxX, y: area.maxY)
            mouse(.leftMouseUp, x: area.maxX, y: area.maxY)
            guard let editor = overlay.editor as? AnnotationSession else { throw AnnotationFailure(check: "select webpage") }
            let driver = EditCheck(panel: window, editor: editor, origin: area.origin, desktop: true)
            let label = "\(screen.localizedName) \(Int(screen.backingScaleFactor))x"
            if direct {
                try driver.key(kVK_ANSI_C, [.command, .shift])
                let end = ContinuousClock.now + .seconds(16)
                while window.isVisible && .now < end { try await Task.sleep(for: .milliseconds(20)) }
                try requireAnnotation(!window.isVisible && board.string(forType: .string) == tsv, "direct TSV")
                print("PASS \(label) Shift Cmd C copied exact TSV and ended capture")
                continue
            }
            try driver.key(kVK_ANSI_O, .command)
            let panel = try await readyPanel(editor)
            print("\(label) webpage \(page) OCR \(panel.editor.string.debugDescription)")
            try requireAnnotation(panel.editor.string.contains("Welcome") && panel.table.isHidden &&
                                  !overlay.hasActiveEscapeHotKey, "web text / Carbon suspended")
            NSApp.sendEvent(ocrKey(panel, kVK_Escape))
            try requireAnnotation(editor.ocrPanel == nil && overlay.hasActiveEscapeHotKey && window.isVisible &&
                                  window.isKeyWindow, "Escape restores selection")
            try driver.key(kVK_ANSI_O, .control)
            driver.drag(CGPoint(x: 50, y: 80), CGPoint(x: 50, y: 380))
            let moved = try await readyPanel(editor)
            print("\(label) moved OCR \(moved.editor.string.debugDescription)")
            try requireAnnotation(moved.editor.string == tsv, "drag to table")
            driver.drag(CGPoint(x: 700, y: 430), CGPoint(x: 724, y: 430))
            try requireAnnotation(!moved.copyButton.isEnabled && editor.history.selection.width == 724, "resize rerun")
            let resized = try await readyPanel(editor)
            try requireAnnotation(resized.editor.string == tsv && !overlay.hasActiveEscapeHotKey, "resize TSV")
            try press(resized.markdown)
            try requireAnnotation(resized.editor.string == OcrXpcClient.markdown(tsv), "desktop Markdown")
            try press(resized.table)
            resized.editor.insertText("Item", replacementRange: NSRange(location: 0, length: 7))
            NSApp.sendEvent(ocrKey(resized, kVK_Return, .command))
            try requireAnnotation(!window.isVisible && board.string(forType: .string) == tsv.replacingOccurrences(of: "Product", with: "Item"),
                                  "desktop edited Cmd Return")
            print("PASS \(label) Cmd O, Escape / Carbon, Ctrl O, move + resize OCR, Markdown / table, edited Cmd Return and teardown")
        }
    }
    let pid = try await OcrXpcClient.shared.ping()
    try await Task.sleep(for: .seconds(6))
    try requireAnnotation(kill(pid, 0) != 0 && errno == ESRCH, "desktop idle PID")
    try checkServiceAbsent()
    print("PASS default idle 4000 ms, 6 s later pid=\(pid) gone, pgrep -x MicaOCRService empty")
}

private actor LiveTextRequests: OcrServiceProviding {
    let client = OcrXpcClient.shared
    private(set) var starts = [TimeInterval]()
    private(set) var cancelled = 0

    func recognize(_ image: OwnedImg, space: CGColorSpace, background: Bool) async throws -> (OwnedOcrOut, OcrTextOutput) {
        starts.append(ProcessInfo.processInfo.systemUptime)
        defer { if Task.isCancelled { cancelled += 1 } }
        return try await client.recognize(image, space: space, background: background)
    }
}

@MainActor private func waitForText(_ check: String, until ready: () async -> Bool) async throws {
    let deadline = ContinuousClock.now + .seconds(16)
    while !(await ready()) {
        if .now > deadline { throw AnnotationFailure(check: check) }
        try await Task.sleep(for: .milliseconds(10))
    }
}

private let liveSample = "中文文字识别测试\r\nWelcome\r\nこんにちは世界"
private let han = CGPoint(x: 100, y: 90)
private let english = CGPoint(x: 150, y: 210)
private let kana = CGPoint(x: 100, y: 330)
private let lineStart = CGPoint(x: 86, y: 90)
private let lineEnd = CGPoint(x: 420, y: 330)

@MainActor private func selectLiveArea(_ window: OverlayPanel, area: CGRect, requests: LiveTextRequests,
                                       board: NSPasteboard) throws -> EditCheck {
    guard let overlay = window.canvas.session else { throw AnnotationFailure(check: "no active overlay") }
    overlay.pasteboard = board
    overlay.makeLiveText = { LiveTextSession(service: requests) }
    window.makeKey()
    for (type, x, y) in [(NSEvent.EventType.leftMouseDown, area.minX, area.minY),
                         (.leftMouseDragged, area.maxX, area.maxY), (.leftMouseUp, area.maxX, area.maxY)] {
        let location = CGPoint(x: x, y: window.frame.height - y)
        NSApp.sendEvent(NSEvent.mouseEvent(with: type, location: location, modifierFlags: [],
                                          timestamp: ProcessInfo.processInfo.systemUptime,
                                          windowNumber: window.windowNumber, context: nil,
                                          eventNumber: 1, clickCount: 1, pressure: 1)!)
    }
    guard let editor = overlay.editor as? AnnotationSession else { throw AnnotationFailure(check: "select live area") }
    return EditCheck(panel: window, editor: editor, origin: area.origin, desktop: true)
}

@MainActor private func exerciseLiveText(_ driver: EditCheck, board: NSPasteboard, requests: LiveTextRequests,
                                         manager: PinManager, start: TimeInterval, desktop: Bool) async throws {
    let overlay = driver.panel.canvas.session!
    let label = desktop ? "\(driver.panel.screen!.localizedName) \(Int(driver.editor.scale))x" : "synthetic 1x"
    overlay.onPin = { img, space, scale, frame, text, codes in
        manager.addCapturePin(img: img, colorSpace: space, originScale: scale, frame: frame, text: text, codes: codes)
    }
    try await waitForText("overlay OCR") { overlay.liveText?.text != nil }
    let delay = (await requests.starts[0] - start) * 1000
    try requireAnnotation(delay >= 180, "scan before debounce \(delay)")
    let live = overlay.liveText!
    live.selectAll()
    print("\(label) Vision \(live.copySelection()?.debugDescription ?? "-") debounce=\(Int(delay))ms")
    live.clearSelection()
    driver.mouse(.mouseMoved, han)
    try requireAnnotation(NSCursor.current == .iBeam && driver.panel.canvas.sampledColor == nil, "text hover / picker")
    for (point, expected) in [(han, "中"), (english, "Welcome"), (kana, "こ")] {
        driver.mouse(.leftMouseDown, point, clicks: 2)
        driver.mouse(.leftMouseUp, point, clicks: 2)
        try requireAnnotation(live.copySelection() == expected && driver.panel.canvas.textHighlight?.path != nil,
                              "word \(expected) got \(String(describing: live.copySelection()))")
    }
    try driver.key(kVK_ANSI_C, .command)
    try requireAnnotation(board.string(forType: .string) == "こ" && driver.panel.isVisible, "copy without closing")
    try driver.key(kVK_ANSI_A, .command)
    try requireAnnotation(live.copySelection() == liveSample, "Cmd A")
    try driver.key(kVK_Escape)
    try requireAnnotation(driver.panel.canvas.textHighlight == nil && !live.hasSelection && driver.panel.isVisible, "Esc clears")
    driver.mouse(.leftMouseDown, han)
    driver.mouse(.rightMouseDown, han)
    driver.mouse(.rightMouseUp, han)
    driver.mouse(.leftMouseUp, han)
    try requireAnnotation(overlay.editor === driver.editor && !live.hasSelection, "right cancels drag")
    driver.drag(lineStart, lineEnd)
    try driver.key(kVK_ANSI_C, .control)
    try requireAnnotation(board.string(forType: .string) == liveSample, "cross-line drag \(String(describing: live.copySelection()))")
    print("PASS \(label) 中 / Welcome / こ, iBeam, exact CRLF pin_text_copy_sel, Cmd/Ctrl C keeps overlay, Cmd A, Esc, right-click")
    let seed = live.text!
    try press(driver.editor.toolbar.main.buttons.first { $0.tag == AnnotationToolbarView.pinTag }!)
    guard let pin = manager.pins.first else { throw AnnotationFailure(check: "handoff") }
    defer { pin.closePin() }
    try requireAnnotation(!driver.panel.isVisible && live.text == nil && pin.liveText.text === seed && !pin.liveText.hasSelection,
                          "same PinText, cleared")
    func mouse(_ type: NSEvent.EventType, _ point: CGPoint, clicks: Int = 1, flags: NSEvent.ModifierFlags = []) {
        let size = pin.contentView.bounds.size
        let location = CGPoint(x: point.x * size.width / 760, y: size.height - point.y * size.height / 460)
        pin.panel.sendEvent(NSEvent.mouseEvent(with: type, location: location, modifierFlags: flags,
                                              timestamp: ProcessInfo.processInfo.systemUptime,
                                              windowNumber: pin.panel.windowNumber, context: nil,
                                              eventNumber: 1, clickCount: clicks, pressure: 1)!)
    }
    func shortcut(_ key: Int, _ flags: NSEvent.ModifierFlags = .command) throws {
        try requireAnnotation(pin.handleKeyDown(ocrKey(pin.panel, key, flags)), "pin key \(key)")
    }
    mouse(.leftMouseDown, english, clicks: 2)
    mouse(.leftMouseUp, english, clicks: 2)
    try shortcut(kVK_ANSI_C)
    try requireAnnotation(pin.hudText == L10n.tr("PIN_TEXT_COPIED") && board.string(forType: .string) == "Welcome",
                          "double click word, copy text")
    let menu = pin.buildContextMenu()
    let titles = ["PM_COPY_TEXT", "PM_COPY_IMAGE"].map { L10n.tr($0).components(separatedBy: "\t")[0] }
    try requireAnnotation(menu.items.prefix(2).map(\.title) == titles, "selected pin menu")
    try await Task.sleep(for: .milliseconds(210))
    try requireAnnotation(await requests.starts.count == 1, "handoff repeated recognition")
    print("PASS \(label) immediate pin word selection, identical PinText, XPC requests == 1")
    let original = pin.contentView.textHighlight!.path!.boundingBoxOfPath
    if desktop, let home = pin.panel.screen,
       let other = NSScreen.screens.first(where: { $0.backingScaleFactor != home.backingScaleFactor }) {
        let origin = pin.panel.frame.origin
        for screen in [other, home] {
            let center = CGPoint(x: screen.frame.midX - pin.panel.frame.width / 2,
                                 y: screen.frame.midY - pin.panel.frame.height / 2)
            pin.panel.setFrameOrigin(screen == home ? origin : center)
            try await waitForText("screen backing scale") {
                pin.panel.screen == screen && pin.contentView.textHighlight?.contentsScale == screen.backingScaleFactor
            }
            try requireAnnotation(pin.contentView.textHighlight?.path?.boundingBoxOfPath == original &&
                                  pin.liveText.copySelection() == "Welcome", "screen change drift")
        }
        print("PASS \(label) same selected pin moved to \(other.localizedName) and back, backing scale updated, path drift=0")
    }
    for zoom: CGFloat in [0.5, 1, 2, 1] {
        let frame = pin.panel.frame
        pin.beginPinch(anchorScreenPt: CGPoint(x: frame.midX, y: frame.midY))
        pin.updatePinch(magnification: zoom / CGFloat(pin.zoom) - 1)
        pin.endPinch()
        pin.panel.layoutIfNeeded()
        let layer = pin.contentView.textHighlight!
        let expected = original.applying(CGAffineTransform(scaleX: zoom, y: zoom))
        try requireAnnotation(CGFloat(pin.zoom) == zoom && layer.frame == pin.contentView.bounds &&
                              layer.path!.boundingBoxOfPath == expected, "pinch \(zoom) highlight drift")
        try shortcut(kVK_Escape, [])
        try requireAnnotation(!pin.isClosed && pin.contentView.textHighlight == nil, "pin Esc")
        mouse(.leftMouseDown, english, clicks: 2)
        mouse(.leftMouseUp, english, clicks: 2)
        try requireAnnotation(pin.liveText.copySelection() == "Welcome" &&
                              pin.contentView.textHighlight?.path?.boundingBoxOfPath == expected, "zoom hit")
    }
    mouse(.leftMouseDown, lineStart)
    mouse(.leftMouseDragged, lineEnd)
    mouse(.leftMouseUp, lineEnd)
    try requireAnnotation(pin.liveText.copySelection() == liveSample, "pin drag across lines")
    try shortcut(kVK_Escape, [])
    try shortcut(kVK_ANSI_C)
    try requireAnnotation(board.data(forType: .png) != nil && pin.hudText == L10n.tr("PIN_COPIED"), "copy image")
    try shortcut(kVK_ANSI_A)
    try requireAnnotation(pin.liveText.copySelection() == liveSample, "pin select all")
    mouse(.leftMouseDown, han, flags: .option)
    try requireAnnotation(pin.contentView.isDragging && !pin.liveText.hasSelection, "Option move")
    mouse(.leftMouseUp, han, flags: .option)
    print("PASS \(label) pinch 50/100/200% hit and path drift=0, drag, Esc, Cmd C image/text, Cmd A, Option move")
    try performPinMenu(pin, "PM_OCR")
    try await waitForText("PM_OCR") { pin.hudText == L10n.tr("OCR_COPIED") }
    try requireAnnotation(board.string(forType: .string) == liveSample, "PM_OCR exact text")
    try performPinMenu(pin, "G_PIN_LIVE_TEXT")
    try requireAnnotation(!OcrConfig.shared.pinLiveText, "toggle off")
    mouse(.leftMouseDown, han)
    try requireAnnotation(pin.contentView.isDragging, "text disabled")
    mouse(.leftMouseUp, han)
    try performPinMenu(pin, "G_PIN_LIVE_TEXT")
    try shortcut(kVK_Space, [])
    let editor = pin.editorController!.editor as! AnnotationSession
    editor.selectTool(T_MARKER)
    mouse(.leftMouseDown, lineStart)
    mouse(.leftMouseDragged, lineEnd)
    mouse(.leftMouseUp, lineEnd)
    let count = await requests.starts.count
    try requireAnnotation(count == 2 && editor.history.annotations.first?.raw.fill == MARKER_TEXT &&
                          editor.history.annotations.first?.raw.npt == 12, "pin smart marker reused seed")
    try shortcut(kVK_Return, [])
    try requireAnnotation(pin.liveText.text == nil, "writeback invalidates")
    print("PASS \(label) PM_OCR, G_PIN_LIVE_TEXT off/on, pin edit reused PinText for 3 marker quads, writeback invalidated")
    mouse(.leftMouseDown, CGPoint(x: 650, y: 70), clicks: 2)
    try requireAnnotation(pin.isClosed && manager.count == 0, "blank double click closes")
}

@MainActor private func performPinMenu(_ pin: PinWindowController, _ key: String) throws {
    let menu = pin.buildContextMenu()
    let index = menu.indexOfItem(withTitle: L10n.tr(key))
    try requireAnnotation(index >= 0 && menu.item(at: index)?.isEnabled == true, "missing \(key)")
    menu.performActionForItem(at: index)
}

@MainActor private func checkInvertedText() throws {
    let corners = [CGPoint(x: 678, y: 138), CGPoint(x: 326, y: 136),
                   CGPoint(x: 326, y: 96), CGPoint(x: 678, y: 98)]
    let line = MicaOCRLine(corners: corners.map { CGPoint(x: $0.x / 800, y: 1 - $0.y / 200) },
                           score: 1, units: Array("AB CD".utf16), centers: [6554, 19661, 32768, 45875, 58982])
    let out = try OwnedOcrOut(frame: MicaOCRLine.encode([line]), width: 800, height: 200)
    guard let text = OwnedPinText(out, pixelSize: CGSize(width: 800, height: 200)) else {
        throw AnnotationFailure(check: "inverted PinText")
    }
    let live = LiveTextSession()
    live.text = text
    var first = PinPos(), last = PinPos()
    try requireAnnotation(out.raw.line[0].direction == OCR_SLANTED &&
                          pin_text_locate(text.handle, 660, 118, false, &first) && first.ch == 0 &&
                          pin_text_locate(text.handle, 340, 116, false, &last) && last.ch == 5, "180° character order")
    for (x, word) in [(660, "AB"), (340, "CD")] {
        try requireAnnotation(live.beginSelection(at: CGPoint(x: x, y: 117), word: true) &&
                              live.copySelection() == word, "180° word \(word)")
    }
    let quad = live.rangeQuads(first, last, padX: 0, padY: 0)
    try requireAnnotation(quad.count == 4 && quad[0].x > quad[1].x && quad[0].y > quad[3].y, "180° marker")
    print("PASS 180° Vision corners, right-to-left character / word / marker")
}

@MainActor func checkS4B(suite: String, desktop: Bool) async throws {
    let defaults = AppConfig.shared.defaults
    let saved = defaults.persistentDomain(forName: suite)
    defaults.removePersistentDomain(forName: suite)
    defer {
        defaults.removePersistentDomain(forName: suite)
        if let saved { defaults.setPersistentDomain(saved, forName: suite) }
    }
    try checkServiceAbsent()
    let coordinator = CaptureCoordinator()
    try requireAnnotation(defaults.object(forKey: "pin_live_text") == nil &&
                          defaults.object(forKey: "capture_live_text") == nil, "eager OCR configuration")
    try requireAnnotation(OcrConfig.shared.pinLiveText && OcrConfig.shared.captureLiveText, "live defaults")
    try checkInvertedText()
    let board = NSPasteboard.withUniqueName()
    defer { board.releaseGlobally() }
    let screens = NSScreen.screens
    let geometry = DisplayGeometry(screens: screens)
    let space = CGColorSpace(name: CGColorSpace.sRGB)!
    let sample = try ocrImage(width: 900, height: 600, space: space, lines: [
        ("中文文字识别测试", 120, 145), ("Welcome", 120, 265), ("こんにちは世界", 120, 385)
    ])
    let frame = CGRect(x: 80, y: 80, width: 900, height: 600)
    let area = CGRect(x: 40, y: 40, width: 760, height: 460)
    let snapshot = DisplaySnapshot(displayID: screens[0].displayID, appKitFrame: geometry.toAppKit(frame),
                                   quartzFrame: frame, safeTopInset: 0, scale: 1, colorSpace: .sRGB,
                                   cgImage: MicaSurface.makeCGImage(from: sample, colorSpace: space)!)
    let pages = desktop ? ScreenCapturer.windowCandidates().filter { $0.title.contains("Mica S4B") } : []
    for screen in screens.prefix(desktop ? screens.count : 1) {
        let requests = LiveTextRequests()
        let manager = PinManager { LiveTextSession(service: requests) }
        manager.pasteboard = board
        manager.makeEditor = { image, space, scale in
            AnnotationSession(baseImg: image, colorSpace: space, scale: scale, annotations: [], isPictureMode: true)
        }
        defer { manager.closeAll() }
        let synthetic = OverlaySessionController()
        synthetic.makeEditor = { image, space, scale in
            AnnotationSession(baseImg: image, colorSpace: space, scale: scale, annotations: [], isPictureMode: false)
        }
        var rect = area
        if desktop {
            let bounds = geometry.toQuartz(screen.frame)
            guard let page = pages.first(where: { bounds.contains($0.quartzBounds) })?.quartzBounds
            else { throw AnnotationFailure(check: "open Mica S4B on \(screen.localizedName)") }
            rect = area.offsetBy(dx: page.minX - bounds.minX, dy: page.maxY - 600 - bounds.minY)
            print("Webpage \(page) selection \(rect)")
            coordinator.startCapture()
            try await waitForText("desktop capture") {
                NSApp.windows.compactMap { $0 as? OverlayPanel }.filter(\.isVisible).count == screens.count
            }
        }
        if !desktop {
            synthetic.begin(geometry: geometry, desktop: frame, mode: .selection)
            synthetic.present(snapshot)
        }
        guard let window = NSApp.windows.compactMap({ $0 as? OverlayPanel }).first(where: { $0.isVisible && $0.screen == screen })
        else { throw AnnotationFailure(check: "live overlay") }
        defer { window.canvas.session?.teardown() }
        let start = ProcessInfo.processInfo.systemUptime
        let driver = try selectLiveArea(window, area: rect, requests: requests, board: board)
        try await exerciseLiveText(driver, board: board, requests: requests, manager: manager, start: start, desktop: desktop)
        if !desktop {
            synthetic.begin(geometry: geometry, desktop: frame, mode: .selection)
            synthetic.present(snapshot)
            guard let active = NSApp.windows.compactMap({ $0 as? OverlayPanel }).first(where: { $0.canvas.session === synthetic })
            else { throw AnnotationFailure(check: "marker overlay") }
            let marker = try selectLiveArea(active, area: rect, requests: requests, board: board)
            try await checkSmartMarker(marker, requests: requests)
            synthetic.teardown()
            try await checkLiveRescan(sample, space: space, board: board)
        }
    }
    let pid = try await OcrXpcClient.shared.ping()
    try await Task.sleep(for: .seconds(6))
    try checkServiceAbsent()
    print("PASS idle 6s pid=\(pid) gone, pgrep -x MicaOCRService empty")
}

@MainActor private func checkSmartMarker(_ driver: EditCheck, requests: LiveTextRequests) async throws {
    let overlay = driver.panel.canvas.session!
    let editor = driver.editor
    let original = editor.history.selection
    try await waitForText("option test OCR") { overlay.liveText?.text != nil }
    driver.drag(english, CGPoint(x: english.x + 20, y: english.y + 10), .option)
    try requireAnnotation(editor.history.selection == original.offsetBy(dx: 20, dy: 10) &&
                          overlay.liveText?.text == nil, "Option moves selection")
    OcrConfig.shared.captureLiveText = false
    defer { OcrConfig.shared.captureLiveText = true }
    let before = await requests.starts.count
    try await Task.sleep(for: .milliseconds(220))
    try requireAnnotation(await requests.starts.count == before, "disabled OCR")
    editor.selectTool(T_MARKER)
    try driver.property("MARKER_MODE_SMART")
    try await waitForText("marker requests OCR despite disabled capture_live_text") { overlay.liveText?.text != nil }
    try requireAnnotation(editor.cursor(at: han, flags: [], edges: []) == .iBeam &&
                          editor.cursor(at: han, flags: .option, edges: []) != .iBeam, "marker cursor")
    let base = editor.exportOwnedImage()!
    driver.drag(english, english)
    try requireAnnotation(!editor.hasMarks, "empty range dropped")
    driver.mouse(.leftMouseDown, lineStart)
    driver.mouse(.leftMouseDragged, lineEnd)
    editor.tick()
    let dirty = editor.lastDirtyRect
    driver.mouse(.leftMouseUp, lineEnd)
    guard let mark = editor.history.annotations.first else { throw AnnotationFailure(check: "no marker") }
    try requireAnnotation(mark.raw.fill == MARKER_TEXT && mark.raw.npt == 12 && mark.raw.radius == 3 &&
                          editor.tester.handles(mark.raw).isEmpty && dirty.left > 0 && dirty.right < base.raw.w,
                          "incremental marker geometry")
    let reference = base.copy()!
    let bytes = Int(base.raw.w * base.raw.h) * 4
    let matches = DrawQueue.sync {
        var marker = mark.raw
        reference.withSurf(ox: editor.selectionRect.left, oy: editor.selectionRect.top) { ov_marker_render(&marker, &$0) }
        var equal = true
        MicaSurface.withLockedSurf(surface: editor.ioSurface!, clip: editor.selectionRect) { surface in
            for y in 0..<Int(base.raw.h) {
                let expected = reference.raw.px + y * Int(base.raw.w)
                if memcmp(expected, surface.px + y * Int(surface.stride), Int(base.raw.w) * 4) != 0 { equal = false }
            }
        }
        return equal
    }
    let output = editor.exportOwnedImage()!
    try requireAnnotation(matches && memcmp(output.raw.px, reference.raw.px, bytes) == 0 &&
                          memcmp(output.raw.px, base.raw.px, bytes) != 0, "ov_marker_render byte comparison")
    editor.selectTool(T_NONE)
    let left = mark.raw.pt[0].x
    driver.drag(han, CGPoint(x: han.x + 10, y: han.y))
    try requireAnnotation(editor.selected === mark && mark.raw.pt[0].x == left + 10, "hit and move marker")
    editor.setColor(0x55FFAA)
    try requireAnnotation(mark.raw.color == 0x55FFAA, "recolor")
    try driver.key(kVK_Delete)
    try requireAnnotation(!editor.hasMarks, "delete")
    for _ in 0..<3 { try driver.key(kVK_ANSI_Z, .command) }
    let undone = editor.exportOwnedImage()!
    try requireAnnotation(memcmp(undone.raw.px, reference.raw.px, bytes) == 0, "undo delete, color and move")
    editor.undo()
    editor.selectTool(T_MARKER)
    driver.mouse(.leftMouseDown, han, flags: .option)
    driver.mouse(.leftMouseDragged, CGPoint(x: 160, y: 132), flags: .option)
    driver.mouse(.leftMouseUp, CGPoint(x: 210, y: 90), flags: .option)
    let stroke = editor.history.annotations.first?.raw
    try requireAnnotation(stroke?.fill == MARKER_SMART && stroke?.npt == 3 && stroke?.pt[1].y == 111,
                          "Option freehand smoothing")
    print("PASS Option moves overlay, capture_live_text off, MARKER_MODE_SMART on demand, 3 quads, IOSurface + export \(bytes) bytes identical to ov_marker_render, hit/move/recolor/delete/undo, Option smoothed")
}

@MainActor private func checkLiveRescan(_ image: OwnedImg, space: CGColorSpace, board: NSPasteboard) async throws {
    let requests = LiveTextRequests()
    let manager = PinManager { LiveTextSession(service: requests) }
    manager.pasteboard = board
    defer { manager.closeAll() }
    let frame = CGRect(x: 160, y: 160, width: 450, height: 300)
    let pin = manager.addCapturePin(img: image, colorSpace: space, originScale: 2, frame: frame)!
    try await waitForText("pin XPC in flight") { await requests.client.hasPendingRequest }
    let rotated = ProcessInfo.processInfo.systemUptime
    pin.applyTransform(.clockwise)
    try requireAnnotation(pin.liveText.text == nil && pin.img.raw.w == image.raw.h, "rotated dimensions")
    try await waitForText("rotation cancel and rescan") { await requests.starts.count == 2 }
    let elapsed = (await requests.starts[1] - rotated) * 1000
    try requireAnnotation(await requests.cancelled == 1 && elapsed >= 300, "rotation cancellation / debounce \(elapsed)")
    print("PASS 90° cancelled in-flight XPC, rescan after \(Int(elapsed))ms")
    pin.applyTransform(.counterclockwise)
    pin.applyTransform(.vertical)
    pin.applyTransform(.vertical)
    try await waitForText("coalesced flips") { pin.liveText.text != nil }
    try requireAnnotation(await requests.starts.count == 3, "one rescan for burst")
    pin.contentView.selectAll(nil)
    try requireAnnotation(pin.liveText.copySelection() == liveSample, "rescan correct orientation")
    let second = manager.addCapturePin(img: image, colorSpace: space, originScale: 2, frame: frame)!
    try performPinMenu(second, "G_PIN_LIVE_TEXT")
    try requireAnnotation(!pin.liveText.hasSelection && pin.contentView.textHighlight == nil, "clear other pin")
    try await Task.sleep(for: .milliseconds(100))
    try requireAnnotation(await requests.starts.count == 3, "cancel pending scan")
    try performPinMenu(pin, "G_PIN_LIVE_TEXT")
    try await waitForText("resume other pin") { second.liveText.text != nil }
    try requireAnnotation(await requests.starts.count == 4, "only missing pin rescanned")
    weak var previous: PinTextHandoff?
    previous = second.liveText.text
    second.closePin()
    try requireAnnotation(previous == nil, "PinText leaked on close")
    try performPinMenu(pin, "PM_OCR")
    try await waitForText("PM_OCR in flight") { await requests.client.hasPendingRequest }
    pin.closePin()
    try await waitForText("close cancellation") { !(await requests.client.hasPendingRequest) }
    let (grid, tsv) = try ocrTable(space: space)
    OcrConfig.shared.pinLiveText = false
    defer { OcrConfig.shared.pinLiveText = true }
    let tablePin = manager.addCapturePin(img: grid, colorSpace: space, originScale: 2, frame: frame)!
    try performPinMenu(tablePin, "PM_OCR")
    try await waitForText("table PM_OCR") { tablePin.hudText == L10n.tr("OCR_COPIED") }
    try requireAnnotation(board.string(forType: .string) == tsv, "table TSV")
    print("PASS PM_OCR copied exact 4x3 TSV with pin_live_text disabled")
    print("PASS coalesced flips, two-pin switch cleared selection and scanned only missing text, close released PinText and cancelled PM_OCR")
}

// Packed modules (MSB first) from tools/checks/shared/check_qr_gen.c, QR byte mode M, mask 0.
private let codeSamples: [(payload: String, width: Int, modules: String)] = [
    ("example.com", 21,
     "/nP8FNBumrt0FduorsEFB/qv4A8AqhCQjB9bii77wAh8mYBa7/lX8EshurEF0p2uq3sEgi/vDYA="),
    ("https://example.org/path?q=1", 29,
     "/jyT/BZf0G6bqrt0rmXbrCcuwRYpB/qqr+AO2gCqc2CXbVlSdJ0Q72iS2S8iDeWUGvMl/k6XeAXdqtZDblgImXNo7wOmo/LDqKGO+ABO9F/5jutwR90ausMvldN4ZS6hlHMEijQv60mZgA=="),
    ("plain text\nsecond line", 25,
     "/nu/wWqQbpiLt0Fl263y7BO5B/qq/gC5AKpNiSQkUvqSm+yh2yPzWxIHhj77kH6YqMK+TPiAbsV/jmpwTdG7qS+d04Di6xdrBCOi/qndgA=="),
    ("WIFI:S:Mica;T:WPA;P:test;;", 25,
     "/m2/wUjQboArt07l26uC7BKpB/qq/gCKAKpWCRyl8JfbjnWjlwN7xiPLvzpfAv6TCBm/1f2AYkc/mGpwRPE7rU/l0zqi679zBPz6/oXFgA=="),
    ("javascript:alert(1)", 25,
     "/mm/wVqQbogrt00F26767BCpB/qq/gC/AKpiCUSQUGDPOma6Cg38gwvs5S7saH64X/OnkvwAecb/kWtwThEbro+N0Oji6uxzBN+y/tPtgA=="),
    ("file:///etc/passwd", 25,
     "/jM/wWfQbpLLt0e126ny7BIdB/qq/gDAAKpQCQ72UeHinuECyAzuJgHslw4oEN74YlumaP2Absf/hupwSdG7rS+N0prS6hIzBOFa/onRgA=="),
    ("https://user@evil.com", 25,
     "/le/wWGQbpqLt0dF26oy7BCNB/qq/gBOAKo9iSjcUHWtLvMh1CCqx1sBxybYYc6YXxKmcvwASMb/gWtwRhGLro/d0+jy6+sjBN6a/pORgA=="),
    ("data:text/plain,abc", 25,
     "/nM/wUTQboKrt09l260y7BHJB/qq/gCfAKoziQhQOESTMuEFFAB9nwuK5S5JaL6bXrqqk/2Aacf/mWpwQhEbqo/N0+BC6+prBN9C/tO5gA=="),
    ("tel:123", 21,
     "/lP8FpBuirt0ldusrsEFB/qv4AMAqjCX6BjJkj8AxSh+qYBKV/na8EO5utbd0xeusiMEhK/urYA="),
    ("https://example.com/\u{202e}abc", 25,
     "/lc/wUHQboJrt0ll26vy7BB5B/qq/gBdAKpfiVDcEFiFBv8peCrzzlhApyZvms6CQxKzy/wAZsb/gutwQBG7rO/F0Ujy65IjBCla/u3xgA=="),
    ("https://example.com/a\tb", 25,
     "/k8/wWXQbpRrt0Rl269y7BA5B/qq/gC9AKoPiRi0EE+3BuSv+CYwzlmN5yYPas6SHxKO8/wAWMb/kOtwTtGbrs/d0Ojy6nojBJla/tvxgA=="),
    ("example.org", 156,
     "0hZDyUsPdU8yhZCZ0epPTQvJjrA="),
    ("6901234567892", 95,
     "otOzNvUap1CJI6bK"),
]

private func codePage(_ samples: [Int], inverted: Bool = false) -> OwnedImg {
    let image = OwnedImg(width: 900, height: 600)!
    let dark: UInt32 = inverted ? 0xffffffff : 0xff000000
    image.raw.px.update(repeating: dark ^ 0xffffff, count: 900 * 600)
    for (column, index) in samples.enumerated() {
        let sample = codeSamples[index]
        let bits = Data(base64Encoded: sample.modules)!
        let bar = sample.width > 57
        let scale = bar ? 2 : 7
        let height = bar ? 100 : scale * sample.width
        let left = 245 + column * 360 - scale * sample.width / 2
        for y in 0..<height {
            let offset = (290 - height / 2 + y) * 900 + left
            for x in 0..<(scale * sample.width) {
                let bit = (bar ? 0 : y / scale) * sample.width + x / scale
                if bits[bit / 8] & (128 >> (bit % 8)) != 0 { image.raw.px[offset + x] = dark }
            }
        }
    }
    return image
}

@MainActor private func checkCodes(space: CGColorSpace, board: NSPasteboard) async throws {
    let manager = PinManager { LiveTextSession() }
    manager.pasteboard = board
    manager.scanQr = QrScanner.scan
    defer { manager.closeAll() }
    let frame = CGRect(x: 140, y: 140, width: 450, height: 300)
    for (index, sample) in codeSamples.enumerated() {
        let image = codePage([index])
        let items = await QrScanner.scan(image)
        try requireAnnotation(items.count == 1 && items.first?.payload == sample.payload, "sample \(index) decode")
        let item = items[0]
        let links = [0: "https://example.com", 1: sample.payload, 11: "https://example.org"]
        try requireAnnotation(item.openURL?.absoluteString == links[index] && item.isBarcode == (index >= 11),
                              "sample \(index) link or type")
        if index == 3 { try requireAnnotation(item.kind == QR_KIND_WIFI && item.preview == "Wi-Fi: Mica", "Wi-Fi preview") }
        if [0, 2, 11, 12].contains(index) {
            let pin = manager.addCapturePin(img: image, colorSpace: space, originScale: 2, frame: frame)!
            try await waitForText("single pin") { pin.codes.count == 1 }
            let menu = pin.buildContextMenu()
            let key = item.isBarcode ? "PM_BAR_COPY" : "PM_QR_COPY"
            let open = item.isBarcode ? "PM_BAR_OPEN" : "PM_QR_OPEN"
            try requireAnnotation(menu.indexOfItem(withTitle: L10n.tr(key)) == menu.indexOfItem(withTarget: pin, andAction: #selector(pin.beginEditing)) + 1 &&
                                  (menu.indexOfItem(withTitle: L10n.tr(open)) >= 0) == (links[index] != nil), "single menu")
            try performPinMenu(pin, key)
            try requireAnnotation(board.string(forType: .string) == sample.payload && pin.hudText == L10n.tr(item.copiedKey),
                                  "single code copy / HUD")
            pin.closePin()
        }
    }
    print("PASS QR https, example.com → https://example.com, plain text + LF, Wi-Fi SSID, Code 128, EAN-13, single pin copy/open/HUD")
    print("PASS blocked javascript:alert(1), file:///etc/passwd, https://user@evil.com, data:, tel:, Bidi and tab")
    let inverse = await QrScanner.scan(codePage([0], inverted: true))
    try requireAnnotation(inverse.first?.payload == "example.com", "inverse QR")
    let pair = codePage([0, 1])
    let pin = manager.addCapturePin(img: pair, colorSpace: space, originScale: 2, frame: frame)!
    try await waitForText("QR pair") { pin.codes.count == 2 }
    let menu = pin.buildContextMenu().item(withTitle: L10n.format("PM_QR_MENU", 2))?.submenu
    try requireAnnotation(menu?.items.filter { !$0.isSeparatorItem }.count == 4, "QR-only submenu")
    pin.closePin()
    let scanner = QrScanner()
    var snap = QrGraySnap()
    try requireAnnotation(qr_gray_snap_bgra(pair.raw.px, 900, 900, 600, &snap), "cancel snapshot")
    scanner.cancel()
    try requireAnnotation(await scanner.decode(snap).isEmpty, "atomic cancellation")
    print("PASS inverted QR, QR-only submenu, cancelled nonempty gray snapshot")
}

@MainActor private func checkCodeOverlay(_ panel: OverlayPanel, area: CGRect, board: NSPasteboard,
                                         desktop: Bool) async throws {
    let overlay = panel.canvas.session!
    let manager = PinManager { LiveTextSession() }
    defer { manager.closeAll() }
    manager.pasteboard = board
    var scans = [TimeInterval]()
    let scan: QrScan = { image in
        scans.append(ProcessInfo.processInfo.systemUptime)
        return await QrScanner.scan(image)
    }
    overlay.scanQr = scan
    manager.scanQr = scan
    overlay.onPin = { image, space, scale, frame, text, codes in
        manager.addCapturePin(img: image, colorSpace: space, originScale: scale, frame: frame, text: text, codes: codes)
    }
    let driver = try selectLiveArea(panel, area: area, requests: LiveTextRequests(), board: board)
    let start = ProcessInfo.processInfo.systemUptime
    func capsule() -> QrCapsuleView? { panel.canvas.subviews.compactMap { $0 as? QrCapsuleView }.first }
    try await waitForText("mixed QR capsule") { capsule() != nil }
    let view = capsule()!
    let delay = (scans[0] - start) * 1000
    try requireAnnotation(delay >= 149 && !view.isHidden && !area.intersects(view.frame) &&
        !panel.canvas.labelFrame.intersects(view.frame) && !driver.editor.controlsFrame.intersects(view.frame) &&
        panel.canvas.bounds.contains(view.frame) && view.frame.minY >= (panel.screen?.safeAreaInsets.top ?? 0) &&
        view.badge.title == "1/2", "capsule placement \(view.frame) debounce \(delay)")
    for _ in 0..<2 {
        let qr = view.preview.stringValue == "example.com"
        try requireAnnotation(view.openButton.isHidden != qr, "safe URL only")
        try press(view.copyButton)
        try requireAnnotation(board.string(forType: .string) == (qr ? "example.com" : "6901234567892") &&
            view.preview.stringValue == L10n.tr(qr ? "QR_COPIED" : "PIN_COPIED") &&
            view.preview.textColor == .systemGreen && panel.isVisible, "copy in place")
        try press(view.badge)
    }
    try press(view.copyButton)
    try await Task.sleep(for: .milliseconds(930))
    try requireAnnotation(view.preview.textColor == .labelColor, "flash reset")
    let label = desktop ? panel.screen!.localizedName : "synthetic"
    print("\(label) \(driver.editor.scale)x selection=\(area) capsule=\(view.frame) label=\(panel.canvas.labelFrame) toolbar=\(driver.editor.controlsFrame) debounce=\(Int(delay))ms")
    driver.editor.selectTool(T_RECT)
    try requireAnnotation(capsule() == nil, "property bar")
    driver.editor.selectTool(T_NONE)
    try requireAnnotation(capsule() === view, "restored capsule")
    try press(view.closeButton)
    driver.editor.selectTool(T_RECT)
    driver.editor.selectTool(T_NONE)
    try requireAnnotation(capsule() == nil, "dismiss current area")
    try driver.key(kVK_RightArrow)
    try await waitForText("new selection scan") { capsule() != nil }
    let prior = scans.count
    try press(driver.editor.toolbar.main.buttons.first { $0.tag == AnnotationToolbarView.pinTag }!)
    guard let pin = manager.pins.first else { throw AnnotationFailure(check: "QR handoff") }
    try requireAnnotation(pin.codes.count == 2 && !panel.isVisible && prior == 2, "pin seed")
    let menu = pin.buildContextMenu()
    let title = L10n.format("PM_CODE_MENU", 2)
    guard let sub = menu.item(withTitle: title)?.submenu else { throw AnnotationFailure(check: "mixed code menu") }
    for code in pin.codes {
        let index = sub.items.firstIndex { $0.title.contains(code.preview) }!
        sub.performActionForItem(at: index)
        try requireAnnotation(board.string(forType: .string) == code.payload && pin.hudText == L10n.tr(code.copiedKey),
                              "mixed copy")
    }
    pin.applyTransform(.clockwise)
    try await Task.sleep(for: .milliseconds(100))
    try requireAnnotation(scans.count == prior && pin.codes.count == 2, "no rescan on transfer or rotation")
    pin.applyTransform(.horizontal)
    try await waitForText("horizontal mirror") { scans.count == prior + 1 && !pin.codes.isEmpty }
    pin.applyTransform(.vertical)
    try await waitForText("vertical mirror") { scans.count == prior + 2 && pin.codes.count == 2 }
    print("PASS \(label) cycle/copy/flash/hide/reset, \(title) \(sub.items.map(\.title)), transfer + 90° scans=0, mirrors=2")
    pin.applyTransform(.horizontal)
    pin.closePin()
    try await Task.sleep(for: .milliseconds(100))
    try requireAnnotation(pin.codes.isEmpty, "closed pin received code")
}

@MainActor private func showSelection(_ image: OwnedImg, coordinator: CaptureCoordinator,
                                      mode: OverlayMode = .selection, action: AnnotationAction? = nil,
                                      scale: CGFloat) throws -> OverlayPanel {
    let screens = NSScreen.screens
    let geometry = DisplayGeometry(screens: screens)
    let frame = CGRect(x: 80, y: 80, width: CGFloat(image.raw.w) / scale, height: CGFloat(image.raw.h) / scale)
    let cg = MicaSurface.makeCGImage(from: image, colorSpace: CGColorSpace(name: CGColorSpace.sRGB)!)!
    let snapshot = DisplaySnapshot(displayID: screens[0].displayID, appKitFrame: geometry.toAppKit(frame),
                                   quartzFrame: frame, safeTopInset: 32, scale: scale, colorSpace: .sRGB, cgImage: cg)
    coordinator.session.begin(geometry: geometry, desktop: frame, mode: mode, action: action)
    coordinator.session.present(snapshot)
    guard let panel = NSApp.windows.compactMap({ $0 as? OverlayPanel }).first(where: { $0.canvas.session === coordinator.session })
    else { throw AnnotationFailure(check: "test overlay") }
    return panel
}

@MainActor private func checkPinPrivacyCancellation(_ pin: PinWindowController, manager: PinManager) async throws {
    let controller = pin.editorController!
    let editor = controller.editor as! AnnotationSession
    func start() async throws -> Task<Void, Never> {
        editor.onAction?(.privacy)
        guard let task = controller.privacyTask else { throw AnnotationFailure(check: "start pin privacy") }
        try await waitForText("pin privacy XPC") { await OcrXpcClient.shared.hasPendingRequest }
        return task
    }

    editor.selectTool(T_PEN)
    let drawing = try await start()
    pinMouse(pin, .leftMouseDown, 60, 70)
    editor.onAction?(.privacy)
    await drawing.value
    try requireAnnotation(drawing.isCancelled && controller.privacyTask == nil && editor.isDrawing &&
                          editor.toolbar.tool == T_PEN && !editor.hasMarks, "privacy during stroke")
    controller.requestExit()
    editor.selectTool(T_TEXT)
    let typing = try await start()
    pinMouse(pin, .leftMouseDown, 80, 80)
    pinMouse(pin, .leftMouseUp, 80, 80)
    guard let text = editor.textEditor else { throw AnnotationFailure(check: "pin privacy text") }
    text.setMarkedText("nihao", selectedRange: NSRange(location: 5, length: 0),
                       replacementRange: NSRange(location: NSNotFound, length: 0))
    editor.onAction?(.privacy)
    await typing.value
    try requireAnnotation(typing.isCancelled && controller.privacyTask == nil && text.hasMarkedText() &&
                          editor.toolbar.tool == T_TEXT && !editor.hasMarks, "privacy during composition")
    text.insertText("你好", replacementRange: text.markedRange())
    let saving = try await start()
    try requireAnnotation(!editor.isEditingText && editor.history.annotations.first?.text == "你好",
                          "privacy commits unmarked text")
    let save = manager.onSave, discard = manager.onConfirmDiscard
    defer {
        manager.onSave = save
        manager.onConfirmDiscard = discard
    }
    var blocked = 0
    func rejectPrivacy() -> Bool {
        editor.onAction?(.privacy)
        if controller.privacyTask == nil { blocked += 1 }
        return false
    }
    manager.onSave = { _, _ in rejectPrivacy() }
    controller.saveAndWriteBack()
    await saving.value
    try requireAnnotation(saving.isCancelled && blocked == 1 && editor.history.annotations.count == 1,
                          "privacy during save")
    AppConfig.shared.defaults.set(true, forKey: "exit_ask")
    manager.onConfirmDiscard = rejectPrivacy
    let exiting = try await start()
    controller.requestExit()
    await exiting.value
    try requireAnnotation(exiting.isCancelled && blocked == 2 && editor.history.annotations.count == 1 &&
                          pin.isEditing, "privacy during discard")
    editor.undo()
    try requireAnnotation(!editor.hasMarks, "stale privacy history")
    print("PASS pin privacy in-flight cancellation and re-entry blocked during drawing, IME, save and discard")
}

@MainActor private func checkPrivacy(_ coordinator: CaptureCoordinator, space: CGColorSpace,
                                    board: NSPasteboard) async throws {
    OcrConfig.shared.qrDetect = false
    AnnotationConfig.shared.clipSelection = false
    let chat = try ocrImage(width: 1800, height: 1240, space: space, lines: [
        ("小明", 254, 160), ("手机号 13812345678", 254, 222), ("IP 192.168.1.22", 254, 362),
        ("IP 2001:db8::1234", 254, 502), ("wxid_micatest", 254, 642),
        ("验证码 867321", 254, 782), ("https://example.com/123456789", 254, 922),
        ("Hello", 1430, 1042)
    ])
    for (x, y) in [(120, 120), (1560, 970)] {
        for row in y..<(y + 110) {
            for col in x..<(x + 110) {
                chat.raw.px[row * 1800 + col] = row < y + 54 ? 0xff1269ad : 0xffd89b45
            }
        }
    }
    let panel = try showSelection(chat, coordinator: coordinator, action: .privacy, scale: 2)
    let overlay = coordinator.session
    defer { overlay.teardown() }
    guard case .privacy? = overlay.pendingSelectionAction else { throw AnnotationFailure(check: "queued privacy") }
    var messages = [String]()
    overlay.showToast = { key, frame in
        messages.append(key)
        OcrToastPanel.show(key, near: frame)
    }
    let driver = try selectLiveArea(panel, area: CGRect(x: 20, y: 20, width: 840, height: 560),
                                    requests: LiveTextRequests(), board: board)
    let editor = driver.editor
    try requireAnnotation(overlay.pendingSelectionAction == nil, "privacy consumed on selection")
    try await waitForText("privacy XPC") { await OcrXpcClient.shared.hasPendingRequest }
    driver.drag(CGPoint(x: 390, y: 300), CGPoint(x: 402, y: 308), .option)
    try await waitForText("privacy resubmission") { !messages.isEmpty }
    let area = editor.selectionRect
    try requireAnnotation(area.left == 24 && area.top == 16 && messages == ["PRIVACY_REVIEW"], "serial \(messages)")
    let base = editor.liveTextSource!.0
    let (recognized, text) = try await OcrXpcClient.shared.recognize(base, space: space)
    print("Synthetic chat Vision \(text.plain.debugDescription) centers=\(recognized.raw.centers.n) units=\(recognized.raw.chars.n)")
    try requireAnnotation(recognized.raw.centers.n == recognized.raw.chars.n, "privacy centers")
    let keywords = try await PrivacyRedactor.detect(base, space: space)
    OcrConfig.shared.privacyWholeLine = true
    let lines = try await PrivacyRedactor.detect(base, space: space)
    for (mode, masks) in [("keywords", keywords), ("whole line", lines)] {
        print("\(mode) \(masks.count) rectangles", masks.map { $0.rect })
        func hit(_ x: Int32, _ y: Int32) -> Bool {
            masks.contains { $0.rect.contains(POINT(x: x - 64, y: y - 56)) }
        }
        try requireAnnotation(hit(165, 171) && hit(1610, 1010) && hit(280, 142), "avatars and nickname")
        for (x, y) in [(492, 207), (417, 346), (465, 486), (400, 626), (456, 766)] {
            try requireAnnotation(hit(Int32(x), Int32(y)), "sensitive text at \(x),\(y)")
        }
        try requireAnnotation(!hit(737, 906), "ordinary URL exemption")
    }
    try requireAnnotation(keywords.map { $0.rect.left } != lines.map { $0.rect.left }, "keyword and line widths")
    let marks = editor.history.annotations
    try requireAnnotation(marks.count == keywords.count && marks.count > 1, "separate masks")
    for (mark, mask) in zip(marks, keywords) {
        var actual = AnnotationRenderer.box(mark.raw)
        var expected = RECT(left: mask.rect.left + 24, top: mask.rect.top + 16,
                            right: mask.rect.right + 24, bottom: mask.rect.bottom + 16)
        try requireAnnotation(rect_eq(&actual, &expected) && mark.raw.tool == T_MOSAIC && mark.raw.fill == 0 &&
                              mark.raw.size == privacy_block(mask.rect), "moved mask")
    }
    try driver.key(kVK_ANSI_Z, .command)
    try requireAnnotation(!editor.hasMarks, "undo privacy batch")
    try driver.key(kVK_ANSI_Z, [.shift, .command])
    try requireAnnotation(editor.history.annotations.count == marks.count, "redo privacy batch")
    let target = keywords.firstIndex { $0.rect.contains(POINT(x: 428, y: 151)) }!
    let box = AnnotationRenderer.box(marks[target].raw)
    let center = CGPoint(x: CGFloat(box.left + box.right) / 4, y: CGFloat(box.top + box.bottom) / 4)
    driver.drag(center, center)
    try requireAnnotation(editor.selected === marks[target], "pick one mosaic")
    try driver.key(kVK_Delete)
    let expected = base.copy()!
    DrawQueue.sync {
        expected.withSurf { surface in
            for (index, mask) in keywords.enumerated() where index != target {
                var source = surface
                d_mosaic(&surface, &source, mask.rect, mask.block)
            }
        }
    }
    let output = MicaSurface.copyToOwnedImg(editor.exportImage()!)!.img
    let bytes = Int(base.raw.w * base.raw.h) * 4
    try requireAnnotation(editor.history.annotations.count == marks.count - 1 && output.raw.w == base.raw.w &&
                          output.raw.h == base.raw.h && memcmp(output.raw.px, expected.raw.px, bytes) == 0 &&
                          memcmp(output.raw.px, base.raw.px, bytes) != 0, "export after single delete")
    print("PASS real XPC, avatars, nickname, phone, IPv4, IPv6, wxid_, verification, URL exempt, both modes")
    print("PASS menu mode, in-flight move +24,+16px, serial, Cmd Z / Shift Cmd Z, deleted phone mask, export \(bytes) bytes identical")
    try driver.key(kVK_ANSI_Z, .command)
    try driver.key(kVK_ANSI_Z, .command)
    try requireAnnotation(!editor.hasMarks, "individual undo then batch undo")
    try driver.key(kVK_ANSI_O, [.shift, .command])
    try await waitForText("privacy keyboard") { messages.count == 2 }
    try requireAnnotation(editor.history.annotations.count == lines.count, "whole line shortcut")
    overlay.teardown()
    let delegate = AppDelegate()
    defer { withExtendedLifetime(delegate) {} }
    delegate.menuNeedsUpdate(delegate.statusMenu)
    try requireAnnotation(delegate.statusMenu.item(withTitle: L10n.tr("PRIVACY_CAPTURE"))?.action != nil, "privacy menu")
    let manager = delegate.ensurePinManager()
    defer { manager.closeAll(preservingEdits: false) }
    let pin = manager.addCapturePin(img: base, colorSpace: space, originScale: 2,
                                    frame: CGRect(x: 70, y: 70, width: 840, height: 560))!
    pin.beginEditing()
    try await checkPinPrivacyCancellation(pin, manager: manager)
    let controller = pin.editorController!
    let picture = controller.editor as! AnnotationSession
    let button = picture.toolbar.main.buttons.first { $0.tag == AnnotationToolbarView.privacyTag }!
    try requireAnnotation(button.toolTip?.hasSuffix("⇧⌘O") == true, "privacy tooltip")
    try press(button)
    try await waitForText("picture privacy masks") { picture.history.annotations.count == lines.count }
    OcrConfig.shared.qrDetect = true
    var scans = 0
    manager.scanQr = { image in
        scans += 1
        return await QrScanner.scan(image)
    }
    controller.commitAndWriteBack()
    try await waitForText("picture writeback scan") { scans == 1 }
    try requireAnnotation(!pin.isEditing && pin.img !== base, "privacy pin writeback")
    print("PASS ⇧⌘O, picture toolbar -10, whole line, writeback rescanned")
}

@MainActor func checkS4C(suite: String, desktop: Bool) async throws {
    let defaults = AppConfig.shared.defaults
    let saved = defaults.persistentDomain(forName: suite)
    defaults.removePersistentDomain(forName: suite)
    defer {
        defaults.removePersistentDomain(forName: suite)
        if let saved { defaults.setPersistentDomain(saved, forName: suite) }
        OcrToastPanel.dismiss()
    }
    try checkServiceAbsent()
    let coordinator = CaptureCoordinator()
    try requireAnnotation(defaults.object(forKey: "qr_detect") == nil && OcrConfig.shared.qrDetect &&
                          !OcrConfig.shared.privacyWholeLine, "lazy defaults")
    OcrConfig.shared.pinLiveText = false
    OcrConfig.shared.captureLiveText = false
    let board = NSPasteboard.withUniqueName()
    defer { board.releaseGlobally() }
    let space = CGColorSpace(name: CGColorSpace.sRGB)!
    if !desktop {
        try await checkCodes(space: space, board: board)
        let panel = try showSelection(codePage([0, 12]), coordinator: coordinator, scale: 1)
        try await checkCodeOverlay(panel, area: CGRect(x: 40, y: 90, width: 760, height: 390), board: board, desktop: false)
    }
    if desktop {
        let screens = NSScreen.screens
        let geometry = DisplayGeometry(screens: screens)
        let pages = ScreenCapturer.windowCandidates().filter { $0.title.contains("Mica S4C") }
        for screen in screens {
            let bounds = geometry.toQuartz(screen.frame)
            guard let page = pages.first(where: { bounds.contains($0.quartzBounds) })?.quartzBounds
            else { throw AnnotationFailure(check: "open Mica S4C on \(screen.localizedName)") }
            coordinator.startCapture()
            try await waitForText("desktop freeze") {
                NSApp.windows.compactMap { $0 as? OverlayPanel }.filter(\.isVisible).count == screens.count
            }
            let window = NSApp.windows.compactMap { $0 as? OverlayPanel }.first { $0.isVisible && $0.screen == screen }!
            let rect = CGRect(x: page.minX - bounds.minX + 40, y: page.maxY - bounds.minY - 510, width: 760, height: 390)
            try await checkCodeOverlay(window, area: rect, board: board, desktop: true)
        }
    }
    try checkServiceAbsent()
    print("PASS QR only, pgrep -x MicaOCRService empty")
    if !desktop { try await checkPrivacy(coordinator, space: space, board: board) }
    if let index = args.firstIndex(of: "--privacy-samples") {
        OcrConfig.shared.privacyWholeLine = false
        for (number, path) in args.dropFirst(index + 1).enumerated() {
            let file = URL(fileURLWithPath: path)
            guard let source = CGImageSourceCreateWithURL(file as CFURL, nil),
                  let cg = CGImageSourceCreateImageAtIndex(source, 0, nil),
                  let image = MicaSurface.copyToOwnedImg(cg) else { throw AnnotationFailure(check: "sample \(number)") }
            let masks = try await PrivacyRedactor.detect(image.img, space: image.colorSpace)
            print("Sample \(number + 1) \(cg.width)x\(cg.height) masks=\(masks.count)", masks.map { $0.rect })
        }
    }
    try await Task.sleep(for: .seconds(6))
    try checkServiceAbsent()
    print("PASS idle 6s, pgrep -x MicaOCRService empty")
}
