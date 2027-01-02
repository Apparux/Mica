#if MICA_SELF_TEST
import AppKit
import Carbon
import Darwin
import MicaCore

@MainActor func checkS9B1() throws {
    let defaults = AppConfig.shared.defaults
    defaults.removeObject(forKey: "anno_shape_recognize")
    try requireAnnotation(defaults.object(forKey: "anno_shape_recognize") == nil, "shape default absent")
    try requireAnnotation(!AnnotationConfig.shared.recognizePenShapes &&
                          defaults.object(forKey: "anno_shape_recognize") == nil, "shape setting lazy default")

    func recognized(_ points: [POINT], as tool: Int32, _ name: String) throws {
        var shape = AnnoShape()
        let matched = points.withUnsafeBufferPointer {
            anno_recognize_stroke($0.baseAddress, Int32(points.count), 1, &shape)
        }
        try requireAnnotation(matched && shape.tool == tool, name)
    }
    try recognized([POINT(x: 2, y: 4), POINT(x: 35, y: 5), POINT(x: 72, y: 6), POINT(x: 110, y: 6)],
                   as: T_LINE, "straight line")
    try recognized([POINT(x: 10, y: 10), POINT(x: 110, y: 10), POINT(x: 110, y: 70),
                    POINT(x: 10, y: 70), POINT(x: 10, y: 10)], as: T_RECT, "rectangle")
    try recognized([POINT(x: 120, y: 60), POINT(x: 113, y: 75), POINT(x: 95, y: 86), POINT(x: 70, y: 90),
                    POINT(x: 45, y: 86), POINT(x: 27, y: 75), POINT(x: 20, y: 60), POINT(x: 27, y: 45),
                    POINT(x: 45, y: 34), POINT(x: 70, y: 30), POINT(x: 95, y: 34), POINT(x: 113, y: 45),
                    POINT(x: 120, y: 60)], as: T_ELLIPSE, "ellipse")
    var circle = AnnoShape()
    let circlePoints = [POINT(x: 110, y: 60), POINT(x: 107, y: 80), POINT(x: 90, y: 95), POINT(x: 70, y: 100),
                        POINT(x: 50, y: 95), POINT(x: 33, y: 80), POINT(x: 30, y: 60), POINT(x: 33, y: 40),
                        POINT(x: 50, y: 25), POINT(x: 70, y: 20), POINT(x: 90, y: 25), POINT(x: 107, y: 40),
                        POINT(x: 110, y: 60)]
    let circleMatched = circlePoints.withUnsafeBufferPointer {
        anno_recognize_stroke($0.baseAddress, Int32(circlePoints.count), 1, &circle)
    }
    try requireAnnotation(circleMatched && circle.tool == T_ELLIPSE &&
                          circle.pt.1.x - circle.pt.0.x == circle.pt.1.y - circle.pt.0.y, "inscribed circle")
    try recognized([POINT(x: 20, y: 80), POINT(x: 68, y: 20), POINT(x: 116, y: 80),
                    POINT(x: 20, y: 80)], as: T_PEN, "triangle")
    try recognized([POINT(x: 68, y: 20), POINT(x: 116, y: 80), POINT(x: 20, y: 80),
                    POINT(x: 68, y: 20)], as: T_PEN, "triangle starting at vertex")
    try recognized([POINT(x: 0, y: 0), POINT(x: 1000000000, y: 2000000000),
                    POINT(x: 2000000000, y: 0), POINT(x: 0, y: 0)], as: T_PEN, "large-coordinate triangle")
    try recognized([POINT(x: 10, y: 60), POINT(x: 100, y: 60), POINT(x: 74, y: 80),
                    POINT(x: 100, y: 60), POINT(x: 74, y: 40)], as: T_ARROW, "forward arrow")
    try recognized([POINT(x: 74, y: 40), POINT(x: 100, y: 60), POINT(x: 74, y: 80),
                    POINT(x: 100, y: 60), POINT(x: 10, y: 60)], as: T_ARROW, "reverse arrow")
    var missingNib = AnnoShape()
    let openShaft = [POINT(x: 10, y: 60), POINT(x: 100, y: 60),
                     POINT(x: 74, y: 80), POINT(x: 74, y: 40)]
    let openShaftMatched = openShaft.withUnsafeBufferPointer {
        anno_recognize_stroke($0.baseAddress, Int32(openShaft.count), 1, &missingNib)
    }
    try requireAnnotation(!openShaftMatched || missingNib.tool != T_ARROW, "single arrow needs nib neighborhood")
    var closedStroke = AnnoShape()
    let closedArrowStroke = [POINT(x: 10, y: 60), POINT(x: 100, y: 60), POINT(x: 74, y: 80),
                             POINT(x: 100, y: 60), POINT(x: 74, y: 40), POINT(x: 10, y: 60)]
    let closedStrokeMatched = closedArrowStroke.withUnsafeBufferPointer {
        anno_recognize_stroke($0.baseAddress, Int32(closedArrowStroke.count), 1, &closedStroke)
    }
    try requireAnnotation(!closedStrokeMatched || closedStroke.tool != T_ARROW, "single arrow gap threshold")

    let line = [POINT(x: 0, y: 0), POINT(x: 100, y: 0)]
    let head = [POINT(x: 100, y: 0), POINT(x: 72, y: 20), POINT(x: 100, y: 0), POINT(x: 72, y: -20)]
    let arrow = line.withUnsafeBufferPointer { lineBuffer in
        head.withUnsafeBufferPointer { headBuffer in
            anno_matches_arrow_head(lineBuffer.baseAddress, Int32(line.count),
                                    headBuffer.baseAddress, Int32(head.count), 1)
        }
    }
    try requireAnnotation(arrow, "two-stroke arrow")
    let closedHead = [POINT(x: 100, y: 0), POINT(x: 72, y: 20), POINT(x: 72, y: 0),
                      POINT(x: 72, y: -20), POINT(x: 100, y: 0)]
    let closedArrow = line.withUnsafeBufferPointer { lineBuffer in
        closedHead.withUnsafeBufferPointer { headBuffer in
            anno_matches_arrow_head(lineBuffer.baseAddress, Int32(line.count),
                                    headBuffer.baseAddress, Int32(closedHead.count), 1)
        }
    }
    try requireAnnotation(closedArrow, "closed two-stroke arrow with base")
    let closedArrowFromWing = [POINT(x: 74, y: 20), POINT(x: 100, y: 0),
                               POINT(x: 74, y: -20), POINT(x: 74, y: 20)]
    let wingFirstArrow = line.withUnsafeBufferPointer { lineBuffer in
        closedArrowFromWing.withUnsafeBufferPointer { headBuffer in
            anno_matches_arrow_head(lineBuffer.baseAddress, Int32(line.count),
                                    headBuffer.baseAddress, Int32(closedArrowFromWing.count), 1)
        }
    }
    try requireAnnotation(wingFirstArrow, "closed two-stroke arrow starting at wing")

    let first = [UInt32(0xFF010203), 0xFF111213]
    let second = [UInt32(0xFF212223), 0xFF313233, 0xFF414243, 0xFF515253, 0xFF616263, 0xFF717273]
    let third = [UInt32(0xFF818283), 0xFF919293, 0xFFA1A2A3, 0xFFB1B2B3]
    let mergeValid = first.withUnsafeBufferPointer { firstBuffer in
        second.withUnsafeBufferPointer { secondBuffer in
            third.withUnsafeBufferPointer { thirdBuffer in
                var items = [
                    PinMergeItem(x: 20, y: 30, w: 1, h: 2, pixels: firstBuffer.baseAddress, offset_x: 0, offset_y: 0),
                    PinMergeItem(x: 10, y: 40, w: 2, h: 3, pixels: secondBuffer.baseAddress, offset_x: 0, offset_y: 0),
                    PinMergeItem(x: 10, y: 10, w: 2, h: 2, pixels: thirdBuffer.baseAddress, offset_x: 0, offset_y: 0),
                ]
                let itemCount = Int32(items.count)
                var width: Int32 = 0
                var height: Int32 = 0
                let arranged = items.withUnsafeMutableBufferPointer {
                    pin_merge_arrange($0.baseAddress, itemCount, PIN_MERGE_HORIZONTAL, &width, &height)
                }
                guard arranged && width == 5 && height == 3 else { return false }
                var output = [UInt32](repeating: 0, count: Int(width * height))
                let rendered = output.withUnsafeMutableBufferPointer { pixels in
                    items.withUnsafeBufferPointer {
                        pin_merge_render(pixels.baseAddress, width, height, $0.baseAddress, itemCount)
                    }
                }
                guard rendered else { return false }
                return output[0] == 0xFF818283 && output[2] == 0xFF212223 && output[4] == 0xFF010203 &&
                    output[14] == 0xFFFFFFFF
            }
        }
    }
    try requireAnnotation(mergeValid, "horizontal pin merge")
    var tooWide = [PinMergeItem(x: 0, y: 0, w: 32768, h: 1, pixels: nil, offset_x: 0, offset_y: 0),
                   PinMergeItem(x: 32768, y: 0, w: 32768, h: 1, pixels: nil, offset_x: 0, offset_y: 0)]
    let tooWideCount = Int32(tooWide.count)
    var width: Int32 = 0
    var height: Int32 = 0
    let widthOverflow = tooWide.withUnsafeMutableBufferPointer {
        pin_merge_arrange($0.baseAddress, tooWideCount, PIN_MERGE_HORIZONTAL, &width, &height)
    }
    try requireAnnotation(!widthOverflow, "pin merge width limit")
    var tooLargeItem = [PinMergeItem(x: 0, y: 0, w: 65536, h: 1, pixels: nil, offset_x: 0, offset_y: 0),
                        PinMergeItem(x: 0, y: 1, w: 1, h: 1, pixels: nil, offset_x: 0, offset_y: 0)]
    let tooLargeItemCount = Int32(tooLargeItem.count)
    let itemWidthOverflow = tooLargeItem.withUnsafeMutableBufferPointer {
        pin_merge_arrange($0.baseAddress, tooLargeItemCount, PIN_MERGE_VERTICAL, &width, &height)
    }
    try requireAnnotation(!itemWidthOverflow, "pin merge source dimension limit")
    var tooLarge = [PinMergeItem(x: 0, y: 0, w: 4097, h: 8192, pixels: nil, offset_x: 0, offset_y: 0),
                    PinMergeItem(x: 4097, y: 0, w: 4097, h: 8192, pixels: nil, offset_x: 0, offset_y: 0)]
    let tooLargeCount = Int32(tooLarge.count)
    let pixelOverflow = tooLarge.withUnsafeMutableBufferPointer {
        pin_merge_arrange($0.baseAddress, tooLargeCount, PIN_MERGE_HORIZONTAL, &width, &height)
    }
    var untouched: UInt32 = 0x12345678
    let renderOverflow = withUnsafeMutablePointer(to: &untouched) { pixels in
        tooLarge.withUnsafeBufferPointer {
            pin_merge_render(pixels, 8194, 8192, $0.baseAddress, tooLargeCount)
        }
    }
    try requireAnnotation(!pixelOverflow && !renderOverflow && untouched == 0x12345678,
                          "pin merge 64M pixel limit")

    let storedShapeSetting = defaults.object(forKey: "anno_shape_recognize")
    defaults.set(true, forKey: "anno_shape_recognize")
    guard let editor = AnnotationSession(baseImg: OwnedImg(width: 160, height: 120)!,
                                         colorSpace: CGColorSpace(name: CGColorSpace.sRGB)!, scale: 1,
                                         annotations: [], isPictureMode: false) else {
        throw AnnotationFailure(check: "creating shape recognition editor")
    }
    defer {
        editor.teardown()
        defaults.set(storedShapeSetting, forKey: "anno_shape_recognize")
    }
    func drawStroke(_ points: [POINT], flags: NSEvent.ModifierFlags = []) {
        for (index, point) in points.enumerated() {
            let type: NSEvent.EventType = index == 0 ? .leftMouseDown :
                index == points.count - 1 ? .leftMouseUp : .leftMouseDragged
            let event = NSEvent.mouseEvent(with: type, location: .zero, modifierFlags: flags,
                                           timestamp: 0, windowNumber: 0, context: nil,
                                           eventNumber: index, clickCount: 1, pressure: 1)!
            editor.handle(event, at: CGPoint(x: CGFloat(point.x), y: CGFloat(point.y)))
        }
    }
    editor.selectTool(T_PEN)
    drawStroke([POINT(x: 10, y: 10), POINT(x: 40, y: 10), POINT(x: 70, y: 10), POINT(x: 100, y: 10)], flags: .option)
    try requireAnnotation(editor.history.annotations.count == 1 &&
                          editor.history.annotations[0].raw.tool == T_PEN, "Option bypass preserves freehand")
    editor.undo()
    editor.selectTool(T_LINE)
    drawStroke([POINT(x: 10, y: 60), POINT(x: 100, y: 60)])
    guard let lineItem = editor.history.annotations.last, let linePoints = lineItem.raw.pt else {
        throw AnnotationFailure(check: "two-stroke arrow base line")
    }
    let savedLine = [linePoints[0], linePoints[1]]
    editor.selectTool(T_PEN)
    drawStroke([POINT(x: 100, y: 60), POINT(x: 74, y: 80), POINT(x: 100, y: 60), POINT(x: 74, y: 40)])
    try requireAnnotation(editor.history.annotations.count == 1 && editor.history.annotations[0].raw.tool == T_ARROW,
                          "two-stroke arrow upgrades line")
    guard let upgraded = editor.history.annotations[0].raw.pt else {
        throw AnnotationFailure(check: "upgraded arrow points")
    }
    try requireAnnotation(upgraded[0].x == savedLine[0].x && upgraded[0].y == savedLine[0].y &&
                          upgraded[1].x == savedLine[1].x && upgraded[1].y == savedLine[1].y,
                          "arrow upgrade preserves line points")
    let commandZ = NSEvent.keyEvent(with: .keyDown, location: .zero, modifierFlags: [.command], timestamp: 0,
                                    windowNumber: 0, context: nil, characters: "z",
                                    charactersIgnoringModifiers: "z", isARepeat: false, keyCode: UInt16(kVK_ANSI_Z))!
    try requireAnnotation(editor.keyDown(commandZ) && editor.history.annotations.count == 1 &&
                          editor.history.annotations[0].raw.tool == T_LINE &&
                          editor.history.annotations[0].raw.pt[0].x == savedLine[0].x &&
                          editor.history.annotations[0].raw.pt[0].y == savedLine[0].y &&
                          editor.history.annotations[0].raw.pt[1].x == savedLine[1].x &&
                          editor.history.annotations[0].raw.pt[1].y == savedLine[1].y,
                          "one Cmd-Z restores exact line")

    print("S9B1 shared_shapes=8 arrow_merge=2 pin_merge=horizontal overflow=protected option_bypass=1 cmdz_line_restore=1 lazy_default=0")
}

@MainActor func checkS9B2(suite: String) async throws {
    let defaults = AppConfig.shared.defaults
    let saved = defaults.persistentDomain(forName: suite)
    defaults.removePersistentDomain(forName: suite)
    defer {
        defaults.removePersistentDomain(forName: suite)
        if let saved { defaults.setPersistentDomain(saved, forName: suite) }
    }
    let config = PinConfig.shared
    config.pinFrame = false
    try requireAnnotation(!config.pinBorder && !config.pinShadow &&
                          defaults.object(forKey: "pin_border") == nil &&
                          defaults.object(forKey: "pin_shadow") == nil, "pin preferences inherit lazily")
    config.pinFrame = true
    OcrConfig.shared.qrDetect = false
    OcrConfig.shared.pinLiveText = false
    let delegate = AppDelegate()
    let manager = delegate.ensurePinManager()
    let board = NSPasteboard.withUniqueName()
    manager.pasteboard = board
    delegate.cliBoard = board
    defer {
        manager.closeAll(preservingEdits: false)
        board.releaseGlobally()
    }
    let screen = NSScreen.screens.max { $0.backingScaleFactor < $1.backingScaleFactor }!
    let area = screen.visibleFrame
    let center = CGPoint(x: area.midX.rounded(), y: area.midY.rounded())
    let p3 = CGColorSpace(name: CGColorSpace.displayP3)!
    func sample(_ x: Int, _ top: Int, _ w: Int, _ h: Int, _ pixel: UInt32) throws -> PinWindowController {
        let image = OwnedImg(width: w, height: h)!
        image.raw.px.update(repeating: pixel, count: w * h)
        let frame = CGRect(x: center.x + CGFloat(x), y: center.y + CGFloat(top - h), width: CGFloat(w), height: CGFloat(h))
        guard let pin = manager.addCapturePin(img: image, colorSpace: p3, originScale: 1,
                                               frame: frame, makeKey: false) else {
            throw AnnotationFailure(check: "sample pin")
        }
        return pin
    }
    let red: UInt32 = 0xFFFF0000, green: UInt32 = 0xFF00FF00, blue: UInt32 = 0xFF0000FF
    let right = try sample(160, 100, 128, 80, red)
    let bottom = try sample(0, -20, 96, 64, green)
    let left = try sample(-160, 100, 104, 72, blue)
    func checkMerge(_ layout: Int32, _ w: Int, _ h: Int, _ samples: [(Int, Int, UInt32)]) throws {
        guard let pin = manager.mergePins(layout: layout, at: center, makeKey: false) else {
            throw AnnotationFailure(check: "merge layout \(layout)")
        }
        defer { pin.closePin(autoShelf: false) }
        try requireAnnotation(pin.img.raw.w == w && pin.img.raw.h == h && pin.colorSpace == p3 &&
                              area.contains(pin.panel.frame) && manager.count == 4, "merge size, P3, placement, originals")
        for (x, y, color) in samples {
            try requireAnnotation(pin.img.raw.px[y * w + x] == color, "merge \(layout) pixel \(x),\(y)")
        }
    }
    try checkMerge(PIN_MERGE_HORIZONTAL, 328, 80, [(0, 0, 0xFFFFFFFF), (0, 4, blue), (104, 8, green), (200, 0, red)])
    try checkMerge(PIN_MERGE_VERTICAL, 128, 216, [(0, 0, 0xFFFFFFFF), (12, 0, blue), (0, 72, red), (16, 152, green)])
    try checkMerge(PIN_MERGE_GRID, 256, 160, [(12, 4, blue), (128, 0, red), (16, 88, green), (160, 120, 0xFFFFFFFF)])
    for pin in [right, left] {
        let menu = pin.buildContextMenu()
        let index = menu.indexOfItem(withTitle: L10n.tr("PM_MERGE_INCLUDE"))
        try requireAnnotation(index >= 0, "merge selection menu item")
        menu.performActionForItem(at: index)
        try requireAnnotation(pin.includeInMerge, "include in merge")
    }
    try checkMerge(PIN_MERGE_HORIZONTAL, 232, 80, [(0, 4, blue), (104, 0, red)])
    try requireAnnotation(!manager.pins.contains(where: \.includeInMerge), "clear successful merge selection")
    bottom.panel.orderOut(nil)
    try checkMerge(PIN_MERGE_HORIZONTAL, 232, 80, [(0, 4, blue), (104, 0, red)])
    bottom.show(makeKey: false)

    for name in ["horizontal", "vertical", "grid"] {
        let reply = try await delegate.dispatchCli(CliCommand(["pin", "--merge", name, "--json"]))
        let fields = try JSONSerialization.jsonObject(with: Data(reply.json.utf8)) as! NSDictionary
        let merged = manager.pins.last!
        try requireAnnotation(reply.code == .success && fields["id"] as? Int == merged.panel.windowNumber &&
                              manager.count == 4, "CLI merge \(name)")
        merged.closePin(autoShelf: false)
    }
    do {
        _ = try await delegate.dispatchCli(CliCommand(["pin", "--merge", "diagonal"]))
        throw AnnotationFailure(check: "invalid CLI layout accepted")
    } catch let reply as CliReply {
        try requireAnnotation(reply.code == .usage, "CLI invalid merge usage")
    }

    right.toggleBorder()
    try requireAnnotation(right.currentCornerRadius == 0 && right.currentBorderWidth == 0 && right.panel.hasShadow,
                          "per-pin border off, shadow retained")
    right.toggleShadow()
    try requireAnnotation(!right.panel.hasShadow && left.currentBorderWidth > 0 && left.panel.hasShadow,
                          "per-pin shadow off, neighbor unaffected")
    right.enableClickThrough()
    try requireAnnotation(right.currentBorderWidth >= 1.5 && right.isClickThrough, "click-through safety border")
    manager.disableAllClickThrough()
    try requireAnnotation(right.currentBorderWidth == 0, "restore borderless pin")

    right.wheelZoom(deltaUnits: 120, anchorScreenPt: right.panel.frame.origin, precise: true)
    right.stopWheelAndSettle()
    let original = right.imageFrame
    let zoom = right.zoom
    func doubleClick() {
        let event = NSEvent.mouseEvent(with: .leftMouseDown, location: CGPoint(x: 35, y: 32), modifierFlags: .shift,
                                       timestamp: 0, windowNumber: right.panel.windowNumber, context: nil,
                                       eventNumber: 1, clickCount: 2, pressure: 1)!
        right.contentView.mouseDown(with: event)
    }
    doubleClick()
    try requireAnnotation(right.isCollapsed && right.panel.frame.size == CGSize(width: 96, height: 96) &&
                          right.contentView.imageLayer.contentsGravity == .resizeAspect, "Shift double-click thumbnail")
    doubleClick()
    try requireAnnotation(!right.isCollapsed && right.imageFrame == original && right.zoom == zoom && zoom != 1,
                          "restore exact frame and zoom")
    func key(_ pin: PinWindowController, _ code: Int, _ flags: NSEvent.ModifierFlags = []) -> Bool {
        let event = NSEvent.keyEvent(with: .keyDown, location: .zero, modifierFlags: flags, timestamp: 0,
                                     windowNumber: pin.panel.windowNumber, context: nil, characters: "",
                                     charactersIgnoringModifiers: "", isARepeat: false, keyCode: UInt16(code))!
        return pin.handleKeyDown(event)
    }
    right.panel.makeKeyAndOrderFront(nil)
    try requireAnnotation(right.panel.isKeyWindow && !key(bottom, kVK_UpArrow), "only key pin can move")
    let scale = right.panel.backingScaleFactor
    try requireAnnotation(key(right, kVK_RightArrow) && key(right, kVK_DownArrow, .shift), "arrow keys handled")
    let moved = right.panel.convertToScreen(right.contentView.convert(right.contentView.bounds, to: nil))
    try requireAnnotation((moved.minX - original.minX) * scale == 1 && (original.minY - moved.minY) * scale == 10,
                          "physical pixel nudge at \(scale)x: \(original) -> \(moved)")
    try requireAnnotation(key(right, kVK_LeftArrow) && key(right, kVK_UpArrow, .shift) &&
                          right.imageFrame == original, "nudge roundtrip")

    let text = "  Mica  ⇥  你好  🍎\n" + String(repeating: "wrap this line   ", count: 30)
    board.clearContents()
    board.setString(text, forType: .string)
    guard let card = manager.pinFromPasteboard(board, cursor: center, beepOnEmpty: false, makeKey: false) else {
        throw AnnotationFailure(check: "clipboard text pin")
    }
    let pixels = UnsafeBufferPointer(start: card.img.raw.px, count: Int(card.img.raw.w * card.img.raw.h))
    try requireAnnotation(card.sourceText == text && card.originScale >= 2 && card.panel.frame.width <= 0.7 * area.width &&
                          Set(pixels).count > 10, "wrapped 2x Core Text pin")
    board.clearContents()
    let menu = card.buildContextMenu()
    try requireAnnotation(menu.items.first?.title == L10n.tr("PM_COPY_ORIGINAL"), "copy original first")
    menu.performActionForItem(at: 0)
    try requireAnnotation(board.string(forType: .string) == text, "lossless copy original")
    try requireAnnotation(key(card, kVK_Space) && card.isEditing, "text pin annotation")
    card.finishEditing()
    board.clearContents()
    board.setString(String(repeating: "🍎", count: 10_001), forType: .string)
    try requireAnnotation(manager.pinFromPasteboard(board, beepOnEmpty: false, makeKey: false) == nil, "20k UTF-16 limit")

    manager.closeAll(preservingEdits: false)
    let recall = PinRecallStore.shared
    recall.clear()
    await recall.drain()
    var shelfCalls = 0
    manager.onManualClose = { _ in shelfCalls += 1 }
    func mark(_ pin: PinWindowController) throws {
        pin.beginEditing()
        guard let editor = pin.editorController?.editor as? AnnotationSession else {
            throw AnnotationFailure(check: "mount pin editor")
        }
        editor.selectTool(T_LINE)
        pinMouse(pin, .leftMouseDown, 20, 20)
        pinMouse(pin, .leftMouseDragged, 60, 40)
        pinMouse(pin, .leftMouseUp, 100, 60)
        try requireAnnotation(editor.hasMarks && !editor.isDrawing, "completed pin annotation")
    }
    let originalPin = try sample(0, 0, 128, 80, blue)
    originalPin.closePin(preservingEdits: false)
    let editingPin = try sample(0, 0, 128, 80, green)
    editingPin.panel.makeKeyAndOrderFront(nil)
    try requireAnnotation(key(editingPin, kVK_UpArrow, .option), "page before continuing annotation")
    await recall.drain()
    try requireAnnotation(editingPin.img.raw.px[0] == blue, "editing the previous capture")
    try mark(editingPin)
    try requireAnnotation(key(editingPin, kVK_Return) && !editingPin.isEditing, "commit recalled annotation")
    let written = editingPin.img
    try requireAnnotation(written.raw.px[0] == blue &&
                          memcmp(written.raw.px, originalPin.img.raw.px, 128 * 80 * 4) != 0 &&
                          key(editingPin, kVK_Escape) && editingPin.isClosed && editingPin.img === written,
                          "P1-2 Escape keeps the annotated page on close")
    print("S9B2 P1-2 annotation_written=1 escape_kept_edit=1")

    let cliPin = try sample(0, 0, 128, 80, red)
    try mark(cliPin)
    let countBeforeClose = recall.count
    let shelfBeforeClose = shelfCalls
    let reply = try await delegate.dispatchCli(CliCommand(["pin", "--close", String(cliPin.panel.windowNumber)]))
    await recall.drain()
    try requireAnnotation(reply.code == .success && cliPin.isClosed && !cliPin.isEditing && manager.count == 0 &&
                          recall.count == countBeforeClose && shelfCalls == shelfBeforeClose,
                          "P1-5 CLI close discards edits without replacement, recall or shelf")
    print("S9B2 P1-5 pins=\(manager.count) recall_delta=\(recall.count - countBeforeClose) shelf_delta=\(shelfCalls - shelfBeforeClose)")
    recall.finish()
    print("S9B2 merge=horizontal,vertical,grid subset=2 hidden=excluded P3=1 cli=3 border=0 shadow=0 amber=1 thumbnail=96 nudge=1,10 scale=\(scale) text=2x exact_copy=1")
}

@MainActor func checkS9B3(suite: String) async throws {
    let config = AppConfig.shared
    let defaults = config.defaults
    let saved = defaults.persistentDomain(forName: suite)
    let directory = FileManager.default.temporaryDirectory.appendingPathComponent(UUID().uuidString)
    try FileManager.default.createDirectory(at: directory, withIntermediateDirectories: false)
    defer {
        try? FileManager.default.removeItem(at: directory)
        for key in ["save_dir", "capture_history", "pin_recall"] { defaults.set(saved?[key], forKey: key) }
    }
    defaults.set(directory.path, forKey: "save_dir")
    defaults.removeObject(forKey: "capture_history")
    defaults.removeObject(forKey: "pin_recall")
    try requireAnnotation(!config.captureHistory && defaults.object(forKey: "capture_history") == nil &&
                          PinConfig.shared.pinRecall && defaults.object(forKey: "pin_recall") == nil,
                          "history switches retain lazy defaults")
    config.captureHistory = true
    PinConfig.shared.pinRecall = true

    let colorSpace = CGColorSpace(name: CGColorSpace.sRGB)!
    let source = OwnedImg(width: 4, height: 3)!
    for index in 0..<12 { source.raw.px[index] = 0xFF000000 | UInt32(index * 0x010101) }
    let sourceImage = MicaSurface.makeCGImage(from: source, colorSpace: colorSpace)!
    let frame = CGRect(x: 20, y: 30, width: 4, height: 3)
    let snapshot = DisplaySnapshot(displayID: 101, appKitFrame: frame, quartzFrame: frame, safeTopInset: 0,
                                   scale: 1, colorSpace: NSColorSpace(cgColorSpace: colorSpace), cgImage: sourceImage)
    let annotation = OwnedAnno()
    annotation.raw.tool = T_LINE
    try requireAnnotation(annotation.setPoints([POINT(x: 1, y: 2), POINT(x: 7, y: 9)]), "history annotation points")
    let selection = CGRect(x: 20, y: 30, width: 2, height: 2)
    let history = OverlayHistoryStore.shared
    let scene = OverlayHistoryStore.scene(selection: selection, scale: 1, annotations: [annotation], snapshots: [snapshot])!
    let ignoredDirectory = directory.appendingPathComponent("0000000000000002.mica", isDirectory: true)
    try FileManager.default.createDirectory(at: ignoredDirectory, withIntermediateDirectories: false)
    try Data("damaged".utf8).write(to: directory.appendingPathComponent("0000000000000001.mica"))
    history.record(snapshots: [snapshot], scene: scene, savePath: directory.path)
    let ids = await withCheckedContinuation { continuation in
        history.newestIDs(savePath: directory.path) { continuation.resume(returning: $0) }
    }
    try requireAnnotation(ids.count == 1, "capture history wrote one record")
    try requireAnnotation(FileManager.default.fileExists(atPath: ignoredDirectory.path),
                          "history clear only considers regular owned files")
    let corruptThenValid = await withCheckedContinuation { continuation in
        history.load(ids: [1] + ids, snapshots: [snapshot], savePath: directory.path) {
            continuation.resume(returning: $0)
        }
    }
    try requireAnnotation(corruptThenValid?.id == ids[0], "history replay skips damaged entries")
    let replay = await withCheckedContinuation { continuation in
        history.load(ids: ids, snapshots: [snapshot], savePath: directory.path) { continuation.resume(returning: $0) }
    }
    guard let replay else { throw AnnotationFailure(check: "capture history unpack") }
    let unpacked = MicaSurface.copyToOwnedImg(replay.snapshots[0].cgImage)!
    try requireAnnotation(replay.selection == selection && replay.annotations.count == 1 &&
                          replay.annotations[0].raw.tool == T_LINE && replay.annotations[0].raw.npt == 2 &&
                          (0..<12).allSatisfy { unpacked.img.raw.px[$0] == source.raw.px[$0] },
                          "capture history restores full screen, selection and annotation")
    let changedLayout = DisplaySnapshot(displayID: 102, appKitFrame: frame,
                                        quartzFrame: frame.offsetBy(dx: 1, dy: 0), safeTopInset: 0,
                                        scale: 1, colorSpace: NSColorSpace(cgColorSpace: colorSpace), cgImage: sourceImage)
    let skipped = await withCheckedContinuation { continuation in
        history.load(ids: ids, snapshots: [changedLayout], savePath: directory.path) { continuation.resume(returning: $0) }
    }
    try requireAnnotation(skipped == nil, "capture history skips mismatched display layout")

    let replaySession = OverlaySessionController()
    replaySession.makeEditor = { image, space, scale, toolbar in
        AnnotationSession(baseImg: image, colorSpace: space, scale: scale, annotations: [],
                          isPictureMode: false, toolbarSnapshot: toolbar)
    }
    replaySession.makeReplayEditor = { image, space, scale, toolbar, items in
        AnnotationSession(baseImg: image, colorSpace: space, scale: scale, annotations: items,
                          isPictureMode: false, toolbarSnapshot: toolbar)
    }
    let current = OwnedImg(width: 4, height: 3)!
    current.raw.px.initialize(repeating: 0xFF102030, count: 12)
    let currentCGImage = MicaSurface.makeCGImage(from: current, colorSpace: colorSpace)!
    let currentSnapshot = DisplaySnapshot(displayID: 101, appKitFrame: frame, quartzFrame: frame, safeTopInset: 0,
                                          scale: 1, colorSpace: NSColorSpace(cgColorSpace: colorSpace),
                                          cgImage: currentCGImage)
    replaySession.s9bInstallHistoryTest(snapshots: [currentSnapshot],
                                        selection: CGRect(x: 21, y: 31, width: 2, height: 2),
                                        ids: ids, savePath: directory.path)
    func pressHistory(_ code: Int) {
        let character = code == kVK_ANSI_Comma ? "," : "."
        let event = NSEvent.keyEvent(with: .keyDown, location: .zero, modifierFlags: [], timestamp: 0,
                                     windowNumber: 0, context: nil, characters: character,
                                     charactersIgnoringModifiers: character, isARepeat: false, keyCode: UInt16(code))!
        _ = replaySession.keyDown(event)
    }
    pressHistory(kVK_ANSI_Comma)
    for _ in 0..<100 {
        if replaySession.s9bSnapshotPixel == source.raw.px[0] { break }
        try await Task.sleep(for: .milliseconds(5))
    }
    print("S9B3 replay_state index=\(replaySession.s9bHistoryIndex) pixel=\(String(replaySession.s9bSnapshotPixel ?? 0, radix: 16)) expected=\(String(source.raw.px[0], radix: 16))")
    try requireAnnotation(replaySession.s9bSnapshotPixel == source.raw.px[0] && replaySession.s9bHistoryIndex == 0,
                          "comma replays older full-screen image")
    var recordCalls = 0
    replaySession.onRecord = { _ in recordCalls += 1 }
    replaySession.onLongCapture = { _ in recordCalls += 1 }
    replaySession.performOnSelection(.selection(.record(.mp4)))
    replaySession.performOnSelection(.selection(.longCapture))
    try requireAnnotation(recordCalls == 0, "recording and long capture are disabled during replay")
    pressHistory(kVK_ANSI_Period)
    for _ in 0..<100 {
        if replaySession.s9bHistoryIndex < 0 { break }
        try await Task.sleep(for: .milliseconds(5))
    }
    try requireAnnotation(replaySession.s9bSnapshotPixel == current.raw.px[0] && replaySession.s9bHistoryIndex == -1,
                          "period restores current frozen frame")
    replaySession.teardown()

    let geometry = DisplayGeometry(screens: NSScreen.screens)
    let screens = [1, 2].map { factor in
        let bounds = CGRect(x: (factor - 1) * 320, y: 0, width: 320, height: 240)
        let pixels = OwnedImg(width: 320 * factor, height: 240 * factor)!
        pixels.raw.px.update(repeating: 0xFF112233, count: 320 * 240 * factor * factor)
        return DisplaySnapshot(displayID: CGDirectDisplayID(factor), appKitFrame: geometry.toAppKit(bounds),
                               quartzFrame: bounds, safeTopInset: 0, scale: CGFloat(factor),
                               colorSpace: NSColorSpace(cgColorSpace: colorSpace),
                               cgImage: MicaSurface.makeCGImage(from: pixels, colorSpace: colorSpace)!)
    }
    let area = CGRect(x: 20, y: 30, width: 160, height: 100)
    let line = OwnedAnno()
    line.raw.tool = T_LINE
    line.raw.size = 2
    try requireAnnotation(line.setPoints([POINT(x: 80, y: 100), POINT(x: 300, y: 220)]), "layout pixel coordinates")
    let mixed = OverlayHistoryStore.scene(selection: area, scale: 2, annotations: [line], snapshots: screens)!
    history.record(snapshots: screens, scene: mixed, savePath: directory.path)
    let mixedIDs = await withCheckedContinuation { continuation in
        history.newestIDs(savePath: directory.path) { continuation.resume(returning: $0) }
    }
    replaySession.s9bInstallHistoryTest(snapshots: screens, selection: area, ids: mixedIDs, savePath: directory.path)
    pressHistory(kVK_ANSI_Comma)
    for _ in 0..<100 {
        if replaySession.s9bHistoryIndex == 0 { break }
        try await Task.sleep(for: .milliseconds(5))
    }
    guard let editor = replaySession.editor as? AnnotationSession,
          let mark = editor.history.annotations.first, let points = mark.raw.pt, mark.raw.npt == 2 else {
        throw AnnotationFailure(check: "P0-2 mixed DPI replay line")
    }
    try requireAnnotation(DisplayGeometry.scale(for: area, in: screens) == 1 && editor.scale == 2 &&
                          points[0].x == 40 && points[0].y == 40 && points[1].x == 260 && points[1].y == 160,
                          "P0-2 stored scale restores both line endpoints")
    editor.updateFrozenImage()
    guard let frozen = editor.liveTextSource?.0, let canvas = editor.exportOwnedImage() else {
        throw AnnotationFailure(check: "P0-2 refresh replay pixels")
    }
    try requireAnnotation(frozen.raw.w == 320 && frozen.raw.h == 200 && canvas.raw.w == frozen.raw.w &&
                          canvas.raw.h == frozen.raw.h && frozen.raw.px[0] == 0xFF112233,
                          "P0-2 frozen and rendered pixels use the replay scale")
    print("S9B3 P0-2 display=1x editor=\(editor.scale)x line=40,40-260,160 frozen=\(frozen.raw.w)x\(frozen.raw.h)")

    replaySession.rightClick()
    try requireAnnotation(replaySession.editor == nil, "clear replay selection")
    func mouse(_ type: NSEvent.EventType, _ point: CGPoint) -> NSEvent {
        NSEvent.mouseEvent(with: type, location: geometry.toAppKit(QuartzPt(point: point)).point,
                           modifierFlags: [], timestamp: 0, windowNumber: 0, context: nil,
                           eventNumber: 0, clickCount: 1, pressure: 1)!
    }
    replaySession.down(mouse(.leftMouseDown, CGPoint(x: 50, y: 50)))
    replaySession.up(mouse(.leftMouseUp, CGPoint(x: 290, y: 210)))
    guard let reselected = replaySession.editor as? AnnotationSession else {
        throw AnnotationFailure(check: "P1-4 new selection on history screen")
    }
    let toolbar = reselected.toolbar.snapshot
    let liveOnly: Set<ToolbarItem> = [.long, .rec, .gif]
    replaySession.performOnSelection(.selection(.record(.mp4)))
    replaySession.performOnSelection(.longCapture)
    try requireAnnotation(reselected.history.selection == CGRect(x: 50, y: 50, width: 240, height: 160) &&
                          !reselected.hasMarks && replaySession.s9bHistoryIndex == 0 && recordCalls == 0 &&
                          liveOnly.isDisjoint(with: toolbar.main + toolbar.more) && liveOnly.isDisjoint(with: toolbar.keys.keys),
                          "P1-4 reselect skips old marks and keeps recording and long capture disabled")
    print("S9B3 P1-4 reselected_marks=\(reselected.history.annotations.count) live_actions=\(recordCalls) toolbar_filtered=1")
    replaySession.teardown()

    let recall = PinRecallStore.shared
    recall.clear()
    await recall.drain()
    let first = recall.record(source, colorSpace: colorSpace, frame: frame, originScale: 1, zoom: 1,
                              sourceText: nil, group: .capture)!
    let secondImage = OwnedImg(width: 4, height: 3)!
    for index in 0..<12 { secondImage.raw.px[index] = 0xFF000000 | UInt32(0xFFFFFF - index * 0x010101) }
    let second = recall.record(secondImage, colorSpace: colorSpace, frame: frame.offsetBy(dx: 4, dy: 5),
                               originScale: 1, zoom: 1.25, sourceText: "clipboard 🍎",
                               group: .capture)!
    let closedImage = OwnedImg(width: 4, height: 3)!
    closedImage.raw.px[0] = 0xFFABCDEF
    let closed = recall.record(closedImage, colorSpace: colorSpace, frame: frame, originScale: 2, zoom: 0.5,
                               sourceText: "closed source", group: .closed)!
    await recall.drain()
    try requireAnnotation(recall.count == 3 && recall.memoryByteUsage <= 64 * 1024 * 1024 &&
                          recall.diskByteUsage <= 1_073_741_824 && recall.openTemporaryFiles == 3,
                          "recall queue writes within memory and disk limits")
    let openDescriptors = await recall.descriptors()
    try requireAnnotation(openDescriptors.count == 3, "tmpfile entries are unlinked and close-on-exec")
    let previous = await withCheckedContinuation { continuation in
        recall.adjacent(to: second, older: true) { continuation.resume(returning: $0) }
    }
    try requireAnnotation(previous?.id == first && previous?.image.raw.px[0] == source.raw.px[0],
                          "first recall page skips its source pin and stays in capture group")
    let firstCaptureOrdinal = previous!.ordinal
    let manager = PinManager { LiveTextSession() }
    defer { manager.closeAll(preservingEdits: false) }
    let pagingPin = manager.addCapturePin(img: secondImage, colorSpace: colorSpace, originScale: 1,
                                          frame: frame, initialZoom: 1.25, recordRecall: false)!
    NSApp.activate(ignoringOtherApps: true)
    pagingPin.recallID = second
    let expanded = CGRect(x: 150, y: 150, width: 120, height: 72)
    let thumbnail = manager.addCapturePin(img: OwnedImg(width: 160, height: 96)!, colorSpace: colorSpace,
                                          originScale: 1, frame: expanded, initialZoom: 0.75, recordRecall: false)!
    let hover = NSEvent.mouseEvent(with: .mouseMoved, location: CGPoint(x: 1, y: 1), modifierFlags: [], timestamp: 0,
                                  windowNumber: pagingPin.panel.windowNumber, context: nil, eventNumber: 1,
                                  clickCount: 0, pressure: 0)!
    let escape = qualityKey(thumbnail.panel, kVK_Escape)
    pagingPin.contentView.mouseMoved(with: hover)
    try requireAnnotation(thumbnail.panel.isKeyWindow && !pagingPin.panel.isKeyWindow && pagingPin.contentView.isHovered &&
                          !pagingPin.handleRecallShortcut(escape) && !pagingPin.isClosed,
                          "P0-1 unrelated hovered pin passes Escape through")
    try requireAnnotation(pagingPin.handleRecallShortcut(qualityKey(thumbnail.panel, kVK_UpArrow, .option)),
                          "page hovered pin")
    await recall.drain()
    pagingPin.contentView.mouseMoved(with: hover)
    try requireAnnotation(pagingPin.img.raw.px[0] == source.raw.px[0] && !pagingPin.panel.isKeyWindow &&
                          pagingPin.imageFrame.minX == frame.minX && pagingPin.imageFrame.maxY == frame.maxY,
                          "hovered page skips its source and keeps the visual top left")
    try requireAnnotation(pagingPin.handleRecallShortcut(escape) && !pagingPin.isClosed &&
                          pagingPin.img === secondImage && pagingPin.zoom == 1.25 && pagingPin.imageFrame == frame,
                          "P0-1 hovered Escape restores only the original pin")
    pagingPin.panel.makeKeyAndOrderFront(nil)
    func pageBack(_ pin: PinWindowController) async throws {
        try requireAnnotation(pin.panel.isKeyWindow && pin.handleKeyDown(qualityKey(pin.panel, kVK_UpArrow, .option)),
                              "focused Option-Up")
        await recall.drain()
    }
    try await pageBack(pagingPin)
    let repeated = NSEvent.keyEvent(with: .keyDown, location: .zero, modifierFlags: [], timestamp: 0,
                                    windowNumber: pagingPin.panel.windowNumber, context: nil, characters: "\u{1b}",
                                    charactersIgnoringModifiers: "\u{1b}", isARepeat: true, keyCode: UInt16(kVK_Escape))!
    try requireAnnotation(pagingPin.handleKeyDown(repeated) && pagingPin.img.raw.px[0] == source.raw.px[0] &&
                          pagingPin.handleKeyDown(qualityKey(pagingPin.panel, kVK_Escape)) &&
                          pagingPin.handleKeyDown(repeated) && pagingPin.img === secondImage && !pagingPin.isClosed,
                          "P0-1 repeat neither restores the page nor closes the restored pin")
    print("S9B3 P0-1 hover_passthrough=1 hover_restore=1 repeat_closed=0 top_left_fixed=1")

    func restoreClosed() async throws -> PinWindowController {
        let pin = await withCheckedContinuation { continuation in
            recall.restoreLastClosed(into: manager) { continuation.resume(returning: $0) }
        }
        guard let pin else { throw AnnotationFailure(check: "restore last closed pin") }
        return pin
    }
    thumbnail.toggleThumbnail()
    try requireAnnotation(thumbnail.isCollapsed && thumbnail.imageFrame.size == CGSize(width: 96, height: 96),
                          "close collapsed thumbnail")
    thumbnail.closePin()
    await recall.drain()
    let reopened = try await restoreClosed()
    try requireAnnotation(!reopened.isCollapsed && reopened.imageFrame == expanded && reopened.zoom == 0.75,
                          "P1-1 restore expanded geometry after closing thumbnail")
    print("S9B3 P1-1 thumbnail=96x96 restored=\(reopened.imageFrame.size) zoom=\(reopened.zoom)")
    try await pageBack(reopened)
    try requireAnnotation(reopened.sourceText == "closed source" &&
                          reopened.handleKeyDown(qualityKey(reopened.panel, kVK_Escape)) &&
                          reopened.recallGroup == .closed && reopened.imageFrame == expanded,
                          "P1-3 Escape restores the closed group")
    try await pageBack(reopened)
    try requireAnnotation(reopened.sourceText == "closed source", "P1-3 paging again stays in closed history")
    print("S9B3 P1-3 restored_group=closed second_page=closed")
    reopened.closePin(preservingEdits: false)
    let restored = try await restoreClosed()
    try requireAnnotation(restored.recallID == closed && restored.sourceText == "closed source" && restored.zoom == 0.5 &&
                          restored.imageFrame.origin == frame.origin, "restore closed pin in place with original text and zoom")
    restored.closePin(preservingEdits: false)
    pagingPin.panel.makeKeyAndOrderFront(nil)
    try await pageBack(pagingPin)
    pagingPin.applyTransform(.horizontal)
    pagingPin.closePin()
    let flipped = try await restoreClosed()
    try requireAnnotation(flipped.img.raw.px[0] == source.raw.px[3] && flipped.img.raw.px[3] == source.raw.px[0],
                          "P1-2 close retains the horizontally flipped page")
    flipped.closePin(preservingEdits: false)
    print("S9B3 P1-2 horizontal_flip_restored=1")
    var lastCapture: UInt64 = 0
    for _ in 0..<22 {
        lastCapture = recall.record(source, colorSpace: colorSpace, frame: frame, originScale: 1, zoom: 1,
                                    sourceText: nil, group: .capture)!
    }
    await recall.drain()
    let afterCapacity = await withCheckedContinuation { continuation in
        recall.adjacent(to: lastCapture, older: true) { continuation.resume(returning: $0) }
    }
    try requireAnnotation(recall.count == 24 && afterCapacity?.ordinal == firstCaptureOrdinal + 22 &&
                          afterCapacity?.total == firstCaptureOrdinal + 23,
                          "recall caps at 24 without reusing group ordinals")
    let allDescriptors = await recall.descriptors()
    recall.finish()
    await recall.drain()
    let closedDescriptors = allDescriptors.allSatisfy { fcntl($0, F_GETFD) == -1 }
    for index in 0..<11 {
        let shifted = selection.offsetBy(dx: CGFloat(index), dy: CGFloat(index))
        let item = OverlayHistoryStore.scene(selection: shifted, scale: 1, annotations: [], snapshots: [snapshot])!
        history.record(snapshots: [snapshot], scene: item, savePath: directory.path)
    }
    let retained = await withCheckedContinuation { continuation in
        history.newestIDs(savePath: directory.path) { continuation.resume(returning: $0) }
    }
    try requireAnnotation(retained.count == 10, "capture history retains ten entries")
    history.clear(savePath: directory.path)
    let afterClear = await withCheckedContinuation { continuation in
        history.newestIDs(savePath: directory.path) { continuation.resume(returning: $0) }
    }
    try requireAnnotation(afterClear.isEmpty &&
                          FileManager.default.fileExists(atPath: directory.appendingPathComponent("History").path),
                          "clear removes only owned files and retains the History directory")
    try requireAnnotation(recall.count == 0 && recall.openTemporaryFiles == 0 && recall.memoryByteUsage == 0 &&
                          recall.diskByteUsage == 0 && closedDescriptors,
                          "paired fclose closes descriptors and releases session budgets")
    print("S9B3 capture_history=1 pack/unpack=screen+selection+annotations topology_skip=1 recall=24 memory=64MiB disk=1GiB tmpfile=unlinked+CLOEXEC source_skip=1 closed_restore=1 fclose=fd_invalid+budgets_zero")
}
#endif
