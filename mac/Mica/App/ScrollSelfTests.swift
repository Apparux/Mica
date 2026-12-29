import AppKit
import MicaCore

private func panelFixture() -> CGImage {
    let image = OwnedImg(width: 900, height: 600)!
    DrawQueue.sync {
        image.withSurf { surface in
            let bounds = surface.clip
            d_fill(&surface, bounds, 0xF3F4F6)
            d_fill(&surface, RECT(left: 0, top: 0, right: 220, bottom: 600), 0x1F2937)
            for i: Int32 in 0..<6 {
                let x = 250 + i % 2 * 320, y = 40 + i / 2 * 180
                let card = RECT(left: x, top: y, right: x + 300, bottom: y + 160)
                d_fill(&surface, card, 0xFFFFFF)
                d_frame(&surface, card, 1, 0xC0C4CC)
                for k: Int32 in 0..<3 {
                    let top = y + 20 + k * 40
                    d_frame(&surface, RECT(left: x + 20, top: top, right: x + 280, bottom: top + 28), 1, 0x9098A8)
                }
            }
            d_disc(&surface, 400, 480, 20, 0x1F6FE0, 255)
        }
    }
    return MicaSurface.makeCGImage(from: image, colorSpace: CGColorSpace(name: CGColorSpace.displayP3)!)!
}

@MainActor func checkS5A(suite: String) async throws {
    let config = AppConfig.shared
    let defaults = config.defaults
    let saved = defaults.persistentDomain(forName: suite)
    defer {
        defaults.setPersistentDomain(saved ?? [:], forName: suite)
        L10n.reload()
    }
    let frame = CGRect(x: -450, y: 0, width: 450, height: 300)
    let image = panelFixture()
    let screen = DisplaySnapshot(displayID: 1, appKitFrame: frame, quartzFrame: frame, safeTopInset: 0,
                                 scale: 2, colorSpace: .displayP3, cgImage: image)
    let detector = OverlayPanelDetector(frame: frame, scale: 2)
    let list = detector.detect(image)!
    let cut = CGRect(x: -250, y: 222, width: 40, height: 36)
    try requireAnnotation(list.boxes.count >= 6 && detector.cuts(cut, covers: []) == true &&
                          detector.cuts(cut, covers: [cut]) == false, "panels, border cuts and occlusion")
    detector.stop()
    try requireAnnotation(detector.cuts(cut, covers: []) == nil && detector.detect(image) == nil, "read after stop")
    for _ in 0..<8 {
        let reader = OverlayPanelDetector(frame: frame, scale: 2)
        let background = Task.detached { reader.detect(image) }
        await Task.yield()
        reader.stop()
        _ = await background.value
        try requireAnnotation(reader.cuts(cut, covers: []) == nil, "concurrent detector shutdown")
    }
    let area = CGRect(x: -340, y: 10, width: 335, height: 280)
    let window = WindowCandidate(windowID: 1, ownerPID: 1, ownerName: "", title: "", quartzBounds: area)
    let point = CGPoint(x: -280, y: 36)
    let leaf = CGRect(x: -300, y: 30, width: 40, height: 12)
    let group = leaf.insetBy(dx: -8, dy: -6)
    let card = group.insetBy(dx: -18, dy: -6)
    var chain = OverlaySnapSession.mergeRects([card, leaf, leaf.offsetBy(dx: 5, dy: 0), leaf],
                                               window: area, display: frame, scale: 2)
    let additions = OverlayPanelDetector.Panels(boxes: [leaf.insetBy(dx: -2, dy: -2), group,
                                                       group.insetBy(dx: -8, dy: -3)], groupStart: 1, rowStart: 2)
    OverlaySnapSession.mergePanels(additions, into: &chain, window: area, point: point, scale: 2)
    try requireAnnotation(chain == [leaf, group, card, area, frame], "nested chain, 4px duplicate, group before row")
    let snap = OverlaySnapSession(desktop: frame, windows: [window], mode: .elements, accessibilityGranted: false)
    defer { snap.stop() }
    try requireAnnotation(!snap.usesAX && snap.highlight(at: point, on: screen) == area, "no AX, first window")
    try requireAnnotation(!snap.scroll(23, precise: true, momentum: false) &&
                          snap.scroll(1, precise: true, momentum: false) &&
                          !snap.scroll(-45, precise: true, momentum: true), "24pt trackpad threshold and momentum")
    snap.add(screen)
    let end = ContinuousClock.now + .seconds(2)
    while snap.detectedScreens == 0 && .now < end { try await Task.sleep(for: .milliseconds(5)) }
    try requireAnnotation(snap.highlight(at: point, on: screen) == frame && snap.chain.count >= 3, "late panel anchor")
    try requireAnnotation(snap.scroll(-1, precise: false, momentum: false) &&
                          snap.highlight(at: point, on: screen) == area && snap.queryRect(at: point, clip: area) != area,
                          "wheel and quick mark")
    var samples = [Double]()
    for i in 0..<200 {
        let p = CGPoint(x: -305 + CGFloat(i % 100), y: i % 2 == 0 ? 36 : 56)
        let start = DispatchTime.now().uptimeNanoseconds
        _ = snap.highlight(at: p, on: screen)
        samples.append(Double(DispatchTime.now().uptimeNanoseconds - start) / 1e6)
    }
    let p95 = samples.sorted()[189]
    try requireAnnotation(p95 < 1, "snap P95 \(p95)")
    let only = OverlaySnapSession(desktop: frame, windows: [window], mode: .windows, accessibilityGranted: true)
    only.add(screen)
    try requireAnnotation(!only.usesAX && only.highlight(at: point, on: screen) == area && only.chain.count == 2,
                          "windows only")
    only.stop()
    let settings = SettingsWindowController()
    defer { settings.close() }
    let windowView = settings.window!
    for language in L10n.languages {
        config.lang = language
        for tab in SettingsWindowController.Tab.allCases {
            settings.select(tab)
            windowView.layoutIfNeeded()
            var edge: CGFloat = 60
            for button in settings.tabButtons {
                let rect = button.convert(button.bounds, to: nil)
                let width = (button.title as NSString).size(withAttributes: [.font: button.font!]).width
                try requireAnnotation(rect.minX >= edge && rect.maxX <= windowView.frame.width - 8 && rect.width >= width,
                                      "tab clipping \(language) \(button.title)")
                edge = rect.maxX
            }
            guard let page = windowView.contentView as? CaptureSettingsView else { continue }
            let menu = page.detect
            let text = (menu.title as NSString).size(withAttributes: [.font: menu.font!]).width
            try requireAnnotation(menu.title == L10n.tr("C_DETECT_ELEMENTS") && menu.bounds.width >= text + 18,
                                  "detect menu \(language) \(menu.bounds.width) needs \(text + 18)")
            menu.selectItem(at: 1)
            try press(menu)
            try requireAnnotation(CaptureDetectMode.current == .windows, "detect windows")
            page.resetPage()
            try requireAnnotation(CaptureDetectMode.current == .elements && menu.indexOfSelectedItem == 0, "detect reset")
        }
    }
    print(String(format: "S5A panels=%d cuts=PASS lock=PASS noAX=PASS queries=200 P95=%.6fms tabs=7x8", list.boxes.count, p95))
}

private struct ScrollFixture {
    let request: ScrollCaptureRequest
    let engine: ScrollStitchEngine
    let page: OwnedImg
    let across: Bool
    let fixed: Bool
    let window: WindowCandidate

    init(across: Bool = false, fixed: Bool = false, small: Bool = false, distance: Int = 960) throws {
        let frame = CGRect(x: 0, y: 0, width: 900, height: 600)
        let region = small ? CGRect(x: 360, y: 260, width: 128, height: 64) :
            CGRect(x: 200, y: 140, width: 480, height: 320)
        let screen = DisplaySnapshot(displayID: 1, appKitFrame: frame, quartzFrame: frame, safeTopInset: 0,
                                     scale: 1, colorSpace: nil, cgImage: panelFixture())
        let window = WindowCandidate(windowID: 7, ownerPID: 1, ownerName: "Fixture", title: "",
                                     quartzBounds: small ? frame : region)
        self.window = window
        request = ScrollCaptureRequest(selection: region, screens: [screen], windows: [window],
                                       geometry: DisplayGeometry(primaryHeight: 600), hand: .zero)!
        self.across = across
        self.fixed = fixed
        engine = ScrollStitchEngine(request: request, work: frame, bar: .zero, windows: { [window] })
        try engine.open()
        let source = engine.source
        let w = Int(source.right - source.left) + (across ? distance : 0) + 7
        let h = Int(source.bottom - source.top) + (across ? 0 : distance)
        page = OwnedImg(width: w, height: h)!
        var seed: UInt32 = 0x9945AC
        for i in 0..<(w * h) {
            seed ^= seed << 13
            seed ^= seed >> 17
            seed ^= seed << 5
            page.raw.px[i] = seed | 0xFF000000
        }
    }

    @discardableResult func show(_ offset: Int) -> Bool {
        let source = engine.source
        let w = Int(source.right - source.left), h = Int(source.bottom - source.top)
        let stride = Int(page.raw.w)
        let start = page.raw.px + (across ? offset : offset * stride)
        if !fixed { return engine.ingest(start, width: w, height: h, pitch: stride * 4) }
        let image = OwnedImg(width: w, height: h)!
        for row in 0..<h {
            let y = row < 24 ? row : row >= h - 20 ? Int(page.raw.h) - h + row : offset + row
            memcpy(image.raw.px + row * w, page.raw.px + y * stride, w * 4)
        }
        return engine.ingest(image.raw.px, width: w, height: h, pitch: w * 4)
    }

    func verify(_ result: MmapImageBuffer, at offset: Int, name: String) throws {
        let region = request.pixels, source = engine.source
        let w = Int(region.right - region.left) + (across ? offset : 0)
        let h = Int(region.bottom - region.top) + (across ? 0 : offset)
        try requireAnnotation(result.width == w && result.height == h, "\(name) \(result.width)x\(result.height) expected \(w)x\(h)")
        let expected = OwnedImg(width: w, height: h)!
        let base = page.raw.px + Int(region.top - source.top) * Int(page.raw.w) + Int(region.left - source.left)
        for y in 0..<h { memcpy(expected.raw.px + y * w, base + y * Int(page.raw.w), w * 4) }
        let actual = try result.owned()
        let hash = fnv1a64(actual)
        try requireAnnotation(hash == fnv1a64(expected) && memcmp(actual.raw.px, expected.raw.px, w * h * 4) == 0,
                              "\(name) pixels head=\(scroll_state.head_est) foot=\(scroll_state.foot_est)")
        print("PASS \(name) \(w)x\(h) FNV-1a=\(String(hash, radix: 16)) diff=0")
    }
}

private func checkScrollAuto() throws {
    let test = try ScrollFixture()
    let engine = test.engine
    defer { engine.release() }
    test.show(0)
    try requireAnnotation(engine.autoScroll(authorized: false, sideways: false) == .permissionRequired &&
                          test.show(80) && scroll_state.pos == 80, "no AX manual continuation")
    try requireAnnotation(engine.autoScroll(authorized: true, sideways: false) == .started &&
                          engine.pauseAuto() && !engine.pauseAuto(), "Esc pauses once then permits exit")
    var driver = ScrollAutoDriver(region: test.request.selection)
    let window = test.window, point = CGPoint(x: 350, y: 240)
    try requireAnnotation(driver.start(authorized: true, sideways: false, windows: [window]) == .started &&
                          driver.run.ways == 1, "one wheel path")
    typealias Input = ScrollAutoDriver.Input
    var sent = 0
    for blocked in [Input(windows: [window], cursor: point, flags: .maskShift, buttons: 0),
                    Input(windows: [window], cursor: point, flags: [], buttons: 1),
                    Input(windows: [window], cursor: .zero, flags: [], buttons: 0)] {
        driver.step(now: 0, changed: false, input: { blocked }, send: { _ in sent += 1 })
        try requireAnnotation(sent == 0 && driver.wantMouse && driver.run.turns == 0, "input delay")
    }
    let input = Input(windows: [window], cursor: point, flags: [], buttons: 0)
    var position = 80
    for tick in 1...100 where driver.run.on {
        let before = position
        driver.step(now: UInt32(tick * 100), changed: test.show(position), input: { input }) { event in
            sent += 1
            position = min(960, position - Int(event.getIntegerValueField(.scrollWheelEventPointDeltaAxis1)))
        }
        if tick == 1 { try requireAnnotation(position == before + 80, "120 units to 80 px") }
    }
    try requireAnnotation(driver.run.stop == SCROLL_STOP_END && scroll_state.pos == 960, "auto end \(position)")
    let side = ScrollAutoDriver.wheel(ScrollTurn(delta: 120, across: true, way: 0))!
    try requireAnnotation(side.getIntegerValueField(.scrollWheelEventPointDeltaAxis2) == -80 &&
                          side.getIntegerValueField(.scrollWheelEventPointDeltaAxis1) == 0, "horizontal wheel")
    _ = driver.start(authorized: true, sideways: false, windows: [window])
    let covered = WindowCandidate(windowID: 9, ownerPID: 2, ownerName: "", title: "", quartzBounds: window.quartzBounds)
    driver.step(now: 15000, changed: false, input: {
        Input(windows: [covered, window], cursor: point, flags: [], buttons: 0)
    }, send: { _ in preconditionFailure("covered") })
    try requireAnnotation(!driver.run.on && driver.warning == "MAC_LONG_TARGET", "target occluded")

    let region = test.request.selection
    let occlusionPoint = CGPoint(x: region.midX, y: region.midY)
    let targetBounds = region.insetBy(dx: -100, dy: -80)
    let wideTarget = WindowCandidate(windowID: 8, ownerPID: 1, ownerName: "Fixture", title: "",
                                     quartzBounds: targetBounds)
    let outsideRegion = WindowCandidate(windowID: 10, ownerPID: 2, ownerName: "Overlay", title: "",
                                        quartzBounds: CGRect(x: region.maxX + 20,
                                                             y: region.minY,
                                                             width: 40, height: 40))
    var outsideDriver = ScrollAutoDriver(region: region)
    try requireAnnotation(outsideDriver.start(authorized: true, sideways: false, windows: [wideTarget]) == .started,
                          "wide target start")
    var outsideSent = 0
    outsideDriver.step(now: 15000, changed: false, input: {
        Input(windows: [outsideRegion, wideTarget], cursor: occlusionPoint, flags: [], buttons: 0)
    }, send: { _ in outsideSent += 1 })
    try requireAnnotation(outsideSent == 1 && outsideDriver.run.on && outsideDriver.warning == nil,
                          "occlusion outside selection sends wheel \(outsideSent) \(outsideDriver.status ?? "nil")")
    let insideRegion = WindowCandidate(windowID: 11, ownerPID: 2, ownerName: "Overlay", title: "",
                                       quartzBounds: CGRect(x: occlusionPoint.x - 20, y: occlusionPoint.y - 20,
                                                            width: 40, height: 40))
    var insideDriver = ScrollAutoDriver(region: region)
    try requireAnnotation(insideDriver.start(authorized: true, sideways: false, windows: [wideTarget]) == .started,
                          "covered target restart")
    insideDriver.step(now: 15000, changed: false, input: {
        Input(windows: [insideRegion, wideTarget], cursor: occlusionPoint, flags: [], buttons: 0)
    }, send: { _ in preconditionFailure("covered selection") })
    try requireAnnotation(!insideDriver.run.on && insideDriver.warning == "MAC_LONG_TARGET",
                          "occlusion inside selection pauses")
    print("PASS ScrollAuto turns=\(sent) outside-selection=send inside-selection=stop bottom=960 modifier=defer mouse=defer AX=manual Esc=pause/exit")
}

@MainActor func checkS5B() throws {
    try ScrollQueue.shared.sync {
        let cases = [("vertical", [0, 96, 180, 300, 452]), ("horizontal", [0, 120, 235, 370, 500]),
                     ("inertia", [0, 1, 3, 7, 14, 28, 39, 48, 54, 58, 60, 61]),
                     ("fixed", [0, 86, 190, 287, 392]), ("small", [0, 144, 290, 424]),
                     ("rollback", [0, 112, 216, 330, 206, 96])]
        for (name, steps) in cases {
            let test = try ScrollFixture(across: name == "horizontal", fixed: name == "fixed",
                                         small: name == "small", distance: steps.max()!)
            defer { test.engine.release() }
            for step in steps { test.show(step) }
            let rows = scroll_state.rows
            guard let picture = test.engine.picture(detach: false) else { throw AnnotationFailure(check: name) }
            try test.verify(picture, at: steps.last!, name: name)
            try requireAnnotation(scroll_state.rows == rows && test.engine.locked &&
                                  test.engine.preview() != nil && scroll_state.trows <= rows * scroll_state.tw / scroll_state.w,
                                  "\(name) preview or resume")
        }
        try checkScrollAuto()
        try requireAnnotation(scroll_state.canvas == nil && scroll_state.thumb == nil &&
                              scroll_state.shot.px == nil && scroll_state.rows == 0, "teardown")
    }
    let bar = ScrollBarPanel(scale: 2, canEdit: true)
    defer { bar.close() }
    try requireAnnotation(bar.buttons.count == 8 && bar.buttons.allSatisfy { $0.toolTip?.isEmpty == false }, "bar actions")
    let left = CGRect(x: -900, y: 0, width: 900, height: 600), right = CGRect(x: 0, y: 0, width: 450, height: 300)
    let screens = [left, right].enumerated().map { id, rect in
        DisplaySnapshot(displayID: UInt32(id + 1), appKitFrame: rect, quartzFrame: rect, safeTopInset: 0,
                        scale: CGFloat(id + 1), colorSpace: nil, cgImage: panelFixture())
    }
    func request(_ rect: CGRect) -> ScrollCaptureRequest? {
        ScrollCaptureRequest(selection: rect, screens: screens, windows: [],
                             geometry: DisplayGeometry(primaryHeight: 600), hand: .zero)
    }
    let chosen = request(CGRect(x: -50, y: 20, width: 250, height: 140))!
    try requireAnnotation(chosen.displayID == 2 && chosen.scale == 2 && chosen.pixels.right == 400 &&
                          chosen.colorSpace.name == CGColorSpace.displayP3 &&
                          request(CGRect(x: 0, y: 0, width: 15, height: 80)) == nil, "cross-screen crop and minimum")
    print("S5B cases=6 diff=0 auto=PASS manual=PASS release=PASS")
}

private func longPicture(across: Bool) throws -> (ScrollCaptureRequest, MmapImageBuffer) {
    try ScrollQueue.shared.sync {
        let step = across ? 144 : 96
        let fixture = try ScrollFixture(across: across, distance: step * 30)
        defer { fixture.engine.release() }
        for frame in 0...30 { fixture.show(frame * step) }
        try requireAnnotation(fixture.engine.preview()?.faded == true && scroll_state.across == across, "10-screen thumb")
        guard let result = fixture.engine.picture(detach: true) else { throw AnnotationFailure(check: "detach") }
        let width = across ? 4800 : 480, height = across ? 320 : 3200
        try requireAnnotation(result.width == width && result.height == height, "10 screens \(result.width)x\(result.height)")
        let source = fixture.page.raw
        for y in 0..<height {
            try requireAnnotation(memcmp(result.pixels + y * width, source.px + y * Int(source.w), width * 4) == 0,
                                  "10-screen row \(y)")
        }
        return (fixture.request, result)
    }
}

@MainActor private func testCallbacks(_ board: NSPasteboard, end: @escaping () -> Void) -> ScrollSessionCallbacks {
    ScrollSessionCallbacks(pasteboard: board, makeOcrPanel: { OcrPanelController() },
                           onPin: { _, _, _, _, _, _ in preconditionFailure("unexpected pin") },
                           onSave: { _, _ in throw AnnotationFailure(check: "unexpected save") },
                           onAutoSave: { _, _ in preconditionFailure("unexpected save") },
                           onConfirmExit: { false }, showToast: { print("Scroll error \($0) at \($1)") }, onEnd: end)
}

@MainActor private func cropAndPaint(_ canvas: ScrollEditCanvasView) throws {
    let full = canvas.crop
    canvas.setFrameSize(CGSize(width: 1080, height: 710))
    canvas.zoom(to: 0.2, at: .zero)
    canvas.startCrop()
    let rect = canvas.viewRect(full)
    canvas.begin(at: rect.origin)
    canvas.drag(to: CGPoint(x: rect.minX + 3, y: rect.minY + 4), end: true)
    canvas.begin(at: CGPoint(x: rect.maxX, y: rect.maxY))
    canvas.drag(to: CGPoint(x: rect.maxX - 6, y: rect.maxY - 7), end: true)
    try requireAnnotation(canvas.crop == full && !canvas.canUndo, "non-destructive preview")
    canvas.applyCrop()
    let crop = CGRect(x: 15, y: 20, width: full.width - 45, height: full.height - 55)
    try requireAnnotation(canvas.crop == crop && canvas.canUndo, "four edges \(canvas.crop)")
    canvas.select(.mosaicBrush)
    let region = canvas.viewRect(crop)
    canvas.begin(at: CGPoint(x: region.minX + 12, y: region.minY + 6))
    canvas.drag(to: CGPoint(x: region.minX + 15, y: region.minY + 40), end: true)
}

@MainActor func checkS5C() throws {
    let board = NSPasteboard.withUniqueName()
    defer { board.releaseGlobally() }
    var ended = false
    weak var owner: MmapImageBuffer?
    let editor = try autoreleasepool {
        let (request, picture) = try longPicture(across: false)
        owner = picture
        return ScrollEditWindowController(request: request, picture: picture, callbacks: testCallbacks(board) { ended = true })
    }
    let canvas = editor.canvas
    try requireAnnotation(owner != nil && canvas.viewport.height < canvas.crop.height, "mmap handoff")
    try cropAndPaint(canvas)
    let crop = canvas.crop
    let expected = try owner!.owned()
    let brush = [POINT(x: 75, y: 50), POINT(x: 90, y: 220)]
    let block = RECT(left: 135, top: 70, right: 246, bottom: 161)
    DrawQueue.sync {
        expected.withSurf { dst in
            var original = Surf(px: owner!.pixels, stride: dst.stride, ox: 0, oy: 0, clip: dst.clip)
            d_mosaic_brush(&dst, &original, brush, 2, 20)
        }
    }
    canvas.select(.mosaic)
    let origin = canvas.viewRect(crop).origin
    canvas.begin(at: CGPoint(x: origin.x + 24, y: origin.y + 10))
    canvas.drag(to: CGPoint(x: origin.x + 46, y: origin.y + 28), end: true)
    DrawQueue.sync {
        var destination = Surf(px: expected.raw.px, stride: expected.raw.w, ox: 0, oy: 0,
                               clip: RECT(left: 0, top: 0, right: expected.raw.w, bottom: expected.raw.h))
        var original = destination
        d_mosaic(&destination, &original, block, 10)
    }
    func compare(_ pixels: UnsafePointer<UInt32>, _ rect: CGRect, _ reference: UnsafePointer<UInt32>) throws {
        let x = Int(rect.minX), y = Int(rect.minY), w = Int(rect.width)
        for row in 0..<Int(rect.height) {
            try requireAnnotation(memcmp(pixels + row * w, reference + (row + y) * 480 + x, w * 4) == 0,
                                  "pixel mismatch row \(row) in \(rect)")
        }
    }
    let annotated = canvas.render(crop)!
    try compare(annotated.pixels, crop, expected.raw.px)
    for _ in 0..<3 { canvas.changeHistory(redo: false) }
    try requireAnnotation(canvas.crop.size == CGSize(width: 480, height: 3200) && !canvas.canUndo, "undo crop")
    let plain = canvas.render(canvas.crop)!
    try compare(plain.pixels, canvas.crop, owner!.pixels)
    for _ in 0..<3 { canvas.changeHistory(redo: true) }
    try requireAnnotation(canvas.crop == crop && !canvas.canRedo, "redo crop")
    canvas.setFrameSize(CGSize(width: 171, height: 97))
    canvas.zoom(to: 1, at: .zero)
    canvas.scroll(dx: -48, dy: -71)
    let slice = canvas.viewport
    let preview = canvas.render(slice)!
    try requireAnnotation(preview.width == 171 && preview.height == 97 && slice.minY > 20, "slice \(slice)")
    try compare(preview.pixels, slice, expected.raw.px)
    let anchor = CGPoint(x: 40, y: 30)
    let before = canvas.viewport
    canvas.zoom(to: 8, at: anchor)
    try requireAnnotation(canvas.zoom == 4 && canvas.viewport.minX == before.minX + 30, "cursor zoom")
    canvas.resetZoom()
    canvas.begin(at: .zero, middle: true)
    canvas.drag(to: CGPoint(x: 500, y: 500), end: true)
    try requireAnnotation(canvas.offset == .zero && canvas.zoom == 1, "middle pan and reset")
    for tool in ScrollEditTool.allCases where tool != .mosaic && tool != .mosaicBrush {
        canvas.select(tool)
        canvas.begin(at: CGPoint(x: 18, y: 21))
        if tool == .text {
            let text = canvas.subviews.compactMap { $0 as? NSTextView }.first!
            text.setMarkedText("拼", selectedRange: NSRange(location: 1, length: 0),
                               replacementRange: NSRange(location: NSNotFound, length: 0))
            try requireAnnotation(!canvas.finishText(commit: true), "IME guard")
            text.unmarkText()
            text.string = "长图\nMica"
            try requireAnnotation(canvas.finishText(commit: true), "text commit")
        }
        canvas.drag(to: CGPoint(x: 106, y: 72), shift: true, end: true)
        let tile = canvas.render(canvas.viewport)!
        let first = canvas.viewport
        try requireAnnotation(memcmp(tile.pixels, annotated.pixels, 4) == 0, "\(tool) outside")
        let whole = canvas.render(crop)!
        try requireAnnotation(memcmp(whole.pixels, annotated.pixels, whole.width * whole.height * 4) != 0, "\(tool) unchanged")
        for y in 0..<Int(first.height) {
            try requireAnnotation(memcmp(tile.pixels + y * tile.width, whole.pixels + y * whole.width, tile.width * 4) == 0,
                                  "\(tool) slice row \(y)")
        }
        canvas.changeHistory(redo: false)
    }
    try requireAnnotation(!editor.windowShouldClose(editor.window!), "decline discard")
    editor.perform(.copy)
    guard let data = board.data(forType: .png), let source = CGImageSourceCreateWithData(data as CFData, nil),
          let cg = CGImageSourceCreateImageAtIndex(source, 0, nil), let decoded = MicaSurface.copyToOwnedImg(cg)
    else { throw AnnotationFailure(check: "copy PNG") }
    try requireAnnotation(cg.width == Int(crop.width) && cg.height == Int(crop.height) &&
                          decoded.colorSpace.name == CGColorSpace.displayP3, "Display P3 PNG")
    try compare(decoded.img.raw.px, crop, expected.raw.px)
    try requireAnnotation(ended && owner == nil && canvas.render(crop) == nil, "close releases mmap")
    let (request, wide) = try longPicture(across: true)
    let horizontal = ScrollEditCanvasView(picture: wide, request: request)
    horizontal.setFrameSize(CGSize(width: 500, height: 400))
    horizontal.scroll(dx: 0, dy: -64)
    try requireAnnotation(horizontal.offset == CGPoint(x: 64, y: 0), "wide wheel")
    horizontal.release()
    print("S5C tools=10 IME=PASS viewport=PASS mosaic=PASS brush=PASS crop=435x3145 history=PASS wide=PASS P3=PASS diff=0 release=PASS")
}

@MainActor func checkS5Desktop() async throws {
    let screens = NSScreen.screens
    let trusted = PermissionState.accessibilityGranted
    print("S5 desktop screens=\(screens.count) recording=\(PermissionState.granted) AX=\(trusted)")
    try requireAnnotation(PermissionState.granted, "Screen Recording permission required for S5 --desktop")
    try requireAnnotation(screens.count == (args.contains("--single-screen") ? 1 : 2), "desktop display count")
    let cursor = DisplayGeometry.screenUnderPoint(NSEvent.mouseLocation, in: screens)!
    let geometry = DisplayGeometry(screens: screens)
    let desktop = screens.reduce(CGRect.null) { $0.union(geometry.toQuartz($1.frame)) }
    do {
        let originalMouse = NSEvent.mouseLocation
        defer { _ = CGWarpMouseCursorPosition(geometry.toQuartz(AppKitPt(point: originalMouse)).point) }
        let coordinator = CaptureCoordinator()
        for screen in screens {
            let center = CGPoint(x: screen.frame.midX, y: screen.frame.midY)
            try requireAnnotation(CGWarpMouseCursorPosition(geometry.toQuartz(AppKitPt(point: center)).point) == .success,
                                  "warp cursor to display \(screen.displayID)")
            try requireAnnotation(DisplayGeometry.screenUnderPoint(NSEvent.mouseLocation, in: screens)?.displayID ==
                                  screen.displayID, "cursor display \(screen.displayID)")
            coordinator.startCapture()
            let serial = coordinator.captureSerial
            let pending = coordinator.prepareTask
            coordinator.session.teardown()
            try requireAnnotation(pending?.isCancelled == true && coordinator.prepareTask == nil &&
                                  coordinator.captureSerial > serial,
                                  "cancel pending prepare on display \(screen.displayID)")
        }
        print("PASS CaptureCoordinator prepareTask=cancelled across \(screens.count) rapid display retriggers")
    }
    let capturer = ScreenCapturer()
    let overlay = OverlaySessionController()
    let board = NSPasteboard.withUniqueName()
    defer { board.releaseGlobally() }
    overlay.pasteboard = board
    var snapshots = [DisplaySnapshot]()
    overlay.prepare(screens: screens)
    overlay.begin(geometry: geometry, desktop: desktop, mode: .selection)
    defer { if overlay.hasActiveEscapeHotKey { overlay.teardown() } }
    try await capturer.capture(interval: ScreenCapturer.poster.beginInterval("HotkeyToFreeze"), geometry: geometry,
                               screens: screens, cursor: cursor, visiblePinWindowIDs: [], present: {
        snapshots.append($0)
        overlay.present($0)
    }, candidates: { overlay.updateWindows($0, cursor: cursor) })
    let until = ContinuousClock.now + .seconds(5)
    while overlay.snapSession?.detectedScreens != screens.count && .now < until {
        try await Task.sleep(for: .milliseconds(20))
    }
    guard let snap = overlay.snapSession else { throw AnnotationFailure(check: "desktop snap") }
    try requireAnnotation(snap.detectedScreens == screens.count && snap.usesAX == trusted, "desktop panel and AX")
    overlay.prepare(screens: [cursor])
    overlay.updateWindows(snap.windows, cursor: cursor)
    try requireAnnotation(snap.detectedScreens == screens.count,
                          "incremental prepare keeps both visible panels renderable")
    print("PASS OverlaySessionController prepare=incremental dual-screen render=PASS")
    for screen in snapshots {
        let rect = screen.quartzFrame
        let point = CGPoint(x: rect.midX, y: rect.midY)
        snap.follow(point)
        try requireAnnotation(snap.highlight(at: point, on: screen).contains(point) && snap.chain.last == rect,
                              "desktop control chain")
        print("PASS snap id=\(screen.displayID) scale=\(screen.scale) levels=\(snap.chain.count) AX=\(snap.usesAX)")
    }
    overlay.teardown()
    try requireAnnotation(snap.detectedScreens == 0 && overlay.snapSession == nil, "desktop detector stop")
    for screen in snapshots {
        let rect = screen.quartzFrame
        let area = CGRect(x: rect.minX + 140, y: rect.minY + 128, width: 480, height: 320)
        let request = ScrollCaptureRequest(selection: area, screens: snapshots, windows: [], geometry: geometry, hand: .zero)!
        var ended = false
        var editor: ScrollEditWindowController?
        var callbacks = testCallbacks(board) { ended = true }
        callbacks.onOpenEditor = { request, picture, actions in
            editor = ScrollEditWindowController(request: request, picture: picture, callbacks: actions)
        }
        let capture = ScrollSessionController(request: request, callbacks: callbacks) {
            ScreenCapturer.windowCandidates(includingSelfWindowIDs: $0)
        }
        capture.start()
        defer { capture.close(); editor?.close() }
        let deadline = ContinuousClock.now + .seconds(6)
        while !capture.ready && !ended && .now < deadline { try await Task.sleep(for: .milliseconds(20)) }
        let first = capture.lastUpdate
        let local = area.offsetBy(dx: -rect.minX, dy: -rect.minY)
        try requireAnnotation(capture.ready && capture.sourceRect.contains(local) && capture.sourceRect.size != rect.size &&
                              first?.width == Int(local.width * screen.scale) && first?.height == Int(local.height * screen.scale),
                              "SCStream source \(capture.sourceRect), first frame \(String(describing: first?.width))")
        if !trusted {
            capture.perform(.auto)
            try await Task.sleep(for: .milliseconds(160))
            try requireAnnotation(capture.lastUpdate?.message == "MAC_LONG_AX" && capture.lastUpdate?.automatic == false,
                                  "no-AX manual continuation")
        }
        capture.perform(.edit)
        let stop = ContinuousClock.now + .seconds(4)
        while editor == nil && !ended && .now < stop { try await Task.sleep(for: .milliseconds(20)) }
        try requireAnnotation(editor?.canvas.crop.width == area.width * screen.scale, "SCStream to editor")
        editor?.close()
        editor = nil
        try requireAnnotation(ended && ScrollQueue.shared.sync { scroll_state.canvas == nil && scroll_state.thumb == nil },
                              "SCStream release")
        print("PASS SCStream id=\(screen.displayID) source=\(capture.sourceRect) edit/release=PASS AX=\(trusted)")
    }
}

@MainActor func measureS5(_ mode: String) async throws {
    func sample(_ phase: String) async throws {
        print("PHASE=\(phase) pid=\(getpid())")
        fflush(stdout)
        let ack = await Task.detached { readLine() }.value
        try requireAnnotation(ack == "sampled", "S5 sampling handshake \(phase)")
    }

    func round(peak: Bool) async throws {
        let detector = OverlayPanelDetector(frame: CGRect(x: 0, y: 0, width: 900, height: 600), scale: 1)
        let panels = detector.detect(panelFixture())
        detector.stop()
        try requireAnnotation((panels?.boxes.count ?? 0) >= 6, "stress panel_detect")
        for across in [false, true] {
            let (canvas, export) = try autoreleasepool {
                let (request, picture) = try longPicture(across: across)
                let canvas = ScrollEditCanvasView(picture: picture, request: request)
                try cropAndPaint(canvas)
                guard let slice = canvas.render(canvas.viewport), let output = canvas.render(canvas.crop),
                      slice.width == output.width && slice.height == output.height,
                      memcmp(slice.pixels, output.pixels, output.width * output.height * 4) == 0
                else { throw AnnotationFailure(check: "stress crop/brush export") }
                return (canvas, output)
            }
            if peak && across { try await sample("PEAK") }
            withExtendedLifetime(export) { canvas.release() }
        }
        DrawQueue.sync { DrawQueue.releaseScratch() }
        MemoryReclaim.flushDeferred()
    }

    if mode == "cpu" {
        try ScrollQueue.shared.sync { try checkScrollAuto() }
        try await round(peak: false)
        try await Task.sleep(for: .seconds(5))
        try await sample("CPU_START")
        try await Task.sleep(for: .seconds(10))
        try await sample("CPU_END")
        return
    }
    try requireAnnotation(mode == "scroll-stress", "unknown S5 measurement \(mode)")
    try await Task.sleep(for: .seconds(10))
    try await sample("BASELINE")
    for n in 1...20 {
        try await round(peak: n == 20)
        print("ROUND=\(n) vertical=10 horizontal=10 thumb=PASS crop=PASS brush=PASS export=PASS panels=PASS")
        fflush(stdout)
    }
    MemoryReclaim.flushDeferred()
    let end = ContinuousClock.now
    try await Task.sleep(until: end + .seconds(6), clock: .continuous)
    try await sample("IDLE_6S")
    try await Task.sleep(until: end + .seconds(30), clock: .continuous)
    try await sample("IDLE_30S")
}
