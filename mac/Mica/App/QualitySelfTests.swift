import AppKit
import AVFoundation
import Carbon
import MicaCore
import MicaOCRProtocol

@MainActor private func qualityKey(_ window: NSWindow, _ code: Int, _ flags: NSEvent.ModifierFlags = []) -> NSEvent {
    NSEvent.keyEvent(with: .keyDown, location: .zero, modifierFlags: flags, timestamp: ProcessInfo.processInfo.systemUptime,
                     windowNumber: window.windowNumber, context: nil, characters: "", charactersIgnoringModifiers: "",
                     isARepeat: false, keyCode: UInt16(code))!
}

@MainActor private func checkSettingsAccess() throws {
    let settings = SettingsWindowController()
    let window = settings.window!
    defer { settings.close() }
    settings.select(.general)
    let tabs = settings.tabButtons
    try requireAnnotation(tabs.count == 8 && settings.tabStack.accessibilityRole() == .tabGroup &&
                          window.autorecalculatesKeyViewLoop, "settings tabs")
    var total = 0
    for (index, tab) in SettingsWindowController.Tab.allCases.enumerated() {
        try requireAnnotation(window.title == tab.label && tabs[index].isAccessibilitySelected() &&
                              tabs.filter { $0.isAccessibilitySelected() }.count == 1, "selected tab \(tab)")
        let page = window.contentView as! SettingsPage
        let controls = page.focusControls.filter { !$0.isHiddenOrHasHiddenAncestor && ($0 as? NSControl)?.isEnabled != false }
        let expected = tabs + controls
        var visited = Set<ObjectIdentifier>()
        var item: NSView? = tabs[0]
        while let current = item, visited.insert(ObjectIdentifier(current)).inserted {
            item = current.nextKeyView
        }
        for view in expected {
            let name = view.accessibilityLabel() ?? view.accessibilityTitle() ?? ""
            let context = "\(tab) \(type(of: view)) \(name)"
            try requireAnnotation(visited.contains(ObjectIdentifier(view)), "missing from key loop \(context)")
            try requireAnnotation(view.canBecomeKeyView, "cannot focus \(context)")
            try requireAnnotation(!name.isEmpty || view.accessibilityTitleUIElement() != nil, "AX title \(context)")
            if let button = view as? NSPopUpButton {
                try requireAnnotation(button.accessibilityTitleUIElement() != nil || button.accessibilityLabel() != nil,
                                      "popup association \(context)")
            }
            if view is SettingsButton || view is NSPopUpButton || view is SwatchView {
                try requireAnnotation(!view.focusRingMaskBounds.isEmpty, "focus mask \(context)")
            }
            total += 1
        }
        try requireAnnotation(tabs[index].accessibilityRole() == .radioButton &&
                              (controls.last as? NSButton)?.title == L10n.tr("DEFAULTS"), "tab and reset \(tab)")
        if let general = page as? GeneralSettingsView {
            try requireAnnotation(general.hint.preferredMaxLayoutWidth == page.rowWidth, "L11 hint")
        }
        if let capture = page as? CaptureSettingsView {
            try requireAnnotation(controls.contains(capture.path) && capture.path.frame.width == page.rowWidth && !capture.path.isEditable, "L11 path")
        }
        if let beautify = page as? BeautifySettingsView {
            let grid = beautify.swatchGrid
            let items = grid.accessibilityChildren() as! [SwatchView.Item]
            try requireAnnotation(items.count == 10 && items[0].accessibilityPerformPress() &&
                                  grid.selectedPreset == 0, "AX swatches")
            grid.keyDown(with: qualityKey(window, kVK_RightArrow))
            grid.keyDown(with: qualityKey(window, kVK_Return))
            try requireAnnotation(items[1].isAccessibilitySelected() && !items[1].accessibilityFrame().isEmpty, "grid keys")
        }
        try requireAnnotation(window.performKeyEquivalent(with: qualityKey(window, kVK_Tab, .control)), "Ctrl Tab")
    }
    try requireAnnotation(window.performKeyEquivalent(with: qualityKey(window, kVK_Tab, [.control, .shift])) &&
                          window.title == SettingsWindowController.Tab.hotkeys.label, "Ctrl Shift Tab")
    let editor = AnnotationSettingsView.PaletteEditorView(common: [0, 1], marker: [2], onCommit: { _, _ in })
    let items = editor.canvas.accessibilityChildren() as! [SwatchView.Item]
    try requireAnnotation(items.count == 7 && items[0].isAccessibilitySelected() &&
                          items[3].accessibilityPerformPress() && editor.drafts[0] == [0], "AX palette remove")
    editor.canvas.keyDown(with: qualityKey(window, kVK_DownArrow))
    try requireAnnotation(editor.selectedGroup == 1 && items[4].isAccessibilitySelected(), "palette arrows")
    let shortcuts = HotkeysSettingsView.builtInShortcuts()
    try requireAnnotation(shortcuts.filter { $0.keys.isEmpty }.map(\.description) == ["SC_G_CAPTURE", "SC_G_PIN"].map(L10n.tr) &&
                          shortcuts.contains { $0.keys == "⌘L" && $0.description == L10n.tr("SC_LONG") }, "L12 groups")
    let guide = PermissionGuideWindowController {}
    try requireAnnotation(guide.window!.initialFirstResponder is NSButton && guide.window!.autorecalculatesKeyViewLoop, "guide")
    let dialogs = OverlayDialogs()
    let form = dialogs.precisionAlert(values: [0, 0, 40, 30])
    let fields = form.accessoryView!.subviews.compactMap { $0 as? NSTextField }.filter(\.isEditable)
    let menu = form.accessoryView!.subviews.last as! NSPopUpButton
    try requireAnnotation(menu.target === dialogs && fields.count == 4 && zip(fields, fields.dropFirst()).allSatisfy { $0.nextKeyView === $1 } &&
                          fields.last?.nextKeyView === menu && menu.accessibilityLabel() == L10n.tr("SZ_PRESET"), "XYWH focus")
    print("PASS keyboard + AX tabs=\(tabs.count) controls=\(total) palette, guide, XYWH, L11–12")
}

@MainActor private func checkCaptureFailures() async throws {
    let alert = RecordSessionController.microphoneAlert()
    try requireAnnotation(alert.window.collectionBehavior.contains([.moveToActiveSpace, .fullScreenAuxiliary]) &&
                          alert.buttons.count == 2, "L01 microphone alert")
    let mixer = RecordAudioMixer(input: AVAssetWriterInput(mediaType: .audio, outputSettings: nil))
    let samples = try recordPCM(rate: 48_000, channels: 2, frames: 128, level: 100)
    mixer.begin(at: .zero, realtime: false)
    func ingest() -> Int {
        mixer.queue.sync {
            mixer.ingest(samples, microphone: true, at: .zero)
            return mixer.buffered.1
        }
    }
    let before = ingest()
    do {
        try await RecordCaptureEngine.startCapture(mixer: mixer) { throw CocoaError(.fileReadUnknown) }
        throw AnnotationFailure(check: "L02 start error swallowed")
    } catch CocoaError.fileReadUnknown {
        try requireAnnotation(before > 0 && ingest() == before, "L02 audio still accepted")
    }
    let spec = [kCVPixelBufferWidthKey: 8, kCVPixelBufferHeightKey: 108,
                kCVPixelBufferPixelFormatTypeKey: Int(kCVPixelFormatType_32BGRA)] as CFDictionary
    var pool: CVPixelBufferPool?
    try requireAnnotation(CVPixelBufferPoolCreate(nil, nil, spec, &pool) == 0, "short stride pool")
    do {
        _ = try RecordClickRipple().copy(try recordFrame(), pool: pool!, at: .zero)
        throw AnnotationFailure(check: "L03 short stride")
    } catch CocoaError.fileWriteUnknown {}
    let mask = ScrollQueue.shared.sync { ScrollAutoDriver.Input.current([]).buttons }
    try requireAnnotation(mask & ~7 == 0, "L07 button mask")
    print("PASS L01–03 microphone alert, failed start rejects PCM, short stride rejected, L07 button mask=\(mask)")
}

@MainActor private func checkRecognitionCleanup(_ image: OwnedImg, _ space: CGColorSpace, _ board: NSPasteboard) async throws {
    let client = OcrXpcClient(idleTimeoutMs: 400)
    let start = await client.nextRequestID
    _ = try await client.ping()
    _ = try await client.ping()
    let next = await client.nextRequestID
    try requireAnnotation(next == start + 2, "L09 request IDs")
    let area = CGRect(x: 0, y: 0, width: 128, height: 64)
    let history = AnnotationHistory([], selection: area)!
    let marks = [OwnedAnno(), OwnedAnno()]
    history.addBatch(marks)
    history.undo()
    try requireAnnotation(history.annotations.isEmpty, "L09 batch undo")
    history.redo()
    try requireAnnotation(history.annotations.elementsEqual(marks, by: ===), "L09 batch redo")
    let session = AnnotationSession(baseImg: image, colorSpace: space, scale: 1, annotations: [], isPictureMode: false)!
    defer { session.teardown() }
    session.history.setSelection(area.insetBy(dx: 2, dy: 2), final: true)
    let overlay = OverlaySessionController()
    overlay.scanQr = QrScanner.scan
    overlay.syncCodes(session, width: 124, height: 60)
    try requireAnnotation(overlay.qrTask != nil && session.liveTextSource == nil, "L10 unavailable crop")
    await overlay.qrTask?.value
    try requireAnnotation(overlay.qrTask == nil, "L10 release failed QR task")
    session.selectTool(T_NUMBER)
    let labels = session.toolbar.properties!.buttons.compactMap { $0.accessibilityLabel() }
    for key in ["MAC_NUM_DOWN", "MAC_NUM_UP", "MAC_BOLD", "MAC_ITALIC", "MAC_UNDERLINE"] {
        try requireAnnotation(labels.contains(L10n.tr(key)), "annotation AX \(key)")
    }
    OcrConfig.shared.pinLiveText = false
    let manager = PinManager { LiveTextSession() }
    manager.pasteboard = board
    manager.makeEditor = { AnnotationSession(baseImg: $0, colorSpace: $1, scale: $2, annotations: [], isPictureMode: true) }
    let pin = PinWindowController(id: 1, img: image, colorSpace: space, originScale: 1, initialFrame: area, manager: manager)!
    defer { pin.closePin() }
    pin.beginEditing()
    let line = MicaOCRLine(corners: [.zero, CGPoint(x: 1, y: 0), CGPoint(x: 1, y: 1), CGPoint(x: 0, y: 1)],
                           score: 1, units: [65], centers: [32768])
    let out = try OwnedOcrOut(frame: MicaOCRLine.encode([line]), width: 128, height: 64)
    pin.liveText.text = OwnedPinText(out, pixelSize: area.size)
    let released = { [weak text = pin.liveText.text] in text == nil }
    try requireAnnotation(pin.isEditing && !released(), "pin edit text")
    pin.finishEditing()
    try requireAnnotation(released() && pin.contentView.accessibilityLabel()?.contains("100%") == true, "L10 release PinText")
    print("PASS L09 monotonic XPC IDs + batch undo/redo, L10 QR task and PinText released")
}

@MainActor private func checkScrollAccess(_ image: OwnedImg, _ space: CGColorSpace, _ board: NSPasteboard) throws {
    let area = CGRect(x: 0, y: 0, width: 128, height: 64)
    let display = DisplaySnapshot(displayID: NSScreen.screens[0].displayID, appKitFrame: area, quartzFrame: area,
                                  safeTopInset: 0, scale: 1, colorSpace: nil, cgImage: MicaSurface.makeCGImage(from: image, colorSpace: space)!)
    let target = WindowCandidate(windowID: 12, ownerPID: 1, ownerName: "Mica", title: "", quartzBounds: area)
    let original = ScrollCaptureRequest(selection: area, screens: [display], windows: [],
                                        geometry: DisplayGeometry(primaryHeight: area.height), hand: .zero)!
    let adjusted = ScrollCaptureRequest(adjusting: original, selection: area.insetBy(dx: 3, dy: 3), windows: [target])
    try requireAnnotation(original.window == nil && adjusted.window?.windowID == target.windowID, "L08 target")
    var frame = CGRect.zero
    let callbacks = ScrollSessionCallbacks(pasteboard: board, makeOcrPanel: { OcrPanelController() },
        onPin: { _, _, _, rect, _, _ in frame = rect }, onSave: { _, _ in false }, onAutoSave: { _, _ in },
        onConfirmExit: { false }, showToast: { _, _ in }, onEnd: {})
    let pasted = try callbacks.output(.pin, picture: MmapImageBuffer(width: 1, height: 32_000)!, request: adjusted)
    try requireAnnotation(pasted && frame.width >= 1 && frame.height >= 1, "L08 skinny pin")
    let scroll = ScrollSessionController(request: adjusted, callbacks: callbacks, windows: { _ in [target] })
    defer { scroll.close() }
    let bar = scroll.bar
    var steps = [Int]()
    bar.requestAccess = { steps.append(1) }
    bar.openSettings = { steps.append(2) }
    try press(bar.message)
    try requireAnnotation(steps.isEmpty, "L05 prompt before explicit action")
    for active in [true, false] {
        bar.update(ScrollUpdate(preview: nil, ready: true, locked: false, across: false, automatic: active,
                                lost: false, message: active ? "LONG_AUTO_ON" : "MAC_LONG_AX", width: 128, height: 64))
        let auto = bar.buttons[0]
        try requireAnnotation(auto.isAccessibilitySelected() == active &&
                              auto.accessibilityLabel() == L10n.tr(active ? "MAC_AUTO_PAUSE" : "LONG_AUTO_TIP"), "auto AX")
    }
    try press(bar.message)
    try requireAnnotation(steps == [1, 2], "L05 prompt then settings")
    let panels = [scroll.frame, bar, scroll.preview]
    scroll.showChrome()
    scroll.preview.orderFrontRegardless()
    try requireAnnotation(panels.allSatisfy(\.isVisible), "L06 before dialog")
    scroll.hideChrome()
    try requireAnnotation(panels.allSatisfy { !$0.isVisible }, "L06 hide")
    scroll.showChrome()
    try requireAnnotation(scroll.frame.isVisible && bar.isVisible, "L06 resume")
    let dialog = ScrollEditWindowController(request: adjusted, picture: MmapImageBuffer(width: 128, height: 64)!, callbacks: callbacks)
    defer { dialog.close() }
    let buttons = dialog.window!.contentView!.subviews.last!.subviews.compactMap { $0 as? NSButton }
    let styles = buttons.filter { $0.accessibilityLabel()?.hasPrefix(L10n.tr("MAC_STROKE")) == true }
    let copy = buttons.first { $0.title == L10n.tr("SC_COPY") }!
    try requireAnnotation(styles.count == 3 && styles.filter { $0.isAccessibilitySelected() }.count == 1 &&
                          buttons.contains { $0.accessibilityLabel() == L10n.tr("SC_ZOOM") } &&
                          copy.frame.width >= max(74, copy.fittingSize.width + 14), "L08/L12 editor controls")
    print("PASS L05–08 prompt order, modal chrome, refreshed target, pin=\(frame.size) L12 line widths + zoom")
}

@MainActor private func checkDisplayOptions(_ board: NSPasteboard) async throws {
    AccessibilityStyle.testOptions = (true, false)
    defer { AccessibilityStyle.testOptions = nil }
    let delay = DelayCountdownController()
    let badge = delay.start(seconds: 3, on: NSScreen.screens[0]).contentView!
    defer { delay.cancel() }
    let panel = OcrPanelController()
    defer { panel.close() }
    panel.place(beside: NSScreen.screens[0].visibleFrame)
    panel.display(OcrTextOutput(plain: "A B", tableTSV: "A\tB", markdown: "|A|B|"))
    panel.makeFirstResponder(panel.editor)
    panel.sendEvent(qualityKey(panel, kVK_ANSI_2, .command))
    try requireAnnotation(panel.markdown.isAccessibilitySelected() && panel.editor.string == "|A|B|", "Markdown shortcut")
    panel.sendEvent(qualityKey(panel, kVK_ANSI_1, .command))
    panel.sendEvent(qualityKey(panel, kVK_Tab, .control))
    try requireAnnotation(panel.table.isAccessibilitySelected() && panel.firstResponder === panel.table, "table focus")
    let request = try recordingRequest(.mp4)
    let bar = RecordBarPanel()
    defer { bar.close() }
    bar.render(.ready, request: request, config: RecordConfig(clickFX: true), muted: false)
    let controls = bar.controls
    try requireAnnotation(controls[.highlight]!.isAccessibilitySelected() &&
                          controls.values.allSatisfy { $0.accessibilityLabel()?.isEmpty == false }, "recording AX")
    let item = QrDecodedItem(kind: QR_KIND_URL, isBarcode: false, payload: "https://github.com", preview: "github.com",
                             openURL: URL(string: "https://github.com"))
    let qr = QrCapsuleView(items: [item, item], pasteboard: board, image: NSImage()) { _ in }
    try requireAnnotation(qr.badge.accessibilityLabel() == L10n.tr("MAC_QR_NEXT") &&
                          badge.accessibilityRole() == .button && delay.hasSecondTimer && !delay.hasDisplayLink, "motion")
    let row = controls[.cursor]!.superview!
    try requireAnnotation(row.accessibilityRole() == .toolbar, "record toolbar")
    for active in [false, true] {
        AccessibilityStyle.testOptions = (active, active)
        try requireAnnotation(delay.hasDisplayLink != active && delay.hasSecondTimer == active &&
                              AccessibilityStyle.selectionBorderWidth(scale: 2) == (active ? 2 : 1), "dynamic motion")
        for view in [row, panel.contentView!, qr, badge] {
            try requireAnnotation(view.layer!.borderWidth == (active ? 1.5 : 0), "dynamic contrast \(type(of: view))")
        }
    }
    try await Task.sleep(for: .milliseconds(1050))
    try requireAnnotation(delay.secondsRemaining == 2 && !delay.hasDisplayLink, "static second tick")
    delay.cancel()
    try requireAnnotation(!delay.hasDisplayLink && !delay.hasSecondTimer, "cancel clocks")
    print("PASS live contrast off/on, reduced motion static 1 Hz, no display link, OCR keys, recording + QR AX")
}

@MainActor func checkS7A(suite: String) async throws {
    let defaults = AppConfig.shared.defaults
    let saved = defaults.persistentDomain(forName: suite)
    let board = NSPasteboard.withUniqueName()
    defer {
        board.releaseGlobally()
        defaults.removePersistentDomain(forName: suite)
        if let saved { defaults.setPersistentDomain(saved, forName: suite) }
    }
    let image = OwnedImg(width: 128, height: 64)!
    let space = CGColorSpace(name: CGColorSpace.sRGB)!
    try checkSettingsAccess()
    try await checkCaptureFailures()
    try checkScrollAccess(image, space, board)
    try await checkRecognitionCleanup(image, space, board)
    try await checkDisplayOptions(board)
}

private final class UpdateURLProtocol: URLProtocol {
    nonisolated(unsafe) static var respond: (URLRequest) throws -> (Int, [String: String], Data) = { _ in
        throw URLError(.unsupportedURL)
    }

    override class func canInit(with request: URLRequest) -> Bool { true }
    override class func canonicalRequest(for request: URLRequest) -> URLRequest { request }
    override func startLoading() {
        do {
            let (status, headers, data) = try Self.respond(request)
            let response = HTTPURLResponse(url: request.url!, statusCode: status, httpVersion: "HTTP/1.1",
                                           headerFields: headers)!
            client?.urlProtocol(self, didReceive: response, cacheStoragePolicy: .notAllowed)
            if !data.isEmpty { client?.urlProtocol(self, didLoad: data) }
            client?.urlProtocolDidFinishLoading(self)
        } catch {
            client?.urlProtocol(self, didFailWithError: error)
        }
    }
    override func stopLoading() {}
}

private final class WeakUpdateSession {
    weak var value: URLSession?
}

private func updateJSON(_ entries: [[String: Any]]) -> Data {
    try! JSONSerialization.data(withJSONObject: entries)
}

@MainActor func checkS7B(suite: String) async throws {
    let defaults = AppConfig.shared.defaults
    let saved = defaults.persistentDomain(forName: suite)
    defer {
        defaults.removePersistentDomain(forName: suite)
        if let saved { defaults.setPersistentDomain(saved, forName: suite) }
        UpdateURLProtocol.respond = { _ in throw URLError(.unsupportedURL) }
    }
    let options = URLSessionConfiguration.ephemeral
    options.protocolClasses = [UpdateURLProtocol.self]
    let sessions = [WeakUpdateSession]()
    var sessionRefs = sessions
    func checker() -> UpdateChecker {
        UpdateChecker(configuration: options, observeSession: { session in
            let box = WeakUpdateSession()
            box.value = session
            sessionRefs.append(box)
        })
    }
    func entry(_ tag: String, draft: Bool = false, pre: Bool = false, url: String? = nil) -> [String: Any] {
        ["tag_name": tag, "html_url": url ?? UpdateRelease.tagRoot + tag,
         "draft": draft, "prerelease": pre, "assets": [["name": "Mica-macOS-arm64.dmg"]]]
    }
    let api = URL(string: "https://api.github.com/repos/dark-hxx/Mica/releases?per_page=10")!
    UpdateURLProtocol.respond = { request in
        try requireAnnotation(request.url == api && request.value(forHTTPHeaderField: "Accept") == "application/vnd.github+json",
                              "M2 API request headers")
        return (200, [:], updateJSON([
            entry("v9.0.0", draft: true), entry("v8.0.0", pre: true),
            entry("v2.3.5-mac.1"), entry("v2.4.0")
        ]))
    }
    try requireAnnotation(await checker().check(current: "v2.3.5") == .newer(
        UpdateRelease(tag: "v2.4.0", link: UpdateRelease.tagRoot + "v2.4.0")!), "M2 standard latest and draft filtering")

    UpdateURLProtocol.respond = { request in
        request.url == api ? (200, [:], updateJSON([entry("mac-2.3.5.1")])) : (404, [:], Data())
    }
    guard case .newer(let hotfix) = await checker().check(current: "2.3.5") else {
        throw AnnotationFailure(check: "M2 Mac hotfix ordering")
    }
    try requireAnnotation(hotfix.tag == "mac-2.3.5.1", "M2 Mac hotfix ordering")

    UpdateURLProtocol.respond = { request in
        request.url == api ? (403, [:], Data()) :
            (302, ["Location": UpdateRelease.tagRoot + "v2.3.6"], Data())
    }
    try requireAnnotation(await checker().check(current: "2.3.5") == .newer(
        UpdateRelease(tag: "v2.3.6", link: UpdateRelease.tagRoot + "v2.3.6")!), "M2 rate limit fallback")

    UpdateURLProtocol.respond = { _ in (200, [:], updateJSON([entry("v2.3.5")])) }
    try requireAnnotation(await checker().check(current: "2.3.5") == .latest, "M2 latest version")

    UpdateURLProtocol.respond = { _ in (404, [:], Data()) }
    try requireAnnotation(await checker().check(current: "2.3.5") == .unpublished, "M2 no release")

    UpdateURLProtocol.respond = { request in
        request.url == api ? (200, [:], Data("{".utf8)) :
            (302, ["Location": UpdateRelease.tagRoot + "v2.3.7"], Data())
    }
    try requireAnnotation(await checker().check(current: "2.3.5") == .newer(
        UpdateRelease(tag: "v2.3.7", link: UpdateRelease.tagRoot + "v2.3.7")!), "M2 malformed API fallback")

    UpdateURLProtocol.respond = { request in
        request.url == api ? (403, [:], Data()) :
            (302, ["Location": "https://evil.example/releases/tag/v2.3.8"], Data())
    }
    try requireAnnotation(await checker().check(current: "2.3.5") == .failed, "M2 cross-host redirect")

    UpdateURLProtocol.respond = { _ in (200, [:], updateJSON([
        entry("v9.9.9", url: "https://evil.example/releases/tag/v9.9.9"),
        entry("../../v9.9.9")
    ])) }
    try requireAnnotation(await checker().check(current: "2.3.5") == .unpublished, "M2 URL and tag injection")

    UpdateURLProtocol.respond = { _ in throw URLError(.timedOut) }
    try requireAnnotation(await checker().check(current: "2.3.5") == .failed, "M2 offline silence result")

    let unsafe = UpdateRelease(tag: "v2.3.7", link: "http://github.com/dark-hxx/Mica/releases/tag/v2.3.7")
    try requireAnnotation(unsafe == nil && UpdateVersion("v2.3.5;touch") == nil &&
                          UpdateVersion("v2.3.5-mac.1")! > UpdateVersion("2.3.5")! &&
                          UpdateVersion("v2.3.5-mac.1")! < UpdateVersion("2.3.6")!, "M2 tag and URL boundaries")

    UpdateConfig.shared.autoUpdate = true
    UpdateConfig.shared.skipUpdate = "v2.3.6;command"
    try requireAnnotation(UpdateConfig.shared.skipUpdate == "v2.3.6command" &&
                          AppDelegate.shouldCheckAtLaunch(["Mica"]) &&
                          !AppDelegate.shouldCheckAtLaunch(["Mica", "--self-test", "s7b"]) &&
                          !AppDelegate.shouldCheckAtLaunch(["Mica", "--measure-s7", "cpu"]), "M2 lazy defaults and test isolation")

    let delegate = AppDelegate()
    UpdateConfig.shared.skipUpdate = ""
    delegate.receivedAutomaticUpdate(.newer(UpdateRelease(tag: "v2.3.6",
        link: UpdateRelease.tagRoot + "v2.3.6")!), fullscreen: true)
    try requireAnnotation(delegate.availableUpdate?.tag == "v2.3.6" && delegate.updateNotice == nil,
                          "M2 fullscreen suppresses card while updating menu state")
    delegate.receivedAutomaticUpdate(.newer(UpdateRelease(tag: "v2.3.6",
        link: UpdateRelease.tagRoot + "v2.3.6")!), fullscreen: false)
    try requireAnnotation(delegate.updateNotice?.isVisible == true, "M2 idle update card")
    delegate.updateNotice?.close()
    UpdateConfig.shared.skipUpdate = "v2.3.6"
    delegate.receivedAutomaticUpdate(.newer(UpdateRelease(tag: "v2.3.6",
        link: UpdateRelease.tagRoot + "v2.3.6")!), fullscreen: false)
    try requireAnnotation(delegate.updateNotice == nil, "M2 skipped release")
    UpdateConfig.shared.skipUpdate = ""

    let lifecycle = AppDelegate()
    lifecycle.checkUpdates(automatic: true)
    let pending = lifecycle.updateCheckTask!
    lifecycle.applicationWillTerminate(Notification(name: NSApplication.willTerminateNotification))
    try requireAnnotation(pending.isCancelled && lifecycle.updateCheckTask == nil, "M2 termination cancels startup task")

    try await Task.sleep(for: .milliseconds(30))
    try requireAnnotation(sessionRefs.count >= 8 && sessionRefs.allSatisfy { $0.value == nil },
                          "M2 ephemeral URLSession release")
    print("PASS M2 URLSession eight scenarios, Mac hotfixes, skip/defaults, test suppression, full-screen card, no session residue")
}
