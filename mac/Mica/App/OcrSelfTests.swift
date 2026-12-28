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
    var size = 0
    guard let wire = pin_text_pack(1, &out.raw, &size) else { throw AnnotationFailure(check: "pin_text_pack") }
    defer { mem_free(wire) }
    guard let text = pin_text_from_wire(wire, size) else { throw AnnotationFailure(check: "valid_wire") }
    defer { pin_text_free(text) }
    print("PASS pin_text_pack → pin_text_from_wire bytes=\(size) lines=\(out.raw.n) centers=chars=\(out.raw.chars.n)")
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
    let cells = [["Product", "Color", "Quantity"], ["Apple", "Green", "Three"],
                 ["Banana", "Yellow", "Five"], ["Cherry", "Red", "Seven"]]
    let grid = try ocrImage(width: 1280, height: 480, space: space, grid: true,
                            lines: cells.enumerated().flatMap { row, values in
        values.enumerated().map { col, text in (text, 80 + col * 400, 105 + row * 100) }
    })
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
    let tsv = cells.map { $0.joined(separator: "\t") }.joined(separator: "\r\n")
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
