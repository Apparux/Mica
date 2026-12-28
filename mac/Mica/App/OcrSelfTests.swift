import AppKit
import Carbon
import MicaCore

private func checkServiceAbsent() throws {
    let process = Process()
    process.executableURL = URL(fileURLWithPath: "/usr/bin/pgrep")
    process.arguments = ["-x", "MicaOCRService"]
    try process.run()
    process.waitUntilExit()
    try requireAnnotation(process.terminationStatus == 1, "MicaOCRService still running")
}

private func ocrImage(width: Int, height: Int, space: CGColorSpace, grid: Bool = false,
                      lines: [(String, Int, Int)]) throws -> OwnedImg {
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
        let label = NSAttributedString(string: text, attributes: [.font: NSFont.systemFont(ofSize: 40),
                                                                  .foregroundColor: NSColor.black])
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
    overlay.onPin = { img, space, scale, frame, text in
        manager.addCapturePin(img: img, colorSpace: space, originScale: scale, frame: frame, text: text)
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
