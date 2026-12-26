import AppKit
import Carbon
import IOSurface
import ScreenCaptureKit
import MicaCore

let args = CommandLine.arguments

@MainActor private func checkS1A(suite: String) throws {
    struct Failure: Error { let check: String }
    func expect(_ ok: Bool, _ check: String) throws {
        if !ok { throw Failure(check: check) }
    }

    let config = AppConfig.shared
    let defaults = config.defaults
    let saved = defaults.persistentDomain(forName: suite)
    defer {
        for key in ["mac_onboarding_shown", "theme", "lang", "hotkey", "copy_hotkey", "hotkeys_warned"] {
            defaults.set(saved?[key], forKey: key)
        }
    }
    try expect(config.lang == "auto" && config.theme == "auto" && !config.onboardingShown, "first launch")
    try expect(config.hotkeysWarned.isEmpty && !config.blockFullscreen, "hotkey defaults")
    try expect(HotkeyAction.allCases.map { config[$0] } == ["Ctrl+Alt+A", "none", "none", "none", "none"],
               "five bindings")
    try expect(defaults.string(forKey: "file_name") == "Mica_yyyy-MM-dd_HH-mm-ss" &&
               defaults.string(forKey: "last_dir") == "" && defaults.string(forKey: "save_dir") == "" &&
               defaults.integer(forKey: "app_title") == 0 && defaults.integer(forKey: "capture_delay") == 3 &&
               defaults.bool(forKey: "exit_ask") && defaults.bool(forKey: "color_hex") &&
               !defaults.bool(forKey: "also_save") && !defaults.bool(forKey: "app_name"), "capture defaults")
    config.onboardingShown = true
    try expect(defaults.persistentDomain(forName: suite)?["mac_onboarding_shown"] as? Bool == true, "suite write")
    config.theme = "dark"
    try expect(NSApp.appearance?.name == .darkAqua, "dark appearance")
    config.theme = "light"
    try expect(NSApp.appearance?.name == .aqua, "light appearance")
    config.theme = "auto"
    try expect(NSApp.appearance == nil, "system appearance")
    print("PASS isolated defaults, onboarding and three appearances")

    let guide = PermissionGuideWindowController {}
    defer { guide.close() }
    guard let window = guide.window, let content = window.contentView,
          let stack = content.subviews.first as? NSStackView else { throw Failure(check: "permission window") }
    let granted = PermissionState.granted
    var titles = Set<String>()
    for language in L10n.languages {
        config.lang = language
        window.layoutIfNeeded()
        let visible = stack.arrangedSubviews.filter { !$0.isHidden }
        let labels = visible.compactMap { ($0 as? NSTextField)?.stringValue }
        let expected = granted ? ["MAC_PERM_TITLE"] : ["MAC_PERM_TITLE", "MAC_PERM_BODY"]
        try expect(labels == expected.map(L10n.tr), "live refresh \(language)")
        let buttons = visible.flatMap { $0.subviews }.compactMap { $0 as? NSButton }
        try expect(buttons.contains { $0.title == L10n.tr("MAC_PERM_OPEN_SETTINGS") && !$0.isHidden },
                   "settings link \(language)")
        for view in stack.arrangedSubviews where !view.isHidden {
            try expect(content.bounds.contains(view.convert(view.bounds, to: content)), "guide layout \(language)")
        }
        titles.insert(L10n.tr("MAC_PERM_TITLE"))
        try expect(L10n.tr("M_EXIT") != "M_EXIT" && L10n.tr("MAC_SELECT_DISPLAY") != "MAC_SELECT_DISPLAY" &&
                   L10n.format("M_UPDATE_AVAIL", "1.2").contains("1.2") &&
                   L10n.format("C_DELAY_SEC", 12).contains("12"), "strings for \(language)")
    }
    try expect(titles.count == 8, "distinct localized titles")
    for (language, title) in [("zh-CN", "退出"), ("zh-TW", "結束"), ("xx", "Quit")] {
        config.lang = language
        try expect(L10n.tr("M_EXIT") == title, "language match for \(language)")
    }
    print("PASS eight bundles, live permission window layout, fallback and format arguments")

    try expect(HotkeyBinding("Ctrl+Alt+A")?.displayString == "⌃⌥A", "capture symbols")
    try expect(HotkeyBinding("Win+Shift+S")?.displayString == "⇧⌘S", "Windows modifier")
    try expect(HotkeyBinding("none")?.isUnset == true, "unbound key")
    for bad in ["A", "0", "F25", "Ctrl++A", "Cmd+Shift+3", "Shift+Cmd+4", "Win+Shift+5"] {
        try expect(HotkeyBinding(bad) == nil, "reject \(bad)")
    }
    for name in ["Ctrl+Alt+A", "Cmd+Shift+S", "Alt+9"] + (1...24).map({ "F\($0)" }) {
        guard let binding = HotkeyBinding(name) else { throw Failure(check: name) }
        try expect(binding.iniString == name, "INI round trip \(name)")
        if let code = binding.keyCode {
            try expect(HotkeyBinding(keyCode: code, carbonModifiers: binding.carbonModifiers) == binding, name)
            continue
        }
        try expect(["F21", "F22", "F23", "F24"].contains(name), "missing Carbon code \(name)")
    }
    print("PASS INI F1-F24, Carbon F1-F20, symbols and reserved keys")

    config[.capture] = "Cmd+Ctrl+Alt+Shift+9"
    let manager = GlobalHotkeyManager()
    var warnings = [[String]]()
    manager.onConflict = { warnings.append($0) }
    manager.registerHotkeys()
    try expect(manager.status[.capture] == .registered && manager.status[.quickCapture] == .unset, "register")
    config[.captureAndCopy] = config[.capture]
    try expect(manager.status[.captureAndCopy] == .conflict && config.hotkeysWarned == config[.capture], "conflict")
    manager.isTemporarilyDisabled = true
    try expect(manager.status.values.allSatisfy { $0 == .unset }, "disable")
    manager.isTemporarilyDisabled = false
    try expect(manager.status[.capture] == .registered && warnings == [["⌃⌥⇧⌘9"]], "restore and warn once")
    manager.isTemporarilyDisabled = true
    print("PASS Carbon registration, conflict notification, disable and restore")

    do {
        let delegate = AppDelegate()
        delegate.installMainMenu()
        defer { NSApp.mainMenu = nil }
        guard let main = NSApp.mainMenu, main.items.count == 2,
              let appMenu = main.items[0].submenu,
              let editMenu = main.items[1].submenu else { throw Failure(check: "mainMenu structure") }
        let appItems = appMenu.items.filter { !$0.isSeparatorItem }
        try expect(appItems.count == 3 &&
                   appItems[0].keyEquivalent == "," && appItems[0].keyEquivalentModifierMask == .command &&
                   appItems[0].action == #selector(AppDelegate.showSettings) &&
                   appItems[0].target as AnyObject? === delegate &&
                   appItems[1].keyEquivalent == "w" && appItems[1].keyEquivalentModifierMask == .command &&
                   appItems[1].action == #selector(NSWindow.performClose(_:)) &&
                   appItems[2].keyEquivalent == "q" && appItems[2].keyEquivalentModifierMask == .command &&
                   appItems[2].action == #selector(NSApplication.terminate(_:)),
                   "Application menu shortcuts")
        let probeWindow = NSWindow()
        let editor = NSTextView()
        let editItems = editMenu.items.filter { !$0.isSeparatorItem }
        let expectedEdit: [(String, NSEvent.ModifierFlags, Selector)] = [
            ("z", .command, Selector(("undo:"))),
            ("z", [.command, .shift], Selector(("redo:"))),
            ("x", .command, #selector(NSText.cut(_:))),
            ("c", .command, #selector(NSText.copy(_:))),
            ("v", .command, #selector(NSText.paste(_:))),
            ("a", .command, #selector(NSText.selectAll(_:)))
        ]
        try expect(editItems.count == expectedEdit.count, "Edit menu count")
        for (item, expected) in zip(editItems, expectedEdit) {
            try expect(item.target == nil &&
                       item.keyEquivalent == expected.0 &&
                       item.keyEquivalentModifierMask == expected.1 &&
                       item.action == expected.2 &&
                       (editor.responds(to: expected.2) || probeWindow.responds(to: expected.2)),
                       "Edit action \(expected.2)")
        }
    }
    print("PASS accessory NSApp.mainMenu Cmd+, Cmd+W Cmd+Q and Edit responder actions")
}

@MainActor private func checkS1B(suite: String) throws {
    struct Failure: Error { let check: String }
    func expect(_ ok: Bool, _ check: String) throws {
        if !ok { throw Failure(check: check) }
    }

    let geometry = DisplayGeometry(primaryHeight: 982)
    let point = AppKitPt(point: CGPoint(x: -79.5, y: 1024))
    let quartz = geometry.toQuartz(point)
    try expect(quartz.point == CGPoint(x: -79.5, y: -42) && geometry.toAppKit(quartz).point == point.point,
               "negative display point")
    let above = CGRect(x: -800, y: 982, width: 1920, height: 1080)
    let top = geometry.toQuartz(above)
    try expect(top.minY == -1080 && geometry.toAppKit(top) == above, "display above primary")
    let screen = NSScreen.screens[0]
    let outer = CGPoint(x: screen.frame.maxX, y: screen.frame.maxY)
    try expect(DisplayGeometry.screenUnderPoint(outer, in: [screen]) == screen, "open corner")
    print("PASS AppKit/Quartz round trips, negative origins and nearest screen at open corner")

    let p3 = CGColorSpace(name: CGColorSpace.displayP3)!
    func snapshot(id: CGDirectDisplayID, frame: CGRect, scale: CGFloat, space: CGColorSpace) -> DisplaySnapshot {
        let context = CGContext(data: nil, width: Int(frame.width * scale), height: Int(frame.height * scale),
                                bitsPerComponent: 8, bytesPerRow: 0, space: space,
                                bitmapInfo: CGImageAlphaInfo.noneSkipLast.rawValue)!
        context.setFillColor(CGColor(gray: 1, alpha: 1))
        context.fill(CGRect(x: 0, y: 0, width: context.width, height: context.height))
        context.setFillColor(CGColor(gray: 0, alpha: 1))
        context.fill(CGRect(x: 0, y: 0, width: context.width, height: 1))
        return DisplaySnapshot(displayID: id, appKitFrame: geometry.toAppKit(frame), quartzFrame: frame,
                               safeTopInset: 0, scale: scale, colorSpace: NSColorSpace(cgColorSpace: space),
                               cgImage: context.makeImage()!)
    }

    let left = snapshot(id: 1, frame: CGRect(x: -6, y: -2, width: 6, height: 4), scale: 1,
                        space: CGColorSpace(name: CGColorSpace.sRGB)!)
    let right = snapshot(id: 2, frame: CGRect(x: 0, y: 0, width: 6, height: 4), scale: 2, space: p3)
    let rect = CGRect(x: 0.5, y: 1.5, width: 3.5, height: 2)
    let pixels = right.pixels(rect).clip
    try expect(pixels.left == 1 && pixels.top == 3 && pixels.right == 8 && pixels.bottom == 7, "half-open clip")
    let frames = [left, right]
    let cross = CGRect(x: -2.5, y: -1, width: 5, height: 4)
    guard let crop = MicaSurface.cropSelection(rect, from: frames),
          let composite = MicaSurface.cropSelection(cross, from: frames)
    else { throw Failure(check: "crop") }
    try expect(crop.image.width == 7 && crop.image.height == 4 && crop.pointSize == rect.size &&
               crop.image.colorSpace == right.cgImage.colorSpace, "native crop and profile")
    let image = composite.image
    try expect(image.width == 10 && image.height == 8 && image.colorSpace == p3, "mixed scale output")
    let data = image.dataProvider!.data!
    func red(_ x: Int, _ y: Int) -> UInt8 { CFDataGetBytePtr(data)[y * image.bytesPerRow + x * 4] }
    try expect(red(4, 0) == 255 && red(5, 0) == 0 && red(5, 2) == 255 && red(4, 4) == 0 &&
               red(4, 7) == 0 && red(5, 7) == 255, "vertical orientation, seam and black gaps")
    print("PASS 1:1 Retina clip, 1x/2x composition, Display P3, half-pixel seam and black gaps")

    let dir = FileManager.default.temporaryDirectory.appendingPathComponent(UUID().uuidString)
    try FileManager.default.createDirectory(at: dir, withIntermediateDirectories: false)
    defer { try? FileManager.default.removeItem(at: dir) }
    let formats: [(String, MicaSurface.ImageFormat)] = [("png", .png), ("jpg", .jpeg(quality: 0.92))]
    for (ext, format) in formats {
        let url = dir.appendingPathComponent("capture.\(ext)")
        try MicaSurface.writeImage(crop.image, format: format, to: url)
        guard let source = CGImageSourceCreateWithURL(url as CFURL, nil),
              let decoded = CGImageSourceCreateImageAtIndex(source, 0, nil) else { throw Failure(check: ext) }
        try expect(decoded.colorSpace == p3 && decoded.width == 7 && decoded.height == 4, "\(ext) profile")
    }
    print("PASS PNG and JPEG ImageIO round trips with native ICC and dimensions")

    let defaults = AppConfig.shared.defaults
    let saved = defaults.persistentDomain(forName: suite)
    defer { defaults.set(saved?["file_name"], forKey: "file_name") }
    let date = Calendar(identifier: .gregorian).date(from: DateComponents(year: 2026, month: 4, day: 5,
                                                                        hour: 6, minute: 7, second: 8))!
    let expected = ["Mica_2026-04-05_06-07-08", "Mica_20260405_060708", "Screenshot_2026-04-05_06-07-08",
                    "Screenshot_20260405_060708", "2026-04-05_06-07-08", "20260405_060708", "20260405060708"]
    for (index, template) in FileNaming.templates.enumerated() {
        defaults.set(template, forKey: "file_name")
        try expect(FileNaming(defaults: defaults, window: nil, date: date).baseName == expected[index], template)
    }
    let long = String(repeating: "a", count: 39)
    try expect(FileNaming.sanitizeAppPrefix(" ...A\u{3000} B:*?/.ApP") == "A B" &&
               FileNaming.sanitizeAppPrefix(long + "😀.EXE") == long, "UTF-16 and forbidden characters")
    for index in 2...99 {
        let url = try FileNaming.resolveUniqueFileURL(dir: dir, baseName: "capture", ext: "png")
        try expect(url.lastPathComponent == "capture_\(index).png", "collision \(index)")
        try Data().write(to: url)
    }
    do {
        _ = try FileNaming.resolveUniqueFileURL(dir: dir, baseName: "capture", ext: "png")
        throw Failure(check: "exhausted names")
    } catch CocoaError.fileWriteFileExists {}
    print("PASS seven filename formats, UTF-16 prefix and collision range _2..._99")

    let session = OverlaySessionController()
    try expect(!session.hasActiveEscapeHotKey, "inactive")
    session.begin(geometry: geometry, desktop: top, mode: .selection)
    try expect(session.hasActiveEscapeHotKey, "session Escape")
    session.resumeEscapeHotKey()
    try expect(session.hasActiveEscapeHotKey, "idempotent resume")
    session.begin(geometry: geometry, desktop: top, mode: .selection)
    try expect(session.hasActiveEscapeHotKey, "idempotent begin")
    session.present(right)
    session.suspendEscapeHotKey()
    try expect(!session.hasActiveEscapeHotKey, "modal suspension")
    session.resumeEscapeHotKey()
    try expect(session.hasActiveEscapeHotKey, "modal resume")
    session.teardown()
    try expect(!session.hasActiveEscapeHotKey, "Escape release")
    print("PASS Carbon Escape registration, idempotent begin/resume, lazy panel mount and teardown")
}

@MainActor private func checkS1C(suite: String) throws {
    struct Failure: Error { let check: String }
    func expect(_ ok: Bool, _ check: String) throws {
        if !ok { throw Failure(check: check) }
    }

    let bounds = CGRect(x: 0, y: 0, width: 1512, height: 982)
    let size = CGSize(width: 145, height: 202)
    for x in [0, 756, 1511] {
        for y in [0, 400, 981] {
            let point = CGPoint(x: x, y: y)
            let origin = MagnifierView.origin(at: point, size: size, bounds: bounds, safeTop: 32)
            let card = CGRect(origin: origin, size: size)
            try expect(bounds.contains(card) && card.minY >= 32 && !card.contains(point), "safe area")
            try expect(x == 1511 ? card.maxX == point.x - 20 : card.minX == point.x + 20, "horizontal flip")
            try expect(y == 981 ? card.maxY == point.y - 24 : card.minY == max(32, point.y + 24), "vertical flip")
        }
    }
    let actions = CGRect(x: 740, y: 588, width: 230, height: 42)
    let origin = MagnifierView.origin(at: CGPoint(x: 925, y: 560), size: size, bounds: bounds, safeTop: 32,
                                      avoiding: actions)
    try expect(!CGRect(origin: origin, size: size).intersects(actions), "action capsule overlap")
    print("PASS magnifier offsets, four corners, edges, notch inset and action capsule")

    let defaults = AppConfig.shared.defaults
    let saved = defaults.persistentDomain(forName: suite)
    defer {
        for key in ["color_hex", "app_name", "app_title", "lang", "save_dir"] {
            defaults.set(saved?[key], forKey: key)
        }
        L10n.reload()
    }
    let p3 = CGColorSpace(name: CGColorSpace.displayP3)!
    let srgb = CGColorSpace(name: CGColorSpace.sRGB)!
    let format = CGBitmapInfo.byteOrder32Little.rawValue | CGImageAlphaInfo.premultipliedFirst.rawValue
    let context = CGContext(data: nil, width: 4, height: 4, bitsPerComponent: 8, bytesPerRow: 32,
                            space: p3, bitmapInfo: format)!
    context.data!.storeBytes(of: UInt32(0xFF0ABC42), toByteOffset: 32 + 8, as: UInt32.self)
    let frame = CGRect(x: 0, y: 0, width: 2, height: 2)
    let snapshot = DisplaySnapshot(displayID: 1, appKitFrame: frame, quartzFrame: frame, safeTopInset: 0,
                                   scale: 2, colorSpace: .displayP3, cgImage: context.makeImage()!)
    let lens = MagnifierView(snapshot)
    AppConfig.shared.colorHex = true
    lens.follow(CGPoint(x: 1, y: 0.5), in: bounds)
    try expect(lens.color == "#0ABC42", "HEX")
    AppConfig.shared.colorHex.toggle()
    lens.follow(CGPoint(x: 1, y: 0.5), in: bounds)
    try expect(lens.color == "10, 188, 66" && !defaults.bool(forKey: "color_hex"), "RGB")

    let big32Info = CGBitmapInfo([.byteOrder32Big, CGBitmapInfo(rawValue: CGImageAlphaInfo.noneSkipFirst.rawValue)])
    let big32Image = CGImage(width: 1, height: 1, bitsPerComponent: 8, bitsPerPixel: 32, bytesPerRow: 4,
                             space: srgb, bitmapInfo: big32Info,
                             provider: CGDataProvider(data: Data([0xFF, 0x12, 0x34, 0x56]) as CFData)!,
                             decode: nil, shouldInterpolate: false, intent: .defaultIntent)!
    let big32Pixels = DisplaySnapshot.Pixels(big32Image)
    try expect(big32Pixels.color(x: 0, y: 0, hex: true) == "#123456" &&
               big32Pixels.color(x: 0, y: 0, hex: false) == "18, 52, 86", "byteOrder32Big 8-bpc XRGB")

    let rgbaInfo = CGBitmapInfo(rawValue: CGImageAlphaInfo.premultipliedLast.rawValue)
    let rgbaImage = CGImage(width: 1, height: 1, bitsPerComponent: 8, bitsPerPixel: 32, bytesPerRow: 4,
                            space: srgb, bitmapInfo: rgbaInfo,
                            provider: CGDataProvider(data: Data([0xCA, 0xFE, 0x09, 0xFF]) as CFData)!,
                            decode: nil, shouldInterpolate: false, intent: .defaultIntent)!
    try expect(DisplaySnapshot.Pixels(rgbaImage).color(x: 0, y: 0, hex: true) == "#CAFE09", "default RGBA")

    let big16Info = CGBitmapInfo([.byteOrder16Big, CGBitmapInfo(rawValue: CGImageAlphaInfo.noneSkipLast.rawValue)])
    try expect(big16Info.contains(.byteOrder32Little), "CGBitmapInfo bit overlap precondition")
    let deep16Data = Data([0x24, 0x24, 0x68, 0x68, 0xAC, 0xAC, 0xFF, 0xFF])
    let deep16Image = CGImage(width: 1, height: 1, bitsPerComponent: 16, bitsPerPixel: 64, bytesPerRow: 8,
                              space: p3, bitmapInfo: big16Info,
                              provider: CGDataProvider(data: deep16Data as CFData)!,
                              decode: nil, shouldInterpolate: false, intent: .defaultIntent)!
    try expect(deep16Image.byteOrderInfo == .order16Big && deep16Image.byteOrderInfo != .order32Little,
               "byteOrderInfo disambiguates byteOrder16Big")
    let deep16Pixels = DisplaySnapshot.Pixels(deep16Image)
    try expect(deep16Pixels.color(x: 0, y: 0, hex: true) == "#2468AC" &&
               deep16Pixels.color(x: 0, y: 0, hex: false) == "36, 104, 172", "byteOrder16Big 16-bpc Display P3")
    print("PASS Retina BGRA, byteOrder32Big, RGBA and byteOrder16Big 16-bpc Display P3 pixel sampling")

    let pooled = OverlayPanel()
    defer { pooled.park() }
    pooled.setFrame(bounds, display: false)
    pooled.canvas.show(snapshot)
    let area = CGRect(x: 40, y: 40, width: 240, height: 160)
    func mountActions() throws -> AnnotationSession {
        guard let editor = AnnotationSession(baseImg: OwnedImg(width: 480, height: 320)!, colorSpace: p3, scale: 2,
                                             annotations: [], isPictureMode: false) else { throw Failure(check: "editor") }
        pooled.canvas.render(rect: area, editing: true, dimensions: "480 × 320", safeTop: 0)
        pooled.canvas.mount(editor, rect: area, controls: true, safeTop: 0)
        return editor
    }
    let editor = try mountActions()
    let visibleOrigin = editor.toolbar.main.frame.origin
    var distinctCapsules = Set<String>()
    for language in L10n.languages {
        AppConfig.shared.lang = language
        let expectedTitles = ["SC_SAVE", "SC_CANCEL", "SC_COPY"].map(L10n.tr)
        let bar = editor.toolbar
        try expect(bar.main.buttons.suffix(3).map { $0.accessibilityLabel() } == expectedTitles &&
                   !bar.isHidden && bar.main.frame.origin == visibleOrigin && pooled.canvas.subviews.last === bar,
                   "pooled toolbar refresh \(language)")
        distinctCapsules.insert(expectedTitles.joined(separator: "|"))
    }
    try expect(distinctCapsules.count == 8, "eight distinct toolbar localizations")
    pooled.canvas.clear()
    AppConfig.shared.lang = "en"
    try expect(editor.toolbar.superview == nil && pooled.canvas.annotationLayer == nil, "hidden toolbar removed")
    pooled.canvas.show(snapshot)
    let remounted = try mountActions()
    try expect(remounted.toolbar.main.buttons.suffix(3).map { $0.accessibilityLabel() } ==
               ["SC_SAVE", "SC_CANCEL", "SC_COPY"].map(L10n.tr), "parked toolbar language refresh")
    pooled.park()
    print("PASS pooled OverlayCanvasView toolbar live refresh across 8 languages and remount")

    let dir = FileManager.default.temporaryDirectory.appendingPathComponent(UUID().uuidString)
    try FileManager.default.createDirectory(at: dir, withIntermediateDirectories: false)
    defer { try? FileManager.default.removeItem(at: dir) }
    defaults.set(true, forKey: "app_name")
    defaults.set(0, forKey: "app_title")
    let window = WindowCandidate(windowID: 1, ownerPID: 1, ownerName: "Sample.app", title: "", quartzBounds: frame)
    let name = FileNaming(defaults: defaults, window: window)
    let first = try FileNaming.resolveUniqueFileURL(dir: dir, baseName: name.baseName, ext: "png")
    try MicaSurface.writeImage(snapshot.cgImage, format: .png, to: first)
    let next = try FileNaming.resolveUniqueFileURL(dir: dir, baseName: name.baseName, ext: "png")
    try expect(name.baseName.hasPrefix("Sample_") && next.lastPathComponent == name.baseName + "_2.png", "collision")
    print("PASS quick PNG with application prefix and same-second _2.png")

    defaults.set(99, forKey: "app_title")
    _ = CaptureSettingsView()
    defaults.set(0, forKey: "app_title")

    let timer = DelayCountdownController()
    var captures = 0
    timer.onCapture = {
        if !timer.hasActiveEscapeHotKey && timer.secondsRemaining == 0 { captures += 1 }
    }
    let screen = NSScreen.screens[0]
    let panel = timer.start(seconds: 5, on: screen)
    try expect(timer.hasActiveEscapeHotKey && timer.secondsRemaining == 5 &&
               panel.styleMask.contains(.nonactivatingPanel) && !panel.canBecomeKey, "countdown start")
    _ = timer.start(seconds: 4, on: screen)
    try expect(timer.hasActiveEscapeHotKey && timer.secondsRemaining == 4 && captures == 0, "idempotent countdown start")
    timer.cancel()
    try expect(!timer.hasActiveEscapeHotKey && timer.secondsRemaining == 0 && captures == 0, "cancel")
    _ = timer.start(seconds: 3, on: screen)
    timer.captureNow()
    timer.captureNow()
    try expect(captures == 1 && !timer.hasActiveEscapeHotKey, "clean handoff")
    timer.onCapture = nil

    defaults.set(dir.path, forKey: "save_dir")
    let coordinator = CaptureCoordinator()
    coordinator.startCountdown(seconds: 5)
    try expect(coordinator.countdown.secondsRemaining == 5 && coordinator.countdown.hasActiveEscapeHotKey,
               "coordinator countdown active")
    coordinator.quickCapture()
    try expect(coordinator.countdown.secondsRemaining == 0 && !coordinator.countdown.hasActiveEscapeHotKey &&
               coordinator.isQuickCapturing, "quickCapture cancels countdown and guards re-entry")
    coordinator.quickCapture()
    coordinator.startCountdown(seconds: 5)
    try expect(coordinator.countdown.secondsRemaining == 0, "re-entry blocked during quickCapture")
    let deadline = Date(timeIntervalSinceNow: 5)
    while coordinator.isQuickCapturing && Date() < deadline {
        RunLoop.current.run(until: Date(timeIntervalSinceNow: 0.02))
    }
    coordinator.flushSaves()
    RunLoop.current.run(until: Date(timeIntervalSinceNow: 0.02))
    QuickToastPanel.dismiss()
    try expect(!coordinator.isQuickCapturing && !coordinator.countdown.hasActiveEscapeHotKey,
               "quickCapture finished cleanly")
    let probeSession = OverlaySessionController()
    probeSession.begin(geometry: DisplayGeometry(screens: [screen]), desktop: screen.frame, mode: .selection)
    try expect(probeSession.hasActiveEscapeHotKey, "no leaked exclusive Escape hotkey")
    probeSession.teardown()
    print("PASS nonactivating countdown, idempotent restart, quickCapture race cancellation and Escape release")
}

private struct AnnotationFailure: Error {
    let check: String
}

private func requireAnnotation(_ ok: Bool, _ check: String) throws {
    if !ok { throw AnnotationFailure(check: check) }
}

@MainActor private func press(_ button: NSButton) throws {
    try requireAnnotation(button.isEnabled && button.sendAction(button.action!, to: button.target),
                          "button \(button.toolTip ?? button.title)")
}

@MainActor private func checkS2A(suite: String) throws {
    let defaults = AppConfig.shared.defaults
    let saved = defaults.persistentDomain(forName: suite)
    defer { defaults.setPersistentDomain(saved ?? [:], forName: suite) }
    let p3 = CGColorSpace(name: CGColorSpace.displayP3)!
    weak var released: OwnedAnno?
    do {
        let stroke = OwnedAnno()
        released = stroke
        var growth = 0
        for x in 0..<4097 {
            let old = stroke.raw.cap
            stroke.appendPoint(POINT(x: Int32(x), y: 5))
            if old != stroke.raw.cap { growth += 1 }
        }
        let copy = stroke.clone()
        stroke.setPoints([POINT(x: 7, y: 11)])
        try requireAnnotation(growth >= 8 && copy.raw.pt != stroke.raw.pt && copy.raw.npt == 4097 &&
                              (0..<4097).allSatisfy { copy.raw.pt[$0].x == $0 }, "point storage")
        print("PASS OwnedAnno mem_grow \(growth) capacities, deep clone 4097 points")
    }
    try requireAnnotation(released == nil, "OwnedAnno release")
    print("PASS OwnedAnno released")
    for scale in [1, 2] {
        let w = 193 * scale, h = 131 * scale
        let original = OwnedImg(width: w, height: h)!
        for index in 0..<(w * h) {
            original.raw.px[index] = 0xff000000 | (UInt32(index) &* 0x71653 & 0xffffff)
        }
        let input = MicaSurface.makeCGImage(from: original, colorSpace: p3)!
        let base = MicaSurface.copyToOwnedImg(input)!
        func equal(_ left: OwnedImg, _ right: OwnedImg) -> Bool {
            withExtendedLifetime((left, right)) { memcmp(left.raw.px, right.raw.px, w * h * 4) == 0 }
        }
        try requireAnnotation(base.colorSpace == p3 && equal(base.img, original), "P3 decode")
        func point(_ x: Int, _ y: Int) -> POINT { POINT(x: Int32(x * scale), y: Int32(y * scale)) }
        func item(_ tool: Int32, _ mode: Int32 = 0, radius: Int32 = 0, points: [POINT]? = nil) -> OwnedAnno {
            let annotation = OwnedAnno()
            annotation.raw.tool = tool
            annotation.raw.color = 0xef4444
            annotation.raw.size = tool == T_LENS ? 3 : Int32((tool == T_MOSAIC ? 10 : 4) * scale)
            annotation.raw.fill = mode
            annotation.raw.radius = radius * Int32(scale)
            annotation.setPoints(points ?? [point(12, 14), point(163, 99)])
            return annotation
        }
        let path = [point(20, 25), point(100, 85), point(150, 12), point(60, 45)]
        var cases = [item(T_LINE), item(T_LINE, STROKE_GRADIENT), item(T_PEN, points: path),
                     item(T_MARKER, points: path), item(T_MARKER, MARKER_LINE), item(T_MARKER, MARKER_AREA, radius: 4),
                     item(T_MOSAIC), item(T_MOSAIC, MOSAIC_BLUR), item(T_MOSAIC, MOSAIC_BRUSH, points: path),
                     item(T_LENS), item(T_HIGHLIGHT, radius: 4)]
        for fill in 0...SHAPE_GRADIENT {
            cases += [item(T_RECT, fill), item(T_RECT, fill, radius: 8), item(T_ELLIPSE, fill)]
        }
        for head in ARROW_HEAD_TRIANGLE...ARROW_HEAD_DOT {
            for style in 0...(STROKE_DASHED | STROKE_GRADIENT) {
                cases.append(item(T_ARROW, head << STROKE_HEAD_SHIFT | style))
            }
        }
        let renderer = AnnotationRenderer(scale: CGFloat(scale))
        let holes = [rect_corners(point(20, 30), point(48, 52)), rect_corners(point(85, 40), point(120, 94))]
        let full = original.copy()!, tiled = original.copy()!
        for entry in cases + [item(T_SPOT)] {
            DrawQueue.sync {
                original.withSurf { source in
                    func render(_ target: Surf) {
                        AnnotationRenderer.copy(target.clip, from: source, to: target)
                        if entry.raw.tool == T_SPOT {
                            renderer.spot(holes, on: target)
                            return
                        }
                        renderer.draw(entry, on: target, source: source)
                    }
                    full.withSurf { render($0) }
                    tiled.withSurf { target in
                        for y in stride(from: 0, to: h, by: 31) {
                            for x in stride(from: 0, to: w, by: 41) {
                                target.clip = RECT(left: Int32(x), top: Int32(y), right: Int32(min(w, x + 41)),
                                                   bottom: Int32(min(h, y + 31)))
                                render(target)
                            }
                        }
                    }
                }
            }
            try requireAnnotation(equal(full, tiled) && !equal(full, original),
                                  "clip \(scale)x tool \(entry.raw.tool) style \(entry.raw.fill)")
            if entry.raw.tool == T_LENS {
                let border = Int((CGFloat(scale) * 1.5).rounded())
                let offset = 14 * scale * w + 50 * scale
                try requireAnnotation(full.raw.px[offset + (border - 1) * w] == 0xffef4444 &&
                                      full.raw.px[offset + border * w] != 0xffef4444, "lens border_t")
            }
        }
        print("PASS \(scale)x 9 tools, \(cases.count + 1) cases, 8 heads × solid/dashed/gradient/both, marker ×3, mosaic ×3, two holes, lens border_t, full vs Surf.clip 100% byte identical")

        let scene = [item(T_SPOT, points: [point(20, 30), point(48, 52)]),
                     item(T_RECT, SHAPE_SOLID, points: [point(56, 4), point(80, 55)]),
                     item(T_SPOT, points: [point(85, 40), point(120, 94)]),
                     item(T_RECT, SHAPE_SOLID, points: [point(140, 4), point(160, 55)])]
        let editor = AnnotationSession(baseImg: base.img, colorSpace: p3, scale: CGFloat(scale),
                                       annotations: scene, isPictureMode: false)!
        defer { editor.teardown() }
        func output() -> OwnedImg { MicaSurface.copyToOwnedImg(editor.exportImage()!)!.img }
        let spots = output()
        func at(_ x: Int, _ y: Int) -> Int { (y * w + x) * scale }
        try requireAnnotation(spots.raw.px[at(30, 40)] == original.raw.px[at(30, 40)] &&
                              spots.raw.px[at(105, 60)] == original.raw.px[at(105, 60)] &&
                              spots.raw.px[at(64, 10)] == 0xff852626 &&
                              spots.raw.px[at(151, 10)] == 0xffef4444, "top spot stacking")
        let panel = OverlayPanel()
        panel.setFrame(CGRect(x: 0, y: 0, width: 1512, height: 982), display: false)
        let canvas = panel.canvas
        let area = CGRect(x: 10, y: 80, width: 193, height: 131)
        canvas.mount(editor, rect: area, controls: true, safeTop: 32)
        let buttons = editor.toolbar.main.buttons
        let undo = buttons.first { $0.tag == -1 }!
        let redo = buttons.first { $0.tag == -2 }!
        try requireAnnotation(buttons.map(\.tag) == [1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, -1, -2, -3, -4, -5] &&
                              buttons.allSatisfy { $0.image != nil && $0.target != nil }, "S2-A controls")
        func choose(_ tool: Int32) throws {
            if editor.toolbar.tool != tool { try press(buttons.first { $0.tag == tool }!) }
        }
        func drag(_ points: [CGPoint], _ flags: NSEvent.ModifierFlags = []) {
            for (index, location) in points.enumerated() {
                let type: NSEvent.EventType = index == 0 ? .leftMouseDown :
                    (index == points.count - 1 ? .leftMouseUp : .leftMouseDragged)
                let event = NSEvent.mouseEvent(with: type, location: location, modifierFlags: flags,
                                              timestamp: 0, windowNumber: panel.windowNumber, context: nil,
                                              eventNumber: index, clickCount: 1, pressure: 1)!
                editor.handle(event, at: location)
            }
        }
        let config = AnnotationConfig.shared
        config.marker = MARKER_SMART
        try choose(T_MARKER)
        let nearLine = [CGPoint(x: 15, y: 76), CGPoint(x: 40, y: 80), CGPoint(x: 70, y: 74), CGPoint(x: 140, y: 76)]
        drag(nearLine, .option)
        let smooth = editor.history.annotations.last!.raw
        try requireAnnotation(smooth.npt == 4 && smooth.pt[1].y != 80 * scale, "Option smoothing")
        try press(undo)
        try requireAnnotation(equal(output(), spots), "undo pixels")
        drag(nearLine)
        let line = editor.history.annotations.last!.raw
        try requireAnnotation(line.npt == 2 && line.pt[0].y == line.pt[1].y && !redo.isEnabled,
                              "straighten and branch")
        drag(nearLine, .shift)
        try requireAnnotation(editor.history.annotations.last!.raw.npt == 2, "Shift line")
        for tool in [T_RECT, T_ELLIPSE, T_LINE, T_ARROW, T_PEN, T_MOSAIC, T_SPOT, T_LENS] {
            try choose(tool)
            drag([CGPoint(x: 13, y: 18), CGPoint(x: 106, y: 84)], [.shift, .option])
            let a = editor.history.annotations.last!.raw
            if [T_RECT, T_ELLIPSE, T_LINE, T_ARROW].contains(tool) {
                try requireAnnotation(a.pt[1].x - a.pt[0].x == a.pt[1].y - a.pt[0].y, "Shift constraint")
            }
        }
        let final = output()
        for _ in 0..<10 { try press(undo) }
        try requireAnnotation(equal(output(), spots), "OP_ADD undo stack")
        for _ in 0..<10 { try press(redo) }
        try requireAnnotation(equal(output(), final), "OP_ADD redo stack")
        print("PASS \(scale)x Shift constraints, marker smooth/Option/straighten, top spot Z order, OP_ADD undo/redo pixels")

        let png = URL(filePath: "build/s2a-\(getpid()).png")
        defer { try? FileManager.default.removeItem(at: png) }
        try MicaSurface.writeImage(editor.exportImage()!, format: .png, to: png)
        let decoded = CGImageSourceCreateImageAtIndex(CGImageSourceCreateWithURL(png as CFURL, nil)!, 0, nil)!
        let surface = editor.ioSurface!
        let profile = IOSurfaceCopyValue(surface, kIOSurfaceColorSpace) as? Data
        let matching = DrawQueue.sync {
            var same = true
            let locked = MicaSurface.withLockedSurf(surface: surface, clip: RECT(left: 0, top: 0,
                                                                                right: Int32(w), bottom: Int32(h))) { surf in
                for y in 0..<h {
                    if memcmp(surf.px + y * Int(surf.stride), final.raw.px + y * w, w * 4) != 0 { same = false }
                }
            }
            return same && locked
        }
        try requireAnnotation(matching && IOSurfaceGetBytesPerRow(surface) > w * 4 &&
                              profile == (p3.copyICCData()! as Data) && decoded.colorSpace == p3 &&
                              equal(final, MicaSurface.copyToOwnedImg(decoded)!.img), "P3 preview/PNG")
        for _ in 0..<14 { try press(undo) }
        try choose(T_RECT)
        config.fill = 0
        drag([CGPoint(x: 30, y: 20), CGPoint(x: 130, y: 78)])
        try MicaSurface.writeImage(editor.exportImage()!, format: .png, to: png)
        let roundTrip = CGImageSourceCreateImageAtIndex(CGImageSourceCreateWithURL(png as CFURL, nil)!, 0, nil)!
        let image = MicaSurface.copyToOwnedImg(roundTrip)!
        try requireAnnotation(image.colorSpace == p3 && equal(image.img, output()), "PNG annotation")
        for y in 0..<h {
            for x in 0..<w where x < 30 * scale || x > 130 * scale || y < 20 * scale || y > 78 * scale {
                try requireAnnotation(image.img.raw.px[y*w+x] == original.raw.px[y*w+x], "uncovered pixel")
            }
        }
        print("PASS \(scale)x Display P3 ICC CGImage → OwnedImg → annotation → PNG and IOSurface stride \(IOSurfaceGetBytesPerRow(surface)) B, zero uncovered pixel differences")

        try choose(T_ARROW)
        let bar = editor.toolbar
        try press(bar.properties!.buttons.first { $0.toolTip == L10n.tr("ARROW_STYLE") }!)
        try requireAnnotation(bar.popup?.buttons.count == 8, "arrow popup")
        let safe = CGRect(x: 0, y: 32, width: 1512, height: 950)
        let areas = [CGRect(x: 0, y: 0, width: 36, height: 16), CGRect(x: 1476, y: 0, width: 36, height: 16),
                     CGRect(x: 0, y: 954, width: 36, height: 28), CGRect(x: 1476, y: 954, width: 36, height: 28),
                     CGRect(x: 320, y: 412, width: 428, height: 570), CGRect(x: 623, y: 93, width: 1, height: 831),
                     CGRect(x: 0, y: 0, width: 1512, height: 982)]
        for rect in areas {
            canvas.render(rect: rect, editing: true, dimensions: "3024 × 1964", safeTop: 32)
            canvas.mount(editor, rect: rect, controls: true, safeTop: 32)
            let frames = [bar.main.frame, bar.properties!.frame, bar.popup!.frame, canvas.labelFrame]
            for (index, current) in frames.enumerated() {
                try requireAnnotation(safe.contains(current) && !frames.prefix(index).contains { $0.intersects(current) },
                                      "safe layout \(rect) \(frames)")
            }
        }
        panel.park()
        try requireAnnotation(canvas.annotationLayer == nil && bar.superview == nil && bar.properties == nil &&
                              bar.popup == nil && editor.ioSurface == nil && !editor.isDrawing, "park")
        print("PASS \(scale)x 4 corners, bottom, narrow, full screen, safeTop=32, label + bars + popup disjoint, 11 tools + undo/redo + save/exit/copy, park released layers, bars and IOSurface")
    }
}

@MainActor private func checkAnnotationDesktop(suite: String) async throws {
    let defaults = AppConfig.shared.defaults
    let saved = defaults.persistentDomain(forName: suite)
    defer { defaults.setPersistentDomain(saved ?? [:], forName: suite) }
    let coordinator = CaptureCoordinator()
    let screens = NSScreen.screens
    let desktop = try await SCShareableContent.excludingDesktopWindows(false, onScreenWindowsOnly: true)
    let board = NSPasteboard.withUniqueName()
    defer { board.releaseGlobally() }
    for screen in screens {
        coordinator.startCapture()
        let deadline = ContinuousClock.now + .seconds(5)
        while NSApp.windows.compactMap({ $0 as? OverlayPanel }).filter(\.isVisible).count < screens.count {
            if .now > deadline { throw AnnotationFailure(check: "freeze") }
            try await Task.sleep(for: .milliseconds(20))
        }
        guard let panel = NSApp.windows.compactMap({ $0 as? OverlayPanel }).first(where: { $0.screen == screen }),
              let overlay = panel.canvas.session else { throw AnnotationFailure(check: "panel") }
        defer { if coordinator.isOverlayActive { overlay.teardown() } }
        let scale = Int(screen.backingScaleFactor)
        let width = Int(screen.frame.width) * scale, height = Int(screen.frame.height) * scale
        func send(_ type: NSEvent.EventType, _ x: Int, _ y: Int, _ flags: NSEvent.ModifierFlags = []) {
            let location = CGPoint(x: CGFloat(x), y: screen.frame.height - CGFloat(y))
            panel.sendEvent(NSEvent.mouseEvent(with: type, location: location, modifierFlags: flags,
                                              timestamp: ProcessInfo.processInfo.systemUptime,
                                              windowNumber: panel.windowNumber, context: nil, eventNumber: 0,
                                              clickCount: 1, pressure: 1)!)
        }
        func checkBars(_ toolbar: AnnotationToolbarView) throws {
            let safe = toolbar.bounds.divided(atDistance: screen.safeAreaInsets.top, from: .minYEdge).remainder
            let frames = toolbar.subviews.map(\.frame) + [panel.canvas.labelFrame]
            for (index, frame) in frames.enumerated() {
                try requireAnnotation(safe.contains(frame) && !frames.prefix(index).contains { $0.intersects(frame) },
                                      "desktop layout \(frames)")
            }
        }
        for x in [0, width / scale - 36] {
            for y in [0, height / scale - 20] {
                send(.leftMouseDown, x, y)
                send(.leftMouseDragged, x + 36, y + 20)
                send(.leftMouseUp, x + 36, y + 20)
                guard let editor = overlay.editor as? AnnotationSession else { throw AnnotationFailure(check: "corner") }
                try press(editor.toolbar.main.buttons[3])
                try press(editor.toolbar.properties!.buttons.first { $0.toolTip == L10n.tr("ARROW_STYLE") }!)
                try await Task.sleep(for: .milliseconds(60))
                try checkBars(editor.toolbar)
                overlay.rightClick()
                try requireAnnotation(editor.ioSurface == nil && editor.toolbar.superview == nil, "corner teardown")
            }
        }
        print("PASS \(scale)x desktop four 36 × 20 pt corner selections, label, toolbar, properties and popup")
        send(.leftMouseDown, 0, 0)
        send(.leftMouseDragged, width / scale, height / scale)
        send(.leftMouseUp, width / scale, height / scale)
        guard let session = overlay.editor as? AnnotationSession, let surface = session.ioSurface,
              session.renderer.scale == screen.backingScaleFactor, IOSurfaceGetWidth(surface) == width,
              IOSurfaceGetHeight(surface) == height else { throw AnnotationFailure(check: "full screen selection") }
        panel.layoutIfNeeded()
        panel.displayIfNeeded()
        try await Task.sleep(for: .milliseconds(150))
        let toolbar = session.toolbar
        let config = AnnotationConfig.shared
        let display = desktop.displays.first { $0.displayID == screen.displayID }!
        let filter = SCContentFilter(display: display, excludingWindows: [])
        func checkScreen(_ rect: CGRect) async throws {
            CATransaction.flush()
            try await Task.sleep(for: .milliseconds(120))
            func readDisplay() async throws -> CGImage {
                if #available(macOS 26.0, *) {
                    let capture = SCScreenshotConfiguration()
                    capture.width = width
                    capture.height = height
                    capture.showsCursor = false
                    capture.displayIntent = .local
                    capture.dynamicRange = .sdr
                    let result = try await SCScreenshotManager.captureScreenshot(contentFilter: filter, configuration: capture)
                    guard let image = result.sdrImage else { throw AnnotationFailure(check: "desktop SDR") }
                    return image
                }
                let capture = SCStreamConfiguration()
                capture.width = width
                capture.height = height
                capture.showsCursor = false
                return try await SCScreenshotManager.captureImage(contentFilter: filter, configuration: capture)
            }
            let frame = try await readDisplay()
            let clip = MicaSurface.pixelRect(rect, scale: CGFloat(scale))
            let region = MicaSurface.copyToOwnedImg(frame.cropping(to: DisplayPx(clip: clip).rect)!)!.img
            let differences = DrawQueue.sync {
                var count = 0
                MicaSurface.withLockedSurf(surface: surface, clip: clip) { preview in
                    for y in 0..<Int(region.raw.h) {
                        let row = preview.px + (y + Int(clip.top)) * Int(preview.stride) + Int(clip.left)
                        for x in 0..<Int(region.raw.w) where row[x] != region.raw.px[y * Int(region.raw.w) + x] {
                            count += 1
                        }
                    }
                }
                return count
            }
            try requireAnnotation(differences == 0, "screen vs IOSurface \(differences) pixels at \(rect)")
        }
        func choose(_ tool: Int32) throws {
            let button = toolbar.main.buttons.first { $0.tag == tool }!
            let center = button.convert(CGPoint(x: button.bounds.midX, y: button.bounds.midY), to: panel.canvas.superview)
            let hit = panel.canvas.hitTest(center)
            try requireAnnotation(hit === button || hit?.isDescendant(of: button) == true,
                                  "hit \(tool) at \(center) got \(String(describing: hit))")
            try press(button)
        }
        func property(_ key: String) throws {
            guard let button = toolbar.properties?.buttons.first(where: { $0.toolTip == L10n.tr(key) })
            else { throw AnnotationFailure(check: key) }
            try press(button)
        }
        func stroke(_ x: Int, _ y: Int) {
            send(.leftMouseDown, x, y)
            send(.leftMouseDragged, x + 75, y + 36)
            send(.leftMouseUp, x + 170, y + 59)
        }
        try choose(T_RECT)
        try property("COLOR_SAMPLE")
        overlay.escape()
        try requireAnnotation(!overlay.isSampling && panel.isVisible, "picker Escape")
        try property("COLOR_SAMPLE")
        overlay.rightClick()
        try requireAnnotation(!overlay.isSampling && panel.isVisible, "picker right click")
        try property("COLOR_SAMPLE")
        let before = session.exportImage()!
        send(.leftMouseDown, 240, 160)
        let sampled = DisplaySnapshot.Pixels(before).color(x: 240 * scale, y: 160 * scale, hex: true)
        try requireAnnotation(sampled == String(format: "#%06X", config[color: T_RECT]), "frozen eyedropper")
        try property("#EF4444")
        let size = config[size: T_RECT]
        let wheel = CGEvent(scrollWheelEvent2Source: nil, units: .line, wheelCount: 1, wheel1: 1, wheel2: 0, wheel3: 0)!
        overlay.scroll(NSEvent(cgEvent: wheel)!)
        try requireAnnotation(config[size: T_RECT] == size + 1, "wheel")
        try property("TIP_SIZE0")
        try press(toolbar.popup!.buttons[1])
        try requireAnnotation(config[size: T_RECT] == 4, "size popup")
        stroke(140, 100)
        try choose(T_ELLIPSE)
        stroke(360, 100)
        try choose(T_LINE)
        stroke(590, 100)
        try choose(T_ARROW)
        for head in 0..<8 {
            if session.hasSelection { session.selectTool(T_ARROW) }
            try property("ARROW_STYLE")
            try press(toolbar.popup!.buttons[head])
            stroke(150 + (head % 4) * 215, 190 + (head / 4) * 78)
        }
        for tool in [T_PEN, T_MARKER] {
            try choose(tool)
            let y = tool == T_PEN ? 380 : 495
            let seed = IOSurfaceGetSeed(surface)
            send(.leftMouseDown, 128, y)
            for i in 1...180 {
                send(.leftMouseDragged, 128 + 4 * i, y + (i % 23) * 3)
                if i.isMultiple(of: 6) { try await Task.sleep(for: .milliseconds(9)) }
            }
            try requireAnnotation(IOSurfaceGetSeed(surface) != seed && session.isDrawing, "displayLink preview")
            let area = CGRect(x: 110, y: y - 14, width: 760, height: 98)
            try await checkScreen(area)
            send(.leftMouseUp, 848, y + 57)
            try await checkScreen(area)
        }
        try property("MARKER_MODE_LINE")
        stroke(890, 390)
        try property("AREA_HIGHLIGHTER")
        stroke(890, 490)
        try property("MAC_MARKER_FREEHAND")
        send(.leftMouseDown, 400, 615)
        send(.leftMouseDragged, 501, 617)
        send(.leftMouseUp, 644, 616)
        let line = session.history.annotations.last!.raw
        try requireAnnotation(line.npt == 2 && line.pt[0].y == line.pt[1].y, "marker straighten")
        try choose(T_MOSAIC)
        for (index, key) in ["MOSAIC_PIXELATE", "MOSAIC_GAUSSIAN", "MOSAIC_BRUSH_LABEL"].enumerated() {
            if session.hasSelection { session.selectTool(T_MOSAIC) }
            try property(key)
            stroke(180 + index * 220, 660)
        }
        try choose(T_SPOT)
        stroke(98, 85)
        stroke(352, 81)
        send(.leftMouseDown, 152, 184)
        send(.leftMouseDragged, 392, 480)
        try await Task.sleep(for: .milliseconds(50))
        overlay.escape()
        send(.leftMouseUp, 392, 480)
        try requireAnnotation(!session.isDrawing && session.history.annotations.count == 21, "cancel live spot")
        try choose(T_LENS)
        stroke(800, 244)
        try requireAnnotation(session.history.annotations.count == 22 && !session.isDrawing, "desktop strokes")
        try choose(T_PEN)
        try await checkScreen(CGRect(x: 70, y: 76, width: 1020, height: 674))
        try checkBars(toolbar)
        print("LIVE \(screen.localizedName) \(width)x\(height) \(scale)x safeTop=\(screen.safeAreaInsets.top) pid=\(getpid()) idle")
        fflush(stdout)
        try await Task.sleep(for: .seconds(12))
        let png = URL(filePath: "build/s2a-desktop-\(getpid()).png")
        defer { try? FileManager.default.removeItem(at: png) }
        overlay.onSave = { image, _ in
            try MicaSurface.writeImage(image, format: .png, to: png)
            return false
        }
        overlay.pasteboard = board
        try press(toolbar.main.buttons.first { $0.tag == -3 }!)
        let file = try Data(contentsOf: png)
        try press(toolbar.main.buttons.first { $0.tag == -5 }!)
        let clipboard = board.data(forType: .png)!
        for data in [file, clipboard] {
            let image = CGImageSourceCreateImageAtIndex(CGImageSourceCreateWithData(data as CFData, nil)!, 0, nil)!
            let decoded = MicaSurface.copyToOwnedImg(image)!
            let expected = MicaSurface.copyToOwnedImg(session.exportImage()!)!
            let match = withExtendedLifetime((decoded, expected)) {
                memcmp(decoded.img.raw.px, expected.img.raw.px, width * height * 4) == 0
            }
            let source = expected.colorSpace.copyICCData()! as Data
            // ImageIO can report canonical Display P3 for a PNG carrying the panel's full LCD profile.
            guard let type = data.range(of: Data("iCCP".utf8)),
                  let endName = data[type.upperBound...].firstIndex(of: 0) else {
                throw AnnotationFailure(check: "missing iCCP")
            }
            let length = data[(type.lowerBound - 4)..<type.lowerBound].reduce(0) { $0 * 256 + Int($1) }
            let deflate = data[(endName + 4)..<(type.upperBound + length - 4)]
            let profile = try (deflate as NSData).decompressed(using: .zlib) as Data
            try requireAnnotation(profile == source && image.width == width && image.height == height && match,
                                  "PNG pixels or embedded ICC")
            print("PNG \(width)x\(height), embedded ICC \(profile.count) bytes, source ICC and pixels identical")
        }
        try requireAnnotation(!panel.isVisible && overlay.editor == nil && session.ioSurface == nil, "desktop teardown")
        print("PASS \(scale)x desktop 9 tools, 8 arrowheads, marker/mosaic ×3, two spots, 180 pen + 180 marker events, wheel, picker, safe bars, live/committed screen samples and saved/private pasteboard PNG identical")
    }
}

@MainActor private struct EditCheck {
    let panel: OverlayPanel
    let editor: AnnotationSession
    let origin: CGPoint
    let desktop: Bool

    func mouse(_ type: NSEvent.EventType, _ point: CGPoint, flags: NSEvent.ModifierFlags = [], clicks: Int = 1) {
        let location = CGPoint(x: origin.x + point.x, y: panel.frame.height - origin.y - point.y)
        let event = NSEvent.mouseEvent(with: type, location: location, modifierFlags: flags,
                                      timestamp: ProcessInfo.processInfo.systemUptime, windowNumber: panel.windowNumber,
                                      context: nil, eventNumber: 0, clickCount: clicks, pressure: 1)!
        if desktop && type == .mouseMoved {
            panel.canvas.mouseMoved(with: event)
            return
        }
        if desktop {
            NSApp.sendEvent(event)
            return
        }
        editor.handle(event, at: point)
    }

    func drag(_ start: CGPoint, _ end: CGPoint, _ flags: NSEvent.ModifierFlags = []) {
        mouse(.leftMouseDown, start, flags: flags)
        mouse(.leftMouseDragged, end, flags: flags)
        mouse(.leftMouseUp, end, flags: flags)
    }

    func key(_ code: Int, _ flags: NSEvent.ModifierFlags = []) throws {
        let event = NSEvent.keyEvent(with: .keyDown, location: .zero, modifierFlags: flags,
                                    timestamp: ProcessInfo.processInfo.systemUptime, windowNumber: panel.windowNumber,
                                    context: nil, characters: "", charactersIgnoringModifiers: "",
                                    isARepeat: false, keyCode: UInt16(code))!
        if desktop {
            NSApp.sendEvent(event)
            return
        }
        try requireAnnotation(editor.keyDown(event), "key \(code)")
    }

    func property(_ key: String) throws {
        guard let button = editor.toolbar.properties?.buttons.first(where: { $0.toolTip == L10n.tr(key) })
        else { throw AnnotationFailure(check: key) }
        try press(button)
    }

    func handle(_ index: Int) throws -> CGPoint {
        guard let selected = editor.selected else { throw AnnotationFailure(check: "missing selection for \(index)") }
        let handles = editor.tester.handles(selected.raw)
        try requireAnnotation(handles.indices.contains(index), "handle \(index)")
        let p = handles[index].center
        return CGPoint(x: CGFloat(p.x) / editor.scale, y: CGFloat(p.y) / editor.scale)
    }

    func wheel(_ steps: Int32, at point: CGPoint) {
        let wheel = CGEvent(scrollWheelEvent2Source: nil, units: .line, wheelCount: 1, wheel1: steps, wheel2: 0, wheel3: 0)!
        if desktop {
            let frame = DisplayGeometry(screens: NSScreen.screens).toQuartz(panel.frame)
            wheel.location = CGPoint(x: frame.minX + origin.x + point.x, y: frame.minY + origin.y + point.y)
            mouse(.mouseMoved, point)
            panel.canvas.scrollWheel(with: NSEvent(cgEvent: wheel)!)
            return
        }
        editor.handle(NSEvent(cgEvent: wheel)!, at: point)
    }

    func pixels() -> Data {
        let image = MicaSurface.copyToOwnedImg(editor.exportImage()!)!.img
        return withExtendedLifetime(image) { Data(bytes: image.raw.px, count: Int(image.raw.w * image.raw.h) * 4) }
    }

    func exercise() throws {
        let scale = Int32(editor.scale)
        let config = AnnotationConfig.shared
        config.fill = 0
        config.stroke = 0
        config[size: T_RECT] = 4
        config[color: T_RECT] = 0xef4444
        config[size: T_MOSAIC] = 10
        let initial = MicaSurface.copyToOwnedImg(editor.exportImage()!)!.img
        var frames = [pixels()]
        func checkpoint(_ name: String) throws {
            let actual = pixels()
            let reference = initial.copy()!
            DrawQueue.sync {
                reference.withSurf { editor.renderer.replay(editor.history.annotations, on: $0) }
            }
            let same = actual.withUnsafeBytes { memcmp($0.baseAddress!, reference.raw.px, actual.count) == 0 }
            try requireAnnotation(same && actual != frames.last, "step \(frames.count) \(name), reference and change")
            frames.append(actual)
        }
        func shiftHandle(_ index: Int, _ x: CGFloat, _ y: CGFloat) throws {
            let p = try handle(index)
            drag(p, CGPoint(x: p.x + x, y: p.y + y))
            try checkpoint("handle \(index)")
        }
        let toolbar = editor.toolbar
        try press(toolbar.main.buttons[0])
        drag(CGPoint(x: 45, y: 45), CGPoint(x: 195, y: 140))
        try checkpoint("add rectangle")
        try press(toolbar.main.buttons[0])
        drag(CGPoint(x: 84, y: 45), CGPoint(x: 90, y: 52))
        try requireAnnotation(editor.picked == 0 && editor.selected!.raw.pt[0].x == 51 * scale, "select existing and move")
        try checkpoint("move")
        for i in 0..<8 {
            let dx: CGFloat = [0, 3, 5].contains(i) ? -5 : 5
            let dy: CGFloat = i < 3 ? -5 : 5
            try shiftHandle(i, dx, dy)
        }
        try shiftHandle(8, -120, 0)
        let box = AnnotationRenderer.box(editor.selected!.raw)
        try requireAnnotation(editor.selected!.raw.radius == DrawQueue.sync { ov_max_radius(box) }, "radius maximum")
        try shiftHandle(8, 100, 0)
        try requireAnnotation(editor.selected!.raw.radius == 0, "radius minimum")
        try shiftHandle(8, -15, 0)
        try requireAnnotation(editor.selected!.raw.radius == 15 * scale, "radius in range")
        print("PASS \(scale)x select, move, eight resize handles, radius 0...ov_max_radius and independent handle layer")
        try property("#2563EB")
        try checkpoint("color")
        try property("TIP_SIZE0")
        try press(toolbar.popup!.buttons[2])
        try checkpoint("thickness")
        try property("SHAPE_FILL")
        try checkpoint("fill")
        try property("SHAPE_OUTLINE")
        try checkpoint("outline")
        try press(toolbar.main.buttons[3])
        drag(CGPoint(x: 40, y: 200), CGPoint(x: 250, y: 200))
        try checkpoint("arrow")
        try requireAnnotation(editor.selected?.raw.cap == 2, "initial 2-point allocation")
        try shiftHandle(2, 0, -34)
        try requireAnnotation(editor.selected?.raw.cap == 4 && editor.selected?.raw.npt == 4, "C grow CTRL_A")
        try shiftHandle(3, 0, 38)
        try requireAnnotation(editor.selected?.raw.pt[2].y == 238 * scale, "CTRL_B")
        let start = try handle(0)
        mouse(.leftMouseDown, start, clicks: 2)
        mouse(.leftMouseUp, start, clicks: 2)
        try requireAnnotation(editor.selected?.raw.npt == 2 && editor.selected?.raw.pt[1].x == 250 * scale, "straighten")
        try checkpoint("straighten")
        try shiftHandle(3, 0, 45)
        try requireAnnotation(editor.selected?.raw.npt == 4, "bend CTRL_B")
        print("PASS \(scale)x CTRL_A C mem_grow cap 2 -> 4, CTRL_B, double-click 4 -> 2, CTRL_B 2 -> 4")
        try property("ARROW_DASHED")
        try checkpoint("dashed")
        try property("GRADIENT_STROKE")
        try checkpoint("gradient")
        try property("ARROW_STYLE")
        try press(toolbar.popup!.buttons[6])
        try checkpoint("arrow head")
        try property("TIP_SIZE0")
        try press(toolbar.popup!.buttons[1])
        try checkpoint("arrow size")
        config.mosaic = MOSAIC_BLUR
        try press(toolbar.main.buttons[6])
        drag(CGPoint(x: 93, y: 25), CGPoint(x: 176, y: 166), .option)
        try checkpoint("blur")
        try press(toolbar.main.buttons.first { $0.tag == T_LENS }!)
        drag(CGPoint(x: 102, y: 36), CGPoint(x: 172, y: 114), .option)
        try checkpoint("lens")
        try press(toolbar.main.buttons.first { $0.tag == T_LENS }!)
        wheel(1, at: CGPoint(x: 99, y: 80))
        try requireAnnotation(editor.picked == 2 && editor.selected?.raw.size == 11 * scale, "hover blur wheel, pick \(String(describing: editor.picked)) size \(String(describing: editor.selected?.raw.size))")
        try checkpoint("blur intensity under lens")
        drag(CGPoint(x: 75, y: 39), CGPoint(x: 78, y: 43))
        try requireAnnotation(editor.picked == 0, "lower rectangle")
        try checkpoint("rebake blur and lens")
        let previous = editor.selected!.raw.pt[0]
        try key(kVK_LeftArrow, .shift)
        for _ in 0..<6 { try key(kVK_RightArrow) }
        try key(kVK_DownArrow)
        let nudged = editor.selected!.raw.pt[0]
        try requireAnnotation(nudged.x == previous.x - 4 && nudged.y == previous.y + 1, "physical nudge")
        try checkpoint("eight nudges")
        try key(kVK_ANSI_Z, .command)
        try requireAnnotation(pixels() == frames[30], "merged nudge")
        try key(kVK_ANSI_Z, [.command, .shift])
        try requireAnnotation(pixels() == frames[31], "redo nudge")
        try press(toolbar.main.buttons[1])
        for i in 0..<8 {
            let x = 290 + i % 4 * 43, y = 48 + i / 4 * 54
            drag(CGPoint(x: x, y: y), CGPoint(x: x + 35, y: y + 40), .option)
            try checkpoint("ellipse \(i)")
            try property(i.isMultiple(of: 2) ? "#16A34A" : "#F59E0B")
            try checkpoint("ellipse color \(i)")
        }
        try press(toolbar.main.buttons[2])
        drag(CGPoint(x: 288, y: 206), CGPoint(x: 441, y: 261), .option)
        try checkpoint("line")
        try shiftHandle(1, -30, 10)
        try requireAnnotation(panel.canvas.annotationLayer?.sublayers?.contains {
            ($0 as? CAShapeLayer)?.path?.isEmpty == false
        } == true, "visible UI handles at export")
        try key(kVK_ForwardDelete)
        try checkpoint("delete")
        try requireAnnotation(frames.count == 51, "50 steps")
        for i in (0..<50).reversed() {
            try requireAnnotation(editor.history.canUndo, "missing undo \(i)")
            try key(kVK_ANSI_Z, .command)
            try requireAnnotation(pixels() == frames[i], "undo \(i)")
        }
        try requireAnnotation(!editor.history.canUndo && !editor.hasMarks, "undo to empty")
        for i in 1...50 {
            try requireAnnotation(editor.history.canRedo, "missing redo \(i)")
            try key(i.isMultiple(of: 2) ? kVK_ANSI_Z : kVK_ANSI_Y, i.isMultiple(of: 2) ? [.command, .shift] : .control)
            try requireAnnotation(pixels() == frames[i], "redo \(i)")
        }
        try requireAnnotation(!editor.history.canRedo, "redo to top")
        print("PASS \(scale)x 50 edits, styles, blur/lens replay, 8 nudges -> 1 edit, delete, 50 undo + 50 redo byte-identical at every step, zero UI pixels in exports")
    }
}

@MainActor private func checkS2B(suite: String) throws {
    let defaults = AppConfig.shared.defaults
    let saved = defaults.persistentDomain(forName: suite)
    defaults.removePersistentDomain(forName: suite)
    defer { defaults.setPersistentDomain(saved ?? [:], forName: suite) }
    let space = CGColorSpace(name: CGColorSpace.displayP3)!
    func image(_ width: Int, _ height: Int) -> OwnedImg {
        let img = OwnedImg(width: width, height: height)!
        for i in 0..<(width * height) { img.raw.px[i] = 0xff000000 | (UInt32(i) &* 0x71653 & 0xffffff) }
        return img
    }
    let panel = OverlayPanel()
    panel.setFrame(CGRect(x: 0, y: 0, width: 1100, height: 760), display: false)
    defer { panel.park() }
    for scale in [1, 2] {
        let base = image(480 * scale, 320 * scale)
        let editor = AnnotationSession(baseImg: base, colorSpace: space, scale: CGFloat(scale),
                                       annotations: [], isPictureMode: false)!
        let area = CGRect(x: 120, y: 100, width: 480, height: 320)
        panel.canvas.mount(editor, rect: area, controls: true, safeTop: 0)
        func point(_ x: Int, _ y: Int) -> POINT { POINT(x: Int32(x * scale), y: Int32(y * scale)) }
        func item(_ tool: Int32, _ start: Int, _ end: Int) -> OwnedAnno {
            let a = OwnedAnno()
            a.raw.tool = tool
            a.raw.size = Int32(4 * scale)
            a.setPoints([point(start, start), point(end, end)])
            return a
        }
        let tester = editor.tester
        let spot = item(T_SPOT, 20, 250)
        for tool in [T_RECT, T_ELLIPSE] {
            let a = item(tool, 60, 180)
            try requireAnnotation(tester.hit([a], at: point(120, 120)) == nil &&
                                  tester.hit([a], at: point(120, 60)) == 0 &&
                                  tester.hit([a], at: point(120, 51)) == nil, "outline \(tool)")
            try requireAnnotation(tester.hit([a, spot], at: point(120, 60)) == 0 &&
                                  tester.hit([a, spot], at: point(120, 20)) == 1 &&
                                  tester.hit([a, spot], at: point(120, 120)) == 1, "spot Z order")
        }
        for head in ARROW_HEAD_TRIANGLE...ARROW_HEAD_DOT {
            let arrow = item(T_ARROW, 10, 200)
            arrow.raw.stroke = head << STROKE_HEAD_SHIFT
            try requireAnnotation(tester.hit([arrow, spot], at: point(80, 80)) == 0, "arrow \(head)")
        }
        print("PASS \(scale)x hollow rectangle/ellipse inside missed, strokes hit, 8 arrow heads, spot edge first and interior last")
        let driver = EditCheck(panel: panel, editor: editor, origin: area.origin, desktop: false)
        try driver.exercise()
        editor.teardown()
        panel.canvas.unmount()
    }

    let full = image(640, 400)
    let frozen = MicaSurface.makeCGImage(from: full, colorSpace: space)!
    let screen = CGRect(x: -640, y: -80, width: 640, height: 400)
    let snap = DisplaySnapshot(displayID: 1, appKitFrame: screen, quartzFrame: screen, safeTopInset: 0, scale: 1,
                               colorSpace: .displayP3, cgImage: frozen)
    let initial = CGRect(x: -510, y: 0, width: 280, height: 200)
    func crop(_ rect: CGRect) -> OwnedImg? {
        MicaSurface.cropSelection(rect, from: [snap]).flatMap { MicaSurface.copyToOwnedImg($0.image)?.img }
    }
    func session() -> AnnotationSession {
        let editor = AnnotationSession(baseImg: crop(initial)!, colorSpace: space, scale: 1,
                                       annotations: [], isPictureMode: false)!
        editor.attach(AnnotationDesktop(initial: initial, bounds: screen, frozen: crop, windowAt: { _ in initial }))
        return editor
    }
    defaults.set(false, forKey: "anno_clip_selection")
    let editor = session()
    defer { editor.teardown() }
    let driver = EditCheck(panel: panel, editor: editor, origin: .zero, desktop: false)
    editor.selectTool(T_RECT)
    editor.setColor(0xef4444)
    driver.drag(CGPoint(x: 80, y: 90), CGPoint(x: -50, y: -36))
    let mark = editor.history.annotations[0]
    let outside = mark.raw.pt[1]
    try requireAnnotation(outside.x == -50 && outside.y == -36 && editor.canvasRect.left == -50, "outside")
    let expanded = initial.insetBy(dx: -60, dy: -50)
    editor.setSelection(initial.insetBy(dx: -40, dy: -30), final: false)
    editor.setSelection(expanded, final: true)
    let result = MicaSurface.copyToOwnedImg(editor.exportImage()!)!.img
    try requireAnnotation(result.raw.px[14 * 400 + 10] == 0xffef4444 &&
                          result.raw.px[2 * 400 + 2] == full.raw.px[32 * 640 + 72] &&
                          mark.raw.pt[1].x == outside.x && mark.raw.pt[1].y == outside.y, "anchored expansion")
    let smaller = initial.insetBy(dx: 15, dy: 25)
    editor.setSelection(smaller, final: true)
    let output = editor.exportImage()!
    try requireAnnotation(output.width == 250 && output.height == 150, "shrunk export")
    editor.undo()
    try requireAnnotation(editor.history.selection == expanded, "undo shrink")
    editor.undo()
    try requireAnnotation(editor.history.selection == initial, "undo one drag")
    editor.redo()
    editor.redo()
    try requireAnnotation(editor.history.selection == smaller && mark.raw.pt[1].x == -50, "redo selection")
    print("PASS clip=false, negative desktop origin, frozen background and mark fixed, OP_SEL undo/redo, export 250x150")

    defaults.set(true, forKey: "anno_clip_selection")
    for mode in [AnnotationConfig.Reedit.on, .off, .never, .textOnly] {
        defaults.set(mode.rawValue, forKey: "anno_reedit")
        let edit = session()
        defer { edit.teardown() }
        let test = EditCheck(panel: panel, editor: edit, origin: .zero, desktop: false)
        edit.selectTool(T_RECT)
        test.drag(CGPoint(x: 32, y: 32), CGPoint(x: 360, y: 260))
        let item = edit.history.annotations[0]
        try requireAnnotation(edit.hasSelection == (mode != .never) && item.raw.pt[1].x == 279 &&
                              item.raw.pt[1].y == 199, "new selection and clip")
        edit.selectTool(T_NONE)
        test.drag(CGPoint(x: 75, y: 32), CGPoint(x: 70, y: 30))
        try requireAnnotation(edit.hasSelection == (mode == .on) &&
                              mode.allows(T_TEXT) == (mode == .on || mode == .textOnly), "mode \(mode)")
        try test.key(kVK_ANSI_E, .command)
        let enabled = mode == .off || mode == .never
        try requireAnnotation(edit.reedit == (enabled ? .on : .never) && !edit.hasSelection, "Cmd E")
        try test.key(kVK_ANSI_E, .control)
        try requireAnnotation(edit.reedit == (enabled ? .never : .on) &&
                              defaults.string(forKey: "anno_reedit") == mode.rawValue, "Ctrl E temporary")
    }
    print("PASS clip=true, on/off/never/text_only, temporary Cmd E and Ctrl E")
    defaults.set("on", forKey: "anno_reedit")
    defaults.set(true, forKey: "anno_capture_remember_tool")
    let pen = session()
    pen.selectTool(T_PEN)
    pen.teardown()
    let remembered = session()
    defer { remembered.teardown() }
    try requireAnnotation(remembered.toolbar.tool == T_PEN && defaults.string(forKey: "anno_last_tool") == "pen",
                          "remember tool")
    print("PASS remembered pen restored on next capture")
}

@MainActor private func checkS2BDesktop(suite: String) async throws {
    let defaults = AppConfig.shared.defaults
    let saved = defaults.persistentDomain(forName: suite)
    defaults.removePersistentDomain(forName: suite)
    defer { defaults.setPersistentDomain(saved ?? [:], forName: suite) }
    let coordinator = CaptureCoordinator()
    let screens = NSScreen.screens
    let geometry = DisplayGeometry(screens: screens)
    coordinator.startCapture()
    let deadline = ContinuousClock.now + .seconds(8)
    while NSApp.windows.compactMap({ $0 as? OverlayPanel }).filter(\.isVisible).count < screens.count {
        if .now > deadline { throw AnnotationFailure(check: "desktop capture") }
        try await Task.sleep(for: .milliseconds(20))
    }
    let panels = NSApp.windows.compactMap { $0 as? OverlayPanel }.filter(\.isVisible)
    let overlay = panels[0].canvas.session!
    defer { overlay.teardown() }
    try await Task.sleep(for: .milliseconds(100))
    var marked = false
    for panel in panels {
        let screen = panel.screen!
        let frame = geometry.toQuartz(screen.frame)
        let scale = screen.backingScaleFactor
        panel.makeKey()
        func send(_ type: NSEvent.EventType, _ p: CGPoint) {
            let location = CGPoint(x: p.x, y: frame.height - p.y)
            NSApp.sendEvent(NSEvent.mouseEvent(with: type, location: location, modifierFlags: [],
                                              timestamp: ProcessInfo.processInfo.systemUptime,
                                              windowNumber: panel.windowNumber, context: nil,
                                              eventNumber: 0, clickCount: 1, pressure: 1)!)
        }
        func select(_ rect: CGRect) throws -> EditCheck {
            send(.leftMouseDown, rect.origin)
            send(.leftMouseDragged, CGPoint(x: rect.maxX, y: rect.maxY))
            send(.leftMouseUp, CGPoint(x: rect.maxX, y: rect.maxY))
            guard let editor = overlay.editor as? AnnotationSession else { throw AnnotationFailure(check: "desktop select") }
            return EditCheck(panel: panel, editor: editor, origin: rect.origin, desktop: true)
        }
        let area = CGRect(x: 130, y: 150, width: 480, height: 320)
        let driver = try select(area)
        try driver.exercise()
        print("PASS desktop \(screen.localizedName) \(Int(scale))x AppKit selection, handles, styles, wheel, Cmd Z / Shift Cmd Z")
        let previous = driver.editor.history.selection
        driver.drag(CGPoint(x: 480, y: 160), CGPoint(x: 514, y: 160))
        try requireAnnotation(driver.editor.history.selection.width == 514, "resize selection")
        try driver.key(kVK_ANSI_Z, .control)
        try requireAnnotation(driver.editor.history.selection == previous, "selection undo")
        try driver.key(kVK_ANSI_Y, .command)
        try requireAnnotation(driver.editor.history.selection.width == 514, "selection redo")
        overlay.rightClick()
        let keys = [kVK_ANSI_1, kVK_ANSI_2, kVK_ANSI_3, kVK_ANSI_4, kVK_ANSI_5,
                    kVK_ANSI_6, kVK_ANSI_7, kVK_ANSI_8, kVK_ANSI_9]
        for (i, key) in keys.enumerated() {
            send(.mouseMoved, CGPoint(x: 420, y: 300))
            try driver.key(key, .command)
            guard let edit = overlay.editor as? AnnotationSession else { throw AnnotationFailure(check: "Cmd \(i + 1)") }
            let buttons = edit.toolbar.main.buttons
            try requireAnnotation(edit.toolbar.tool == AnnotationToolbarView.tools[i] &&
                                  buttons[i].toolTip!.hasSuffix("⌘\(i + 1)") &&
                                  buttons.first { $0.tag == -1 }!.toolTip!.hasSuffix("⌘Z") &&
                                  buttons.first { $0.tag == -2 }!.toolTip!.hasSuffix("⇧⌘Z"),
                                  "tool \(i + 1) shortcut and hints")
            try driver.key(keys[(i + 1) % 9], .control)
            try requireAnnotation(edit.toolbar.tool == AnnotationToolbarView.tools[(i + 1) % 9], "control tool")
            overlay.rightClick()
        }
        print("PASS \(Int(scale))x PH_SELECT Cmd 1...9 -> PH_EDIT, Ctrl 1...9, localized hints, selection drag undo/redo")
        for mode in ["cross_dot", "cross", "dot"] {
            defaults.set(mode, forKey: "anno_pen_cursor")
            let pen = try select(area)
            try pen.key(kVK_ANSI_5, .command)
            let at = CGPoint(x: 70, y: 70)
            pen.mouse(.mouseMoved, at)
            let before = NSCursor.current
            let width = pen.editor.propertySize
            pen.wheel(2, at: at)
            let after = NSCursor.current
            try requireAnnotation(pen.editor.propertySize == width + 2, "pen wheel \(mode)")
            if mode == "cross" {
                try requireAnnotation(before === NSCursor.crosshair && after === NSCursor.crosshair, "cross")
            }
            if mode != "cross" {
                try requireAnnotation(before !== after && after !== NSCursor.crosshair &&
                                      before.image.tiffRepresentation != after.image.tiffRepresentation,
                                      "live circle \(mode)")
            }
            overlay.rightClick()
        }
        print("PASS \(Int(scale))x cross_dot / cross / dot system cursor and wheel width")
        if !marked {
            search: for y in stride(from: 120, to: Int(frame.height) - 120, by: 60) {
                for x in stride(from: 120, to: Int(frame.width) - 120, by: 60) {
                    let point = CGPoint(x: x, y: y)
                    let global = CGPoint(x: point.x + frame.minX, y: point.y + frame.minY)
                    guard let candidate = overlay.window(at: global), candidate.width >= 60, candidate.height >= 60 else { continue }
                    let rect = CGRect(x: x - 90, y: y - 80, width: 180, height: 160)
                    let mark = try select(rect)
                    try mark.key(kVK_ANSI_1, .command)
                    let local = CGPoint(x: 90, y: 80)
                    mark.mouse(.rightMouseDown, local)
                    try requireAnnotation(mark.editor.isDrawing && !mark.editor.hasMarks, "right preview")
                    overlay.escape()
                    mark.mouse(.rightMouseUp, local)
                    try requireAnnotation(!mark.editor.isDrawing && !mark.editor.hasMarks, "quick Escape")
                    mark.mouse(.rightMouseDown, local)
                    mark.mouse(.rightMouseDragged, CGPoint(x: -15, y: 80))
                    mark.mouse(.rightMouseUp, CGPoint(x: -15, y: 80))
                    try requireAnnotation(!mark.editor.hasMarks && overlay.editor === mark.editor, "quick outside cancel")
                    mark.mouse(.rightMouseDown, local)
                    mark.mouse(.rightMouseDragged, local)
                    mark.mouse(.rightMouseUp, local)
                    let selected = mark.editor.history.selection
                    let expected = candidate.intersection(selected).offsetBy(dx: -selected.minX, dy: -selected.minY)
                    guard let item = mark.editor.selected else { throw AnnotationFailure(check: "right commit") }
                    let actual = DisplayPx(clip: AnnotationRenderer.box(item.raw)).rect
                    try requireAnnotation(actual == expected.applying(CGAffineTransform(scaleX: scale, y: scale)),
                                          "candidate intersection \(actual) vs \(expected)")
                    print("PASS desktop WindowCandidate right preview, Esc and outside cancellation, release \(Int(actual.width))x\(Int(actual.height)) px")
                    overlay.rightClick()
                    marked = true
                    break search
                }
            }
        }
    }
    try requireAnnotation(marked, "no desktop window candidate")
}

@MainActor private func checkS2C(suite: String) throws {
    let defaults = AppConfig.shared.defaults
    let saved = defaults.persistentDomain(forName: suite)
    defaults.removePersistentDomain(forName: suite)
    defer { defaults.setPersistentDomain(saved ?? [:], forName: suite) }
    let sample = "中文 A\n日本語 B\n한국어 \u{1F600}"
    let text = OwnedAnno()
    text.raw.tool = T_TEXT
    text.raw.color = 0xff0000
    text.text = sample
    text.fontName = "PingFang SC"
    text.appendPoint(POINT(x: 32, y: 32))
    let clone = text.clone()
    text.text = "红色 Red"
    try requireAnnotation(clone.text.utf16.elementsEqual(sample.utf16) && clone.raw.ntext == sample.utf16.count &&
                          clone.raw.text != text.raw.text && clone.raw.text[sample.utf16.count] == 0, "UTF-16 clone")
    print("PASS UTF-16 Chinese, Japanese, Korean, emoji surrogate pair, line feeds and deep copy")

    let space = CGColorSpace(name: CGColorSpace.sRGB)!
    for scale in [1, 2] {
        let width = 920 * scale, height = 600 * scale
        let base = OwnedImg(width: width, height: height)!
        memset(base.raw.px, 255, width * height * 4)
        text.raw.size = Int32(24 * scale)
        func render(_ style: Int32) -> OwnedImg {
            text.textStyle = style
            let image = base.copy()!
            DrawQueue.sync {
                image.withSurf { AnnotationTextRenderer(text).draw(at: text.raw.pt[0], on: $0) }
            }
            return image
        }
        let bold = render(OwnedAnno.bold)
        let tilted = render(OwnedAnno.bold | OwnedAnno.italic)
        let marked = render(OwnedAnno.bold | OwnedAnno.italic | OwnedAnno.underline)
        let layout = AnnotationTextRenderer(text)
        let shear = CTFontGetMatrix(layout.font).c
        try requireAnnotation(abs(shear - 0.212556) < 0.00001 && CTFontGetSymbolicTraits(layout.font).contains(.traitBold),
                              "PingFang SC bold shear \(shear)")
        var edges = 0, changed = 0, slanted = 0, underline = 0
        for i in 0..<(width * height) {
            let pixel = marked.raw.px[i]
            if bold.raw.px[i] != tilted.raw.px[i] { slanted += 1 }
            if marked.raw.px[i] != tilted.raw.px[i] && i / width > 32 + Int(layout.ascentPx) { underline += 1 }
            if pixel == 0xffffffff { continue }
            let green = (pixel >> 8) & 255
            try requireAnnotation((pixel >> 16) == 0xffff && (pixel & 255) == green, "src-over \(String(pixel, radix: 16))")
            if green > 0 && green < 255 { edges += 1 }
            changed += 1
        }
        try requireAnnotation(edges > 0 && slanted > 0 && underline > Int(layout.widthPx / 2),
                              "edge \(edges) italic \(slanted) underline \(underline)")
        print("PASS \(scale)x red on white premultiplied src-over \(changed) changed, \(edges) edges, all R=255 G=B, PingFang SC bold shear=\(shear), italic delta=\(slanted), underline=\(underline)")

        let frame = CGRect(x: 0, y: 0, width: 920, height: 600)
        let overlay = OverlaySessionController()
        overlay.makeEditor = { AnnotationSession(baseImg: $0, colorSpace: $1, scale: $2, annotations: [], isPictureMode: false) }
        overlay.begin(geometry: DisplayGeometry(primaryHeight: frame.height), desktop: frame, mode: .selection)
        defer { overlay.teardown() }
        overlay.present(DisplaySnapshot(displayID: 1, appKitFrame: frame.offsetBy(dx: -12000, dy: -12000),
                                        quartzFrame: frame, safeTopInset: 0, scale: CGFloat(scale),
                                        colorSpace: .sRGB, cgImage: MicaSurface.makeCGImage(from: base, colorSpace: space)!))
        let panel = NSApp.windows.compactMap { $0 as? OverlayPanel }.first { $0.canvas.session === overlay }!
        @discardableResult
        func key(_ code: Int, _ flags: NSEvent.ModifierFlags = []) -> Bool {
            overlay.keyDown(NSEvent.keyEvent(with: .keyDown, location: .zero, modifierFlags: flags, timestamp: 0,
                                             windowNumber: panel.windowNumber, context: nil, characters: "",
                                             charactersIgnoringModifiers: "", isARepeat: false, keyCode: UInt16(code))!)
        }
        try requireAnnotation(key(kVK_ANSI_8, .command) && overlay.hasActiveEscapeHotKey, "Cmd 8 and Carbon")
        let session = overlay.editor as! AnnotationSession
        let driver = EditCheck(panel: panel, editor: session, origin: .zero, desktop: false)
        let config = AnnotationConfig.shared
        config[size: T_TEXT] = 24
        config.fontName = text.fontName
        config.textStyle = 0
        let point = CGPoint(x: 40, y: 50)
        driver.drag(point, point)
        guard let view = session.textEditor else { throw AnnotationFailure(check: "start text") }
        try requireAnnotation(session.isEditingText && !overlay.hasActiveEscapeHotKey && panel.firstResponder === view,
                              "editing / escape suspension")
        let keys: [(Int, NSEvent.ModifierFlags)] = [
            (kVK_ANSI_1, .command), (kVK_ANSI_2, .control), (kVK_ANSI_C, []), (kVK_ANSI_W, []),
            (kVK_ANSI_A, .command), (kVK_ANSI_C, .command), (kVK_ANSI_E, .command), (kVK_Delete, []),
            (kVK_Return, []), (kVK_LeftArrow, []), (kVK_ANSI_Equal, []), (kVK_ANSI_Z, .command)
        ]
        for (code, flags) in keys {
            try requireAnnotation(!key(code, flags), "key intercepted \(code)")
        }
        try requireAnnotation(session.toolbar.tool == T_TEXT && !overlay.isSampling && overlay.editor === session &&
                              session.history.selection == frame && session.reedit == .on, "typing isolation")
        view.setMarkedText("nihao", selectedRange: NSRange(location: 5, length: 0),
                           replacementRange: NSRange(location: NSNotFound, length: 0))
        try requireAnnotation(view.hasMarkedText() && !key(kVK_Return, .command) && !key(kVK_Escape), "marked keys")
        view.cancelOperation(nil)
        try requireAnnotation(!view.hasMarkedText() && view.string.isEmpty && session.isEditingText &&
                              !overlay.hasActiveEscapeHotKey, "marked Esc \(view.string)")
        try driver.property("ANNO_FONT")
        guard let scroll = session.toolbar.properties?.fontList,
              let list = scroll.documentView as? NSStackView else { throw AnnotationFailure(check: "font popup") }
        let families = list.arrangedSubviews.compactMap { $0 as? NSButton }
        try requireAnnotation(families.count > 20 && list.frame.height > scroll.frame.height &&
                              panel.firstResponder === view, "font popup focus")
        try press(families.first { $0.identifier?.rawValue == "PingFang SC" }!)
        try requireAnnotation(view.item.fontName == "PingFang SC" && panel.firstResponder === view, "font selection")
        try driver.property("TIP_TEXT_OPT")
        driver.wheel(1, at: point)
        try requireAnnotation(session.propertySize == 25 && view.item.raw.size == 25 * scale, "text wheel")
        try press(session.toolbar.popup!.buttons.first { $0.tag == 24 }!)
        view.insertText(sample, replacementRange: view.selectedRange())
        view.breakUndoCoalescing()
        view.undoManager!.removeAllActions()
        view.insertText("!", replacementRange: view.selectedRange())
        view.undoManager!.undo()
        try requireAnnotation(view.string == sample && !session.history.canUndo, "inline undo \(view.string) redo=\(view.undoManager!.canRedo)")
        try requireAnnotation(key(kVK_ANSI_B, .command) && key(kVK_ANSI_I, .control) && key(kVK_ANSI_U, .command),
                              "B/I/U")
        let metrics = AnnotationTextRenderer(view.item)
        let manager = view.layoutManager!
        manager.ensureLayout(for: view.textContainer!)
        var row = 0
        var worst: CGFloat = 0
        manager.enumerateLineFragments(forGlyphRange: NSRange(location: 0, length: manager.numberOfGlyphs)) {
            rect, _, _, range, _ in
            let top = rect.minY * session.scale
            let baseline = top + manager.location(forGlyphAt: range.location).y * session.scale
            let expected = CGFloat(row) * metrics.lineHeightPx
            worst = max(worst, abs(top - expected), abs(baseline - (expected + metrics.ascentPx)))
            row += 1
        }
        let editorFont = view.typingAttributes[.font] as! NSFont
        try requireAnnotation(row == 3 && worst <= 0.5 && abs(CTFontGetMatrix(editorFont).c - shear) < 0.00001,
                              "rows \(row), line delta \(worst), editor shear \(CTFontGetMatrix(editorFont).c)")
        print("PASS \(scale)x TextKit 1 vs Core Text \(row) rows, height \(metrics.lineHeightPx) px, max top/baseline error \(worst) px, editor shear \(shear)")
        view.cancelOperation(nil)
        try requireAnnotation(overlay.hasActiveEscapeHotKey && !session.isEditingText &&
                              session.history.annotations.first?.text == sample, "unmarked Esc commit")
        print("PASS \(scale)x Carbon Esc suspended, Cmd 1/Ctrl 2/C/W and editing keys isolated, nihao Esc discarded, second Esc committed and restored Carbon")
        let committed = driver.pixels()
        driver.mouse(.leftMouseDown, point, clicks: 2)
        try requireAnnotation(session.isEditingText && driver.pixels() != committed, "hide old text")
        session.textEditor!.string = ""
        try requireAnnotation(key(kVK_Return, .command) && !session.hasMarks, "empty text deletes")
        session.undo()
        try requireAnnotation(driver.pixels() == committed, "restore text")
        session.undo()
        try requireAnnotation(key(kVK_ANSI_9, .control) && session.toolbar.tool == T_NUMBER, "Ctrl 9")
        try driver.checkCallouts()
    }
}

extension EditCheck {
    func checkCallouts() throws {
        let config = AnnotationConfig.shared
        config.numberStyle = NUM_STYLE_OUTLINE
        config.textStyle = 0
        config.numberTextColor = nil
        config[size: T_NUMBER] = 13
        let first = CGPoint(x: 80, y: 100), second = CGPoint(x: 80, y: 210), third = CGPoint(x: 80, y: 330)
        func click(_ p: CGPoint, count: Int = 1) {
            mouse(.leftMouseDown, p, clicks: count)
            mouse(.leftMouseUp, p, clicks: count)
        }
        var items: [OwnedAnno] { editor.history.annotations }
        var numbers: [Int32] { items.map(\.number) }
        click(first)
        try requireAnnotation(editor.selected?.numberStyle == NUM_STYLE_OUTLINE, "outline")
        editor.textEditor!.insertText(" \n ", replacementRange: editor.textEditor!.selectedRange())
        click(second)
        click(third)
        try requireAnnotation(numbers == [1, 2] && items.allSatisfy { $0.numberStyle == NUM_STYLE_PLAIN } &&
                              editor.isEditingText && editor.displayedNumber == 3, "blank passthrough \(numbers)")
        try property("NUM_STYLE_CARD")
        editor.setNumberTextColor(0xfe1234)
        editor.textEditor!.insertText("三 Three", replacementRange: editor.textEditor!.selectedRange())
        editor.textEditor!.cancelOperation(nil)
        try requireAnnotation(numbers == [1, 2, 3] && items[2].numberStyle == NUM_STYLE_CARD &&
                              items[2].numberTextColor == 0xfe1234, "card and RGB")
        click(second, count: 2)
        try property("NUM_STYLE_OUTLINE")
        editor.textEditor!.insertText("二 Two", replacementRange: editor.textEditor!.selectedRange())
        editor.textEditor!.cancelOperation(nil)
        try requireAnnotation(items[1].numberStyle == NUM_STYLE_OUTLINE, "edit outline")
        let before = pixels()
        click(second)
        try key(kVK_Delete)
        let after = pixels()
        try requireAnnotation(numbers == [1, 2] && items[1].text == "三 Three" && editor.displayedNumber == 3,
                              "delete renumber")
        editor.undo()
        try requireAnnotation(numbers == [1, 2, 3] && items[1].text == "二 Two" && items[2].text == "三 Three" &&
                              pixels() == before, "OP_DEL_RENUM undo")
        editor.redo()
        try requireAnnotation(numbers == [1, 2] && pixels() == after, "OP_DEL_RENUM redo")
        editor.undo()
        let box = DrawQueue.sync { AnnotationNumberController.box(items[2], layout: AnnotationTextRenderer(items[2])) }
        let center = CGPoint(x: CGFloat(box.left + box.right) / (2 * editor.scale),
                             y: CGFloat(box.top + box.bottom) / (2 * editor.scale))
        let origin = items[2].raw.pt[1]
        drag(third, CGPoint(x: 58, y: 345), .shift)
        try requireAnnotation(items[2].raw.pt[0].y == (box.top + box.bottom) / 2 && items[2].raw.pt[1].x == origin.x,
                              "circle drag")
        let circle = items[2].raw.pt[0]
        drag(center, CGPoint(x: 310, y: 370), .shift)
        let moved = DrawQueue.sync { AnnotationNumberController.box(items[2], layout: AnnotationTextRenderer(items[2])) }
        try requireAnnotation(moved.left > box.left && (moved.top + moved.bottom) / 2 == circle.y &&
                              items[2].raw.pt[0].x == circle.x, "box drag")
        let mid = CGPoint(x: CGFloat(circle.x + moved.left) / (2 * editor.scale), y: CGFloat(circle.y) / editor.scale)
        drag(mid, CGPoint(x: mid.x + 10, y: mid.y))
        try requireAnnotation(items[2].raw.pt[0].x == circle.x + Int32(10 * editor.scale), "connector drag")
        click(first)
        try key(kVK_ANSI_Equal)
        try requireAnnotation(numbers == [2, 2, 3], "step up")
        try key(kVK_Delete)
        try requireAnnotation(numbers == [2, 3], "duplicate deletion")
        editor.undo()
        editor.undo()
        click(CGPoint(x: CGFloat(circle.x) / editor.scale + 10, y: CGFloat(circle.y) / editor.scale))
        try key(kVK_ANSI_Minus)
        try requireAnnotation(numbers == [1, 2, 2], "step down")
        try key(kVK_Delete)
        try property("NUM_STYLE_PLAIN")
        click(third)
        try requireAnnotation(numbers == [1, 2, 3] && !editor.isEditingText, "plain")
        try property("NUM_STYLE_OUTLINE")
        drag(CGPoint(x: 450, y: 120), CGPoint(x: 320, y: 120))
        try requireAnnotation(editor.isEditingText && editor.selected!.raw.pt[1].x < Int32(320 * editor.scale),
                              "left drag creates callout")
        editor.textEditor!.cancelOperation(nil)
        print("PASS \(Int(editor.scale))x plain/outline/card, blank 1 → 2 → 3, independent RGB, delete 2 → 3 becomes 2, OP_DEL_RENUM undo/redo text + pixels, Shift circle/box, step, duplicate, drag")
    }
}

@MainActor private func checkS2CDesktop(suite: String) async throws {
    let defaults = AppConfig.shared.defaults
    let saved = defaults.persistentDomain(forName: suite)
    defaults.removePersistentDomain(forName: suite)
    defer { defaults.setPersistentDomain(saved ?? [:], forName: suite) }
    let coordinator = CaptureCoordinator()
    let screens = NSScreen.screens
    let geometry = DisplayGeometry(screens: screens)
    coordinator.startCapture()
    let deadline = ContinuousClock.now + .seconds(8)
    while NSApp.windows.compactMap({ $0 as? OverlayPanel }).filter(\.isVisible).count < screens.count {
        if .now > deadline { throw AnnotationFailure(check: "desktop capture") }
        try await Task.sleep(for: .milliseconds(20))
    }
    let panels = NSApp.windows.compactMap { $0 as? OverlayPanel }.filter(\.isVisible)
    let overlay = panels[0].canvas.session!
    defer { overlay.teardown() }
    let desktop = try await SCShareableContent.excludingDesktopWindows(false, onScreenWindowsOnly: true)
    for panel in panels {
        let screen = panel.screen!
        let frame = geometry.toQuartz(screen.frame)
        let scale = screen.backingScaleFactor
        panel.makeKey()
        func send(_ type: NSEvent.EventType, _ p: CGPoint) {
            let location = CGPoint(x: p.x, y: frame.height - p.y)
            NSApp.sendEvent(NSEvent.mouseEvent(with: type, location: location, modifierFlags: [],
                                              timestamp: ProcessInfo.processInfo.systemUptime,
                                              windowNumber: panel.windowNumber, context: nil,
                                              eventNumber: 0, clickCount: 1, pressure: 1)!)
        }
        let area = CGRect(x: 50, y: 80, width: frame.width - 100, height: frame.height - 90)
        send(.leftMouseDown, area.origin)
        send(.leftMouseDragged, CGPoint(x: area.maxX, y: area.maxY))
        send(.leftMouseUp, CGPoint(x: area.maxX, y: area.maxY))
        let editor = overlay.editor as! AnnotationSession
        let driver = EditCheck(panel: panel, editor: editor, origin: area.origin, desktop: true)
        try driver.key(kVK_ANSI_9, .command)
        try driver.checkCallouts()
        while editor.history.canUndo { editor.undo() }
        let config = AnnotationConfig.shared
        config.fill = SHAPE_SOLID
        editor.selectTool(T_RECT)
        editor.setColor(0xffffff)
        driver.drag(CGPoint(x: 10, y: 10), CGPoint(x: 580, y: area.height - 8))
        try driver.key(kVK_ANSI_8, .command)
        editor.setColor(0xff0000)
        editor.setFont("PingFang SC")
        editor.setSize(24)
        let display = desktop.displays.first { $0.displayID == screen.displayID }!
        let filter = SCContentFilter(display: display, excludingWindows: [])
        func redBounds(_ rect: CGRect) async throws -> [CGRect] {
            CATransaction.flush()
            try await Task.sleep(for: .milliseconds(180))
            let capture = SCStreamConfiguration()
            capture.width = Int(frame.width * scale)
            capture.height = Int(frame.height * scale)
            capture.showsCursor = false
            let image = try await SCScreenshotManager.captureImage(contentFilter: filter, configuration: capture)
            let clip = MicaSurface.pixelRect(rect, scale: scale)
            let region = MicaSurface.copyToOwnedImg(image.cropping(to: DisplayPx(clip: clip).rect)!)!.img
            var bounds = [CGRect]()
            var row = CGRect.null
            for y in 0..<Int(region.raw.h) {
                var line = CGRect.null
                for x in 0..<Int(region.raw.w) {
                    let pixel = region.raw.px[y * Int(region.raw.w) + x]
                    if (pixel >> 16) & 255 > 220 && (pixel >> 8) & 255 < 128 {
                        line = line.union(CGRect(x: x, y: y, width: 1, height: 1))
                    }
                }
                if line.isNull && !row.isNull {
                    bounds.append(row)
                    row = .null
                }
                row = row.union(line)
            }
            if !row.isNull { bounds.append(row) }
            return bounds
        }
        for (tool, y) in [(T_TEXT, CGFloat(160)), (T_TEXT, area.height - 56), (T_NUMBER, CGFloat(420))] {
            if tool == T_NUMBER {
                editor.selectTool(T_NUMBER)
                editor.setNumberTextColor(nil)
            }
            let point = CGPoint(x: 110, y: y)
            driver.mouse(.leftMouseDown, point)
            driver.mouse(.leftMouseUp, point)
            guard let view = editor.textEditor, panel.firstResponder === view else {
                throw AnnotationFailure(check: "desktop responder")
            }
            try await Task.sleep(for: .milliseconds(300))
            print("LIVE \(screen.localizedName) \(Int(scale))x \(view.inputContext?.selectedKeyboardInputSource ?? "-") key=\(panel.isKeyWindow) level=\(panel.level.rawValue)")
            func type(_ key: Int) async throws {
                for down in [true, false] {
                    let event = CGEvent(keyboardEventSource: nil, virtualKey: CGKeyCode(key), keyDown: down)!
                    event.flags = []
                    event.postToPid(getpid())
                }
                try await Task.sleep(for: .milliseconds(80))
            }
            func pinyin() async throws {
                for key in [kVK_ANSI_N, kVK_ANSI_I, kVK_ANSI_H, kVK_ANSI_A, kVK_ANSI_O] {
                    try await type(key)
                }
                try await Task.sleep(for: .milliseconds(220))
            }
            let identifier = "com.apple.inputmethod.SCIM.ITABC"
            try requireAnnotation(view.inputContext?.selectedKeyboardInputSource == identifier, "select Simplified Pinyin")
            try await pinyin()
            let caret = geometry.toQuartz(view.firstRect(forCharacterRange: view.selectedRange(), actualRange: nil))
            print("marked=\(view.hasMarkedText()) text=\(view.string) caret=\(caret)")
            let windows = CGWindowListCopyWindowInfo([.optionOnScreenOnly, .excludeDesktopElements], kCGNullWindowID) as! [[String: Any]]
            let candidates = windows.compactMap { window -> CGRect? in
                guard window[kCGWindowOwnerPID as String] as? Int32 == getpid(),
                      let level = window[kCGWindowLayer as String] as? Int, level > panel.level.rawValue else { return nil }
                return CGRect(dictionaryRepresentation: window[kCGWindowBounds as String] as! CFDictionary)
            }
            let above = y > area.height / 2
            try requireAnnotation(candidates.contains { rect in
                let gap = above ? caret.minY - rect.maxY : rect.minY - caret.maxY
                return frame.contains(rect) && rect.minX <= caret.minX && rect.maxX >= caret.maxX && (0...12).contains(gap)
            }, "candidate \(candidates) vs \(caret)")
            print("IME candidates \(candidates) \(above ? "above" : "below")")
            try requireAnnotation(view.hasMarkedText() && !overlay.hasActiveEscapeHotKey, "live composition")
            try await type(kVK_Escape)
            try requireAnnotation(!view.hasMarkedText() && view.string.isEmpty && editor.isEditingText &&
                                  !overlay.hasActiveEscapeHotKey, "live composition escape \(view.string)")
            try await pinyin()
            let choice = tool == T_TEXT ? kVK_Space : kVK_ANSI_1
            try await type(choice)
            try requireAnnotation(view.string.contains("你好") && !view.hasMarkedText(), "real candidate \(view.string)")
            let suffix = above ? " Mica" : " Mica\n中文 Test"
            view.insertText(suffix, replacementRange: view.selectedRange())
            let rect = view.frame
            // Exclude the blinking insertion point at the end of the last line.
            let insertion = geometry.toQuartz(view.firstRect(forCharacterRange: view.selectedRange(), actualRange: nil))
            let region = CGRect(x: rect.minX, y: rect.minY,
                                width: floor(insertion.minX - frame.minX - rect.minX) - 2, height: rect.height)
            let live = try await redBounds(region)
            try await type(kVK_Escape)
            let baked = try await redBounds(region)
            print("Ink live \(live) committed \(baked)")
            try requireAnnotation(!live.isEmpty && live == baked, "screen ink bounds changed")
            try requireAnnotation(overlay.hasActiveEscapeHotKey && !editor.isEditingText, "live commit")
            print("PASS \(screen.localizedName) \(Int(scale))x y=\(y) candidate, marked Esc, \(tool == T_TEXT ? "space" : "1") → 你好, unmarked Esc, identical ink bounds")
        }
        overlay.rightClick()
    }
}

@MainActor func measureS1(_ mode: String, capture: () -> Void, preferences: () -> SettingsWindowController) async throws {
    enum Failure: Error { case mode, handshake, timeout, selection, teardown }
    func sample(_ phase: String) async throws {
        print("PHASE=\(phase) pid=\(getpid())")
        fflush(stdout)
        let ack = await Task.detached { readLine() }.value
        guard ack == "sampled" else { throw Failure.handshake }
    }

    func freeze() async throws -> OverlayPanel {
        capture()
        let deadline = ContinuousClock.now + .seconds(5)
        while .now < deadline {
            try await Task.sleep(for: .milliseconds(10))
            let panels = NSApp.windows.compactMap { $0 as? OverlayPanel }.filter(\.isVisible)
            if panels.count == NSScreen.screens.count,
               let panel = panels.first(where: { $0.canvas.sampledColor != nil }) { return panel }
        }
        throw Failure.timeout
    }

    func select(_ panel: OverlayPanel) throws {
        let start = CGPoint(x: panel.frame.width / 3, y: panel.frame.height / 2)
        let end = CGPoint(x: start.x + 240, y: start.y + 140)
        for type in [NSEvent.EventType.leftMouseDown, .leftMouseDragged, .leftMouseUp] {
            let event = NSEvent.mouseEvent(with: type, location: type == .leftMouseDown ? start : end,
                                          modifierFlags: [], timestamp: ProcessInfo.processInfo.systemUptime,
                                          windowNumber: panel.windowNumber, context: nil, eventNumber: 0,
                                          clickCount: 1, pressure: 1)!
            panel.sendEvent(event)
            if type == .leftMouseDragged && panel.canvas.sampledColor == nil { throw Failure.selection }
        }
    }

    if mode == "latency" {
        try await Task.sleep(for: .seconds(1))
        for _ in 1...10 {
            let panel = try await freeze()
            panel.canvas.session!.escape()
            try await Task.sleep(for: .milliseconds(250))
        }
        return
    }
    guard mode == "stress" else { throw Failure.mode }
    AppConfig.shared.defaults.set(false, forKey: "exit_ask")
    try await Task.sleep(for: .seconds(10))
    try await sample("BASELINE")
    let file = URL(filePath: "build/s1-metrics/selection-\(getpid()).png")
    for round in 1...20 {
        let panel = try await freeze()
        let session = panel.canvas.session!
        try select(panel)
        try await Task.sleep(for: .milliseconds(50))
        if round == 20 { try await sample("PEAK") }
        if round.isMultiple(of: 2) { session.escape() }
        if !round.isMultiple(of: 2) {
            session.onSave = { image, _ in
                try MicaSurface.writeImage(image, format: .png, to: file)
                return true
            }
            session.save()
            try FileManager.default.removeItem(at: file)
        }
        guard !session.hasActiveEscapeHotKey, !panel.isVisible else { throw Failure.teardown }
        let settings = preferences()
        try await Task.sleep(for: .milliseconds(100))
        settings.close()
        print("ROUND=\(round) screens=\(NSScreen.screens.count) result=\(round.isMultiple(of: 2) ? "cancel" : "png")")
    }
    let end = ContinuousClock.now
    try await Task.sleep(until: end + .seconds(5), clock: .continuous)
    try await sample("IDLE_5S")
    try await Task.sleep(until: end + .seconds(30), clock: .continuous)
    try await sample("IDLE_30S")
}

MainActor.assumeIsolated {
    let app = NSApplication.shared
    app.setActivationPolicy(.accessory)
    if let index = args.firstIndex(of: "--self-test") {
        guard index + 1 < args.count, ["s1a", "s1b", "s1c", "s2a", "s2b", "s2c"].contains(args[index + 1]), let suite = AppConfig.defaultsSuite else {
            FileHandle.standardError.write(Data("Usage: Mica --defaults-suite <name> --self-test s1a|s1b|s1c|s2a|s2b|s2c\n".utf8))
            exit(1)
        }
        do {
            let test = args[index + 1]
            if test == "s2a" || test == "s2b" || test == "s2c" {
                if args.contains("--desktop") {
                    Task {
                        do {
                            if test == "s2a" { try await checkAnnotationDesktop(suite: suite) }
                            if test == "s2b" { try await checkS2BDesktop(suite: suite) }
                            if test == "s2c" { try await checkS2CDesktop(suite: suite) }
                            print("\(test.uppercased())_DESKTOP_OK")
                            exit(0)
                        } catch {
                            print("\(test.uppercased()) desktop failed: \(error)")
                            exit(1)
                        }
                    }
                    app.run()
                }
                if test == "s2a" { try checkS2A(suite: suite) }
                if test == "s2b" { try checkS2B(suite: suite) }
                if test == "s2c" { try checkS2C(suite: suite) }
                print("\(test.uppercased())_SELF_TEST_OK")
                exit(0)
            }
            if args[index + 1] == "s1c" {
                try checkS1C(suite: suite)
                print("S1C_SELF_TEST_OK")
                exit(0)
            }
            if args[index + 1] == "s1b" {
                try checkS1B(suite: suite)
                print("S1B_SELF_TEST_OK")
                exit(0)
            }
            try checkS1A(suite: suite)
            print("S1A_SELF_TEST_OK")
            exit(0)
        } catch {
            FileHandle.standardError.write(Data("\(args[index + 1]) failed: \(error)\n".utf8))
            exit(1)
        }
    }
    let delegate = AppDelegate()
    app.delegate = delegate
    withExtendedLifetime(delegate) { app.run() }
}
