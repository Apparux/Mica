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
