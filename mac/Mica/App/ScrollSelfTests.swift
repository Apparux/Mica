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
    print("PASS ScrollAuto turns=\(sent) bottom=960 modifier=defer mouse=defer covered=stop AX=manual Esc=pause/exit")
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
