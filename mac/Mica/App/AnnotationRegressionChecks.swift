#if MICA_SELF_TEST
import AppKit
import Carbon
import IOSurface
import MicaCore

@MainActor func checkAnnotationAllocation() throws {
    var failGrowth = false
    var failText = false
    let item = OwnedAnno(grow: { failGrowth ? nil : mem_grow($0, $1) },
                         duplicate: { failText ? nil : u16_dup($0, $1) })
    item.raw.tool = T_TEXT
    item.raw.size = 20
    let origin = POINT(x: 20, y: 30)
    try requireAnnotation(item.setText("保留😀") && item.appendPoint(origin), "allocation setup")
    let old = item.raw
    failGrowth = true
    let large = [POINT](repeating: POINT(), count: Int(old.cap) + 1)
    try requireAnnotation(!item.setPoints(large) && item.raw.pt == old.pt && item.raw.cap == old.cap &&
                          item.raw.npt == 1 && item.raw.pt[0].x == origin.x && item.clone() == nil, "point growth failed")
    failGrowth = false
    failText = true
    try requireAnnotation(!item.setText("新") && item.raw.text == old.text && item.raw.ntext == old.ntext &&
                          item.text == "保留😀" && item.clone() == nil &&
                          AnnotationHistory([item], selection: .zero) == nil, "UTF-16 allocation failed")
    failText = false
    let editor = AnnotationSession(baseImg: OwnedImg(width: 200, height: 100)!,
                                   colorSpace: CGColorSpace(name: CGColorSpace.sRGB)!, scale: 1,
                                   annotations: [item, item], isPictureMode: false)!
    defer { editor.teardown() }
    editor.undo()
    let driver = EditCheck(panel: OverlayPanel(), editor: editor, origin: .zero, desktop: false)
    let point = CGPoint(x: 24, y: 36)
    driver.drag(point, point)
    guard let selected = editor.selected else { throw AnnotationFailure(check: "allocation selection") }
    let pixels = driver.pixels()
    failText = true
    editor.changeStyle { $0.color = 0xff0000 }
    try driver.key(kVK_RightArrow)
    driver.drag(point, CGPoint(x: 90, y: 40))
    driver.mouse(.leftMouseDown, point, clicks: 2)
    try requireAnnotation(!editor.isDrawing && !editor.isEditingText && editor.selected === selected &&
                          selected.raw.pt[0].x == origin.x && selected.raw.color == 0 && selected.text == item.text &&
                          editor.history.canRedo && driver.pixels() == pixels, "edit on failed snapshot")
    editor.undo()
    try requireAnnotation(!editor.history.canUndo && !editor.hasMarks, "failed edit recorded")
    editor.redo()
    editor.redo()
    try requireAnnotation(editor.history.annotations.count == 2, "original redo stack")
    print("PASS failed mem_grow/u16_dup retain storage, clone failure cancels style/nudge/drag/reopen, undo/redo intact")
}

extension EditCheck {
    func checkHandleClip(clipped: Bool) throws {
        let full = editor.history.selection
        let narrow = CGRect(origin: full.origin, size: CGSize(width: 160, height: full.height))
        editor.selectTool(T_RECT)
        drag(CGPoint(x: 50, y: 50), CGPoint(x: 230, y: 150))
        let original = pixels()
        let rect = editor.history.annotations[0]
        editor.setSelection(narrow, final: true)
        panel.canvas.mount(editor, rect: narrow, controls: true, safeTop: 0)
        defer { panel.canvas.unmount() }
        let left = CGPoint(x: 50, y: 100)
        drag(left, left)
        let right = try handle(4)
        let layer = panel.canvas.annotationLayer!
        let dots = (layer.sublayers!.last as! CAShapeLayer).path!
        try requireAnnotation(layer.masksToBounds == clipped && dots.contains(left) &&
                              dots.contains(right) != clipped, "handle decoration")
        let cursor = editor.cursor(at: right, flags: [], edges: [])
        try requireAnnotation((cursor === NSCursor.crosshair) == clipped, "outside cursor")
        drag(right, CGPoint(x: 205, y: 100))
        if !clipped {
            try requireAnnotation(rect.raw.pt[1].x == 204, "unclipped drag")
            return
        }
        try requireAnnotation(rect.raw.pt[1].x == 230, "outside drag")
        let tester = editor.tester
        var clip = editor.selectionRect
        clip.right = Int32(right.x)
        try requireAnnotation(tester.handle(rect.raw, at: POINT(x: clip.right - 1, y: 100), clip: clip) == nil,
                              "hidden handle overlaps clip")
        clip.left = 50
        try requireAnnotation(tester.handle(rect.raw, at: POINT(x: 49, y: 100), clip: clip) == nil,
                              "outside start overlaps visible handle")
        editor.setSelection(full, final: true)
        try requireAnnotation(pixels() == original, "shrink/expand geometry")
        editor.setSelection(narrow, final: true)
        drag(left, left)
        drag(left, CGPoint(x: 65, y: 100))
        try requireAnnotation(rect.raw.pt[0].x == 65 && rect.raw.pt[1].x == 230, "visible handle")
    }

    func checkTextSamplingAndLines(_ overlay: OverlaySessionController) throws {
        let config = AnnotationConfig.shared
        config.numberStyle = NUM_STYLE_OUTLINE
        config.textStyle = 0
        let point = CGPoint(x: 70, y: 65)
        func start(_ tool: Int32) throws -> AnnotationTextEditor {
            editor.selectTool(tool)
            editor.setColor(0xef4444)
            drag(point, point)
            guard let view = editor.textEditor else { throw AnnotationFailure(check: "start tool \(tool)") }
            return view
        }
        func escape() {
            NSApp.sendEvent(NSEvent.keyEvent(with: .keyDown, location: .zero, modifierFlags: [], timestamp: 0,
                                             windowNumber: panel.windowNumber, context: nil, characters: "\u{1b}",
                                             charactersIgnoringModifiers: "\u{1b}", isARepeat: false,
                                             keyCode: UInt16(kVK_Escape))!)
        }
        for tool in [T_TEXT, T_NUMBER] {
            for cancel in [true, false] {
                let view = try start(tool)
                view.insertText("你好", replacementRange: view.selectedRange())
                view.setMarkedText("ni", selectedRange: NSRange(location: 2, length: 0),
                                   replacementRange: view.selectedRange())
                try property("COLOR_SAMPLE")
                try requireAnnotation(view.hasMarkedText() && !overlay.isSampling, "sampling during composition")
                view.cancelOperation(nil)
                try property("COLOR_SAMPLE")
                try requireAnnotation(overlay.isSampling && view.isHidden, "sampler open")
                if cancel { escape() }
                if !cancel {
                    func sampleEvent(_ type: NSEvent.EventType) -> NSEvent {
                        NSEvent.mouseEvent(with: type, location: CGPoint(x: 200, y: 200), modifierFlags: [], timestamp: 0,
                                          windowNumber: 0, context: nil, eventNumber: 0, clickCount: 1, pressure: 1)!
                    }
                    overlay.down(sampleEvent(.leftMouseDown))
                    try requireAnnotation(overlay.isSampling && editor.toolbar.isHidden, "drag sampling")
                    overlay.up(sampleEvent(.leftMouseUp))
                }
                try requireAnnotation(!overlay.isSampling && !view.isHidden && panel.firstResponder === view &&
                                      !overlay.hasActiveEscapeHotKey && view.item.raw.color == (cancel ? 0xef4444 : 0xffffff),
                                      "sampler focus tool=\(tool) cancel=\(cancel)")
                (panel.firstResponder as? NSTextView)?.insertText("!", replacementRange: view.selectedRange())
                escape()
                try requireAnnotation(!editor.isEditingText && overlay.hasActiveEscapeHotKey &&
                                      editor.history.annotations.count == 1 && editor.history.annotations[0].text == "你好!",
                                      "sampler Esc tool=\(tool) cancel=\(cancel)")
                editor.undo()
            }
            print("PASS \(Int(editor.scale))x tool=\(tool) marked guard, cancel/pick → focus, input, one Esc commit, Carbon restored")

            for rows in [["A", "B"], ["A", "", "B", ""]] {
                var reference: Data?
                for separator in ["\n", "\r", "\r\n", "\u{2028}", "\u{2029}"] {
                    let view = try start(tool)
                    let input = rows.joined(separator: separator)
                    view.insertText(input, replacementRange: view.selectedRange())
                    let manager = view.layoutManager!
                    manager.ensureLayout(for: view.textContainer!)
                    var baselines = [CGFloat]()
                    manager.enumerateLineFragments(forGlyphRange: NSRange(location: 0, length: manager.numberOfGlyphs)) {
                        rect, _, _, range, _ in
                        baselines.append((rect.minY + manager.location(forGlyphAt: range.location).y) * editor.scale)
                    }
                    let height = view.frame.height * editor.scale
                    let lineCount = baselines.count + (manager.extraLineFragmentRect.isEmpty ? 0 : 1)
                    guard editor.commitTextEdit(), let item = editor.history.annotations.first else {
                        throw AnnotationFailure(check: "commit multiline")
                    }
                    let layout = AnnotationTextRenderer(item)
                    let matches = baselines.enumerated().allSatisfy { row, baseline in
                        abs(baseline - CGFloat(row) * layout.lineHeightPx - layout.ascentPx) <= 0.5
                    }
                    let output = pixels()
                    if reference == nil { reference = output }
                    try requireAnnotation(item.text.utf16.elementsEqual(input.utf16) && lineCount == rows.count &&
                                          height == layout.heightPx && height == CGFloat(rows.count) * layout.lineHeightPx &&
                                          matches && output == reference,
                                          "tool=\(tool) input=\(Array(input.utf16)) lines=\(lineCount) baselines=\(baselines) height=\(height)")
                    editor.undo()
                }
            }
            print("PASS \(Int(editor.scale))x tool=\(tool) LF/CR/CRLF/LS/PS, empty and trailing rows, UTF-16, height, baselines and exported pixels")
        }
    }
}

@MainActor func checkCopyOnSelect(directory: URL) throws {
    let config = AnnotationConfig.shared
    let defaults = AppConfig.shared.defaults
    defaults.set(true, forKey: "also_save")
    config.beautifyPreset = Int32(BEAUTIFY_BG_TRANSPARENT)
    config.beautifyFrame = Int32(BEAUTIFY_FRAME_MACOS)
    defer {
        config.resetBeautifyDefaults()
        defaults.removeObject(forKey: "also_save")
    }
    let space = CGColorSpace(name: CGColorSpace.displayP3)!
    let geometry = DisplayGeometry(primaryHeight: 700)
    let frame = CGRect(x: -12000, y: -12000, width: 1024, height: 700)
    for scale in [1, 2] {
        let source = OwnedImg(width: 1024 * scale, height: 700 * scale)!
        for i in 0..<(1024 * 700 * scale * scale) {
            source.raw.px[i] = 0xff000000 | UInt32(i &* 19 & 0xffffff)
        }
        let snapshot = DisplaySnapshot(displayID: 1, appKitFrame: frame, quartzFrame: geometry.toQuartz(frame),
                                       safeTopInset: 0, scale: CGFloat(scale), colorSpace: .displayP3,
                                       cgImage: MicaSurface.makeCGImage(from: source, colorSpace: space)!)
        for enabled in [false, true] {
            config.beautifyEnabled = enabled
            var reference: Data?
            for mode in [OverlayMode.selection, .copyOnSelect] {
                let overlay = OverlaySessionController()
                let board = NSPasteboard.withUniqueName()
                defer { board.releaseGlobally() }
                overlay.pasteboard = board
                var saved = [CGImage]()
                overlay.onAutoSave = { image, _ in saved.append(image) }
                var created = 0
                overlay.makeEditor = { image, colorSpace, scale, snapshot in
                    created += 1
                    return AnnotationSession(baseImg: image, colorSpace: colorSpace, scale: scale,
                                             annotations: [], isPictureMode: false, toolbarSnapshot: snapshot)
                }
                overlay.begin(geometry: geometry, desktop: snapshot.quartzFrame, mode: mode)
                overlay.present(snapshot)
                let panel = NSApp.windows.compactMap { $0 as? OverlayPanel }.first { $0.canvas.session === overlay }!
                func event(_ type: NSEvent.EventType) -> NSEvent {
                    let location = type == .leftMouseDown ? CGPoint(x: 60, y: 630) : CGPoint(x: 580, y: 360)
                    return NSEvent.mouseEvent(with: type, location: location, modifierFlags: [], timestamp: 0,
                                              windowNumber: panel.windowNumber, context: nil,
                                              eventNumber: 0, clickCount: 1, pressure: 1)!
                }
                overlay.down(event(.leftMouseDown))
                overlay.move(event(.leftMouseDragged))
                overlay.up(event(.leftMouseUp))
                if mode == .selection { overlay.copyImage() }
                guard saved.count == 1, let image = saved.first, let png = board.data(forType: .png),
                      let tiff = board.data(forType: .tiff), let rep = NSBitmapImageRep(data: tiff) else {
                    throw AnnotationFailure(check: "copy and auto-save \(mode)")
                }
                let url = directory.appendingPathComponent("auto.png")
                try MicaSurface.writeImage(image, format: .png, to: url)
                let file = try Data(contentsOf: url)
                if reference == nil { reference = png }
                let size = CGSize(width: CGFloat(image.width) / CGFloat(scale), height: CGFloat(image.height) / CGFloat(scale))
                let framed = image.width > 520 * scale && image.height > 270 * scale && image.alphaInfo == .first
                let raw = image.width == 520 * scale && image.height == 270 * scale
                try requireAnnotation(created == (mode == .selection ? 1 : 0) && !panel.isVisible &&
                                      image.colorSpace == space && (enabled ? framed : raw) && png == file &&
                                      png == reference && abs(rep.size.width - size.width) < 0.1 &&
                                      abs(rep.size.height - size.height) < 0.1,
                                      "copy \(mode) \(scale)x \(enabled) \(image.width)x\(image.height) \(rep.size) vs \(size)")
                if mode == .copyOnSelect {
                    print("PASS \(scale)x beautify=\(enabled) selection/copyOnSelect \(image.width)x\(image.height) P3 clipboard + auto-save PNG identical, TIFF scale, no editor")
                }
            }
        }
    }
}

@MainActor func checkBrushWrite(_ editor: AnnotationSession, at point: CGPoint, base: OwnedImg) throws {
    let pixel = POINT(x: Int32(point.x * editor.scale), y: Int32(point.y * editor.scale))
    let dirty = editor.lastDirtyRect
    try requireAnnotation(dirty.contains(pixel) && dirty.left >= 0 && dirty.top >= 0 &&
                          dirty.right <= base.raw.w && dirty.bottom <= base.raw.h, "invalid brush damage")
    var changed = false
    let locked = DrawQueue.sync {
        MicaSurface.withLockedSurf(surface: editor.ioSurface!, clip: dirty) { surf in
            let index = Int(pixel.y * base.raw.w + pixel.x)
            changed = surf_at(&surf, pixel.x, pixel.y).pointee != base.raw.px[index]
        }
    }
    try requireAnnotation(locked && changed, "missing brush write at \(point)")
}

func checkPreviewPixels(_ surface: IOSurface, width: Int, height: Int, saved: OwnedImg,
                        copied: OwnedImg) throws -> (compared: Int, diff: Int) {
    try requireAnnotation(IOSurfaceGetWidth(surface) == width && IOSurfaceGetHeight(surface) == height &&
                          saved.raw.w == width && saved.raw.h == height && copied.raw.w == width && copied.raw.h == height,
                          "preview and output dimensions")
    let clip = RECT(left: 0, top: 0, right: Int32(width), bottom: Int32(height))
    var compared = 0
    var diff = 0
    let locked = DrawQueue.sync {
        MicaSurface.withLockedSurf(surface: surface, clip: clip) { surf in
            for y in 0..<height {
                let row = surf.px + y * Int(surf.stride)
                for x in 0..<width {
                    let index = y * width + x
                    if row[x] != saved.raw.px[index] || row[x] != copied.raw.px[index] { diff += 1 }
                    compared += 1
                }
            }
        }
    }
    try requireAnnotation(locked && compared == width * height && compared > 0 && diff == 0,
                          "preview lock=\(locked) compared=\(compared) diff=\(diff)")
    return (compared, diff)
}
#endif
