#if MICA_SELF_TEST
import AppKit
import Carbon
import IOSurface
import ScreenCaptureKit
import MicaCore

@MainActor private func checkS1A(suite: String) throws {
    struct Failure: Error { let check: String }
    func expect(_ ok: Bool, _ check: String) throws {
        if !ok { throw Failure(check: check) }
    }

    let config = AppConfig.shared
    let defaults = config.defaults
    let saved = defaults.persistentDomain(forName: suite)
    defer {
        for key in ["mac_onboarding_shown", "theme", "lang", "hotkey", "copy_hotkey", "quick_hotkey",
                    "delay_hotkey", "pick_hotkey", "ocr_hotkey", "ocr_copy_hotkey", "pin_hotkey",
                    "toggle_hotkey", "through_hotkey", "record_hotkey", "shelf_toggle_hotkey", "shelf_add_hotkey",
                    "translate_hotkey", "translate_clipboard_hotkey", "translate_capture_hotkey", "pin_restore_hotkey",
                    "hotkeys_warned"] {
            defaults.set(saved?[key], forKey: key)
        }
    }
    try expect(config.lang == "auto" && config.theme == "auto" && !config.onboardingShown, "first launch")
    try expect(config.hotkeysWarned.isEmpty && !config.blockFullscreen, "hotkey defaults")
    try expect(HotkeyAction.allCases.map { config[$0] } ==
               ["Ctrl+Alt+A", "none", "none", "none", "none", "none", "none", "Ctrl+Alt+P", "none", "none", "none", "none", "none", "none", "none", "none", "none"],
               "seventeen bindings")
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
    var titles = Set<String>()
    for language in L10n.languages {
        config.lang = language
        window.layoutIfNeeded()
        let visible = stack.arrangedSubviews.filter { !$0.isHidden }
        let rows = visible.compactMap { $0 as? PermissionGuideWindowController.Row }
        try expect(rows.map { $0.heading.stringValue } == GuidePermission.allCases.map { $0.title }, "live refresh \(language)")
        try expect(rows.contains { $0.action.title == L10n.tr("MAC_PERM_OPEN_SETTINGS") && !$0.action.isHidden },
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
    config[.pin] = "Ctrl+Alt+Shift+7"
    let manager = GlobalHotkeyManager()
    var warnings = [[String]]()
    manager.onConflict = { warnings.append($0) }
    manager.registerHotkeys()
    try expect(manager.status[.capture] == .registered && manager.status[.pin] == .registered &&
               manager.status[.quickCapture] == .unset, "register")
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
            ("z", .command, #selector(EditActions.undo(_:))),
            ("z", [.command, .shift], #selector(EditActions.redo(_:))),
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
        let expectedTitles = ["SC_SAVE", "TIP_MORE", "SC_CANCEL", "SC_COPY"].map(L10n.tr)
        let bar = editor.toolbar
        try expect(bar.main.buttons.suffix(4).map { $0.accessibilityLabel() } == expectedTitles &&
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
    try expect(remounted.toolbar.main.buttons.suffix(4).map { $0.accessibilityLabel() } ==
               ["SC_SAVE", "TIP_MORE", "SC_CANCEL", "SC_COPY"].map(L10n.tr), "parked toolbar language refresh")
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

struct AnnotationFailure: Error {
    let check: String
}

func requireAnnotation(_ ok: Bool, _ check: String) throws {
    if !ok { throw AnnotationFailure(check: check) }
}

@MainActor func press(_ button: NSButton) throws {
    try requireAnnotation(button.isEnabled && button.sendAction(button.action!, to: button.target),
                          "button \(button.toolTip ?? button.title)")
}

@MainActor private func checkS2A(suite: String) throws {
    let defaults = AppConfig.shared.defaults
    let saved = defaults.persistentDomain(forName: suite)
    defaults.set(false, forKey: "toolbar_fold")
    defer { defaults.setPersistentDomain(saved ?? [:], forName: suite) }
    let p3 = CGColorSpace(name: CGColorSpace.displayP3)!
    weak var released: OwnedAnno?
    do {
        let stroke = OwnedAnno()
        released = stroke
        var growth = 0
        for x in 0..<4097 {
            let old = stroke.raw.cap
            try requireAnnotation(stroke.appendPoint(POINT(x: Int32(x), y: 5)), "append point")
            if old != stroke.raw.cap { growth += 1 }
        }
        guard let copy = stroke.clone() else { throw AnnotationFailure(check: "stroke clone") }
        try requireAnnotation(stroke.setPoints([POINT(x: 7, y: 11)]), "replace points")
        try requireAnnotation(growth >= 8 && copy.raw.pt != stroke.raw.pt && copy.raw.npt == 4097 &&
                              (0..<4097).allSatisfy { copy.raw.pt[$0].x == $0 }, "point storage")
        print("PASS OwnedAnno mem_grow \(growth) capacities, deep clone 4097 points")
    }
    try requireAnnotation(released == nil, "OwnedAnno release")
    print("PASS OwnedAnno released")
    try checkAnnotationAllocation()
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
            precondition(annotation.setPoints(points ?? [point(12, 14), point(163, 99)]))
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
                        MicaSurface.copy(target.clip, from: source, to: target)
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
        try requireAnnotation(buttons.map(\.tag) == [1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, -1, -2,
                                                      -8, -9, -15, -11, -12, -13, -10, -6, -7, -3, -4, -5] &&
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
        let preview = try checkPreviewPixels(surface, width: w, height: h,
                                             saved: MicaSurface.copyToOwnedImg(decoded)!.img, copied: final)
        try requireAnnotation(IOSurfaceGetBytesPerRow(surface) > w * 4 &&
                              profile == (p3.copyICCData()! as Data) && decoded.colorSpace == p3, "P3 preview/PNG")
        let driver = EditCheck(panel: panel, editor: editor, origin: area.origin, desktop: false)
        for tool in [T_PEN, T_MARKER] {
            editor.selectTool(tool)
            let end = CGPoint(x: 145, y: 115)
            driver.mouse(.leftMouseDown, CGPoint(x: 10, y: 102))
            driver.mouse(.leftMouseDragged, end)
            editor.tick()
            try checkBrushWrite(editor, at: end, base: final)
            driver.mouse(.leftMouseUp, end)
            try requireAnnotation(editor.history.annotations.last?.raw.tool == tool && !editor.isDrawing, "brush commit")
            editor.undo()
        }
        print("PASS \(scale)x two brush writes and commits, preview lock and \(preview.compared) pixels verified")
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
    defaults.set(false, forKey: "toolbar_fold")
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
            guard let button = toolbar.properties?.buttons.first(where: { $0.toolTip == L10n.tr(key).replacingOccurrences(of: "Alt", with: "⌥") })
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
        send(.leftMouseUp, 240, 160)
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
        try property("MARKER_MODE_SMART")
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

@MainActor struct EditCheck {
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
        guard let button = editor.toolbar.properties?.buttons.first(where: { $0.toolTip == L10n.tr(key).replacingOccurrences(of: "Alt", with: "⌥") })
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
        try pressToolbar(toolbar, .magnifier)
        drag(CGPoint(x: 102, y: 36), CGPoint(x: 172, y: 114), .option)
        try checkpoint("lens")
        try pressToolbar(toolbar, .magnifier)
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
            precondition(a.setPoints([point(start, start), point(end, end)]))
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

    for clipped in [false, true] {
        defaults.set(clipped, forKey: "anno_clip_selection")
        let edit = session()
        defer { edit.teardown() }
        try EditCheck(panel: panel, editor: edit, origin: .zero, desktop: false).checkHandleClip(clipped: clipped)
    }
    print("PASS clip on/off, mask, hidden handle and outside start rejected, visible resize, shrink/expand pixels")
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
    defaults.set(false, forKey: "toolbar_fold")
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
            try requireAnnotation(edit.toolbar.tool == ToolbarItem.tools[i].tag &&
                                  buttons[i].toolTip!.hasSuffix("⌘\(i + 1)") &&
                                  buttons.first { $0.tag == -1 }!.toolTip!.hasSuffix("⌘Z") &&
                                  buttons.first { $0.tag == -2 }!.toolTip!.hasSuffix("⇧⌘Z"),
                                  "tool \(i + 1) shortcut and hints")
            try driver.key(keys[(i + 1) % 9], .control)
            try requireAnnotation(edit.toolbar.tool == ToolbarItem.tools[(i + 1) % 9].tag, "control tool")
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
    try requireAnnotation(text.setText(sample), "text sample")
    text.fontName = "PingFang SC"
    try requireAnnotation(text.appendPoint(POINT(x: 32, y: 32)), "text origin")
    guard let clone = text.clone() else { throw AnnotationFailure(check: "text clone") }
    try requireAnnotation(text.setText("红色 Red"), "replace text")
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
        overlay.makeEditor = { AnnotationSession(baseImg: $0, colorSpace: $1, scale: $2, annotations: [], isPictureMode: false, toolbarSnapshot: $3) }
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
        try driver.checkTextSamplingAndLines(overlay)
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
        let ack = await withCheckedContinuation { continuation in
            DispatchQueue.global().async { continuation.resume(returning: readLine()) }
        }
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
        try await Task.sleep(for: .seconds(2))
        for _ in 1...10 {
            let panel = try await freeze()
            panel.canvas.session!.escape()
            try await Task.sleep(for: .milliseconds(300))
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

func fnv1a64(_ image: OwnedImg) -> UInt64 {
    let byteCount = Int(image.raw.w) * Int(image.raw.h) * 4
    return withExtendedLifetime(image) {
        let bytes = UnsafeRawBufferPointer(start: image.raw.px, count: byteCount)
        var hash: UInt64 = 0xcbf29ce484222325
        for byte in bytes {
            hash ^= UInt64(byte)
            hash &*= 0x00000100000001b3
        }
        return hash
    }
}

@MainActor private func verifyCReferenceParity() throws -> (cases: Int, hash1x: UInt64, hash2x: UInt64) {
    let p3 = CGColorSpace(name: CGColorSpace.displayP3)!
    var hashes = [UInt64]()
    var itemCount = 0

    for scale in [1, 2] {
        let s = Int32(scale)
        let w = 420 * scale, h = 280 * scale
        let base = OwnedImg(width: w, height: h)!
        for i in 0..<(w * h) {
            let u = UInt32(i)
            base.raw.px[i] = 0xff000000 | ((u &* 0x9e3779b1 ^ (u >> 5)) & 0xffffff)
        }
        func pt(_ x: Int, _ y: Int) -> POINT { POINT(x: Int32(x) * s, y: Int32(y) * s) }
        func make(_ tool: Int32, color: UInt32 = 0xef4444, size: Int = 4, mode: Int32 = 0,
                  radius: Int = 0, points: [POINT]) -> OwnedAnno {
            let a = OwnedAnno()
            a.raw.tool = tool
            a.raw.color = color
            a.raw.size = tool == T_LENS ? Int32(size) : Int32(size) * s
            a.raw.fill = mode
            a.raw.radius = Int32(radius) * s
            precondition(a.setPoints(points))
            return a
        }

        var scene = [OwnedAnno]()
        // Rectangles (outline/solid/gradient + rounded) & Ellipses (outline/solid/gradient)
        for fill in 0...SHAPE_GRADIENT {
            let x0 = 10 + Int(fill) * 48
            scene.append(make(T_RECT, color: 0xef4444, size: 3, mode: fill,
                              points: [pt(x0, 10), pt(x0 + 40, 38)]))
            scene.append(make(T_RECT, color: 0x2563eb, size: 3, mode: fill, radius: 7,
                              points: [pt(x0, 44), pt(x0 + 40, 72)]))
            scene.append(make(T_ELLIPSE, color: 0x16a34a, size: 3, mode: fill,
                              points: [pt(x0, 78), pt(x0 + 40, 106)]))
        }
        // Lines (solid + gradient)
        scene.append(make(T_LINE, color: 0xf59e0b, size: 4, mode: 0, points: [pt(165, 14), pt(245, 42)]))
        scene.append(make(T_LINE, color: 0x7c3aed, size: 4, mode: STROKE_GRADIENT, points: [pt(165, 50), pt(245, 78)]))
        // All 8 arrowheads + curved cubic Bezier arrow (4 control points)
        for head in ARROW_HEAD_TRIANGLE...ARROW_HEAD_DOT {
            let y = 114 + Int(head) * 18
            let flags = (head % 4)
            scene.append(make(T_ARROW, color: 0x06b6d4, size: 4,
                              mode: (head << STROKE_HEAD_SHIFT) | Int32(flags),
                              points: [pt(14, y), pt(124, y + 8)]))
        }
        let bezier = make(T_ARROW, color: 0xec4899, size: 5,
                          mode: (ARROW_HEAD_BARBED << STROKE_HEAD_SHIFT) | STROKE_DASHED | STROKE_GRADIENT,
                          points: [pt(140, 120), pt(175, 86), pt(225, 174), pt(265, 132)])
        scene.append(bezier)
        // Pen polyline
        scene.append(make(T_PEN, color: 0x0f172a, size: 5,
                          points: [pt(150, 185), pt(182, 198), pt(208, 176), pt(244, 204), pt(272, 188)]))
        // Marker 3 modes (freehand, straight line, area rounded)
        scene.append(make(T_MARKER, color: 0xffff00, size: 14, mode: MARKER_SMART,
                          points: [pt(262, 18), pt(302, 26), pt(346, 20), pt(396, 30)]))
        scene.append(make(T_MARKER, color: 0x55ff7f, size: 14, mode: MARKER_LINE,
                          points: [pt(262, 52), pt(398, 58)]))
        scene.append(make(T_MARKER, color: 0xffaa00, size: 14, mode: MARKER_AREA, radius: 4,
                          points: [pt(262, 74), pt(398, 106)]))
        // Mosaic 3 modes (pixelate, Gaussian blur, brush)
        scene.append(make(T_MOSAIC, size: 9, mode: 0, points: [pt(282, 118), pt(334, 158)]))
        scene.append(make(T_MOSAIC, size: 11, mode: MOSAIC_BLUR, points: [pt(342, 118), pt(406, 158)]))
        scene.append(make(T_MOSAIC, size: 12, mode: MOSAIC_BRUSH,
                          points: [pt(286, 172), pt(328, 182), pt(374, 170), pt(404, 186)]))
        // Spotlight (two holes + highlight + post-spot bright mark) & Magnifier lens
        scene.append(make(T_SPOT, points: [pt(18, 224), pt(76, 266)]))
        scene.append(make(T_HIGHLIGHT, color: 0x55ffff, size: 4, radius: 4, points: [pt(90, 224), pt(146, 266)]))
        scene.append(make(T_SPOT, points: [pt(160, 220), pt(236, 268)]))
        scene.append(make(T_LENS, color: 0xffffff, size: 3, points: [pt(254, 206), pt(334, 268)]))
        scene.append(make(T_RECT, color: 0xef4444, size: 3, mode: SHAPE_SOLID,
                          points: [pt(350, 218), pt(404, 266)]))
        itemCount = scene.count

        // Buffer A: Swift AnnotationSession export (beautify off)
        AnnotationConfig.shared.beautifyEnabled = false
        guard let session = AnnotationSession(baseImg: base.copy()!, colorSpace: p3, scale: CGFloat(scale),
                                              annotations: scene, isPictureMode: false),
              let cgA = session.exportImage(),
              let outA = MicaSurface.copyToOwnedImg(cgA)?.img else {
            throw AnnotationFailure(check: "parity session \(scale)x")
        }
        session.teardown()

        // Buffer B: Direct C11 MicaCore reference call sequence (matching Windows ov_base.S)
        let refB = base.copy()!
        DrawQueue.sync {
            refB.withSurf { dst in
                let topSpot = scene.lastIndex { $0.raw.tool == T_SPOT }
                for (idx, item) in scene.enumerated() {
                    var a = item.raw
                    if a.tool == T_SPOT {
                        if idx == topSpot {
                            let holes = scene.filter { $0.raw.tool == T_SPOT }
                                .map { rect_corners($0.raw.pt[0], $0.raw.pt[Int($0.raw.npt) - 1]) }
                            d_spot(&dst, holes, Int32(holes.count))
                            for y in dst.clip.top..<dst.clip.bottom {
                                let row = surf_at(&dst, dst.clip.left, y)!
                                for x in 0..<Int(dst.clip.right - dst.clip.left) { row[x] |= 0xff000000 }
                            }
                        }
                        continue
                    }
                    let p0 = a.pt[0], p1 = a.pt[Int(a.npt) - 1]
                    let r = rect_corners(p0, p1)
                    let fw = Float(a.size)
                    switch a.tool {
                    case T_RECT where a.radius > 0, T_HIGHLIGHT:
                        ov_style_region(&a, &dst)
                    case T_RECT where a.fill == SHAPE_GRADIENT, T_ELLIPSE where a.fill == SHAPE_GRADIENT:
                        ov_style_gradient(&a, &dst)
                    case T_RECT where a.fill == SHAPE_SOLID:
                        d_fill(&dst, r, a.color)
                    case T_RECT:
                        d_frame(&dst, r, a.size, a.color)
                    case T_ELLIPSE where a.fill == SHAPE_SOLID:
                        ov_style_ellipse(&a, &dst)
                    case T_ELLIPSE:
                        d_ellipse(&dst, Float(r.left + r.right) * 0.5, Float(r.top + r.bottom) * 0.5,
                                  Float(r.right - r.left) * 0.5 - fw * 0.5,
                                  Float(r.bottom - r.top) * 0.5 - fw * 0.5, fw, a.color, 255)
                    case T_LINE where a.stroke & STROKE_GRADIENT == 0:
                        d_line(&dst, Float(p0.x) + 0.5, Float(p0.y) + 0.5,
                               Float(p1.x) + 0.5, Float(p1.y) + 0.5, fw, a.color, 255)
                    case T_LINE, T_ARROW:
                        ov_stroke_draw(&a, &dst)
                    case T_MARKER where a.fill == MARKER_AREA:
                        ov_marker_render(&a, &dst)
                    case T_PEN, T_MARKER:
                        let isMarker = a.tool == T_MARKER
                        var xy = [Float](repeating: 0, count: Int(a.npt) * 2)
                        for k in 0..<Int(a.npt) {
                            xy[k * 2] = Float(a.pt[k].x) + 0.5
                            xy[k * 2 + 1] = Float(a.pt[k].y) + 0.5
                        }
                        d_polyline(&dst, xy, a.npt, fw, a.color, isMarker ? 230 : 255, isMarker)
                    case T_MOSAIC where a.fill == MOSAIC_BLUR:
                        d_gaussian_blur(&dst, &dst, r, a.size)
                    case T_MOSAIC where a.fill == MOSAIC_BRUSH:
                        d_mosaic_brush(&dst, &dst, a.pt, a.npt, a.size)
                    case T_MOSAIC:
                        d_mosaic(&dst, &dst, r, a.size)
                    case T_LENS:
                        d_lens(&dst, &dst, r, a.size)
                        d_frame(&dst, r, max(1, Int32(lroundf(1.5 * Float(scale)))), a.color)
                    default:
                        break
                    }
                }
            }
        }
        let hashA = fnv1a64(outA)
        let hashB = fnv1a64(refB)
        let equalBytes = withExtendedLifetime((outA, refB)) {
            memcmp(outA.raw.px, refB.raw.px, w * h * 4) == 0
        }
        try requireAnnotation(equalBytes && hashA == hashB,
                              "FNV-1a mismatch \(scale)x: Swift=\(String(format: "%016llx", hashA)) C=\(String(format: "%016llx", hashB))")
        hashes.append(hashA)
    }
    return (itemCount, hashes[0], hashes[1])
}

@MainActor private func checkS2D(suite: String) throws {
    let defaults = AppConfig.shared.defaults
    let saved = defaults.persistentDomain(forName: suite)
    defaults.removePersistentDomain(forName: suite)
    defer {
        defaults.setPersistentDomain(saved ?? [:], forName: suite)
        AppConfig.shared.lang = "auto"
        AppConfig.shared.theme = "auto"
    }

    let config = AnnotationConfig.shared
    let p3 = CGColorSpace(name: CGColorSpace.displayP3)!

    // 1. 10 presets × 7 frames × 3 paddings beautify_apply, beautify_render_preview, beautify_render_swatch
    try requireAnnotation(!config.beautifyEnabled &&
                          config.beautifyPreset == Int32(BEAUTIFY_BG_OCEAN) &&
                          config.beautifyPadding == Int32(BEAUTIFY_PAD_COMPACT) &&
                          config.beautifyFrame == Int32(BEAUTIFY_FRAME_NONE) &&
                          config.beautifyShadow && config.beautifyRound, "beautify defaults")
    for (idx, name) in AnnotationConfig.beautifyPresetNames.enumerated() {
        defaults.set(name, forKey: "beautify_preset")
        try requireAnnotation(config.beautifyPreset == Int32(idx), "parse preset \(name)")
    }
    for (idx, name) in AnnotationConfig.beautifyFrameNames.enumerated() {
        defaults.set(name, forKey: "beautify_frame")
        try requireAnnotation(config.beautifyFrame == Int32(idx), "parse frame \(name)")
    }
    defaults.set("mbp-black", forKey: "beautify_frame")
    try requireAnnotation(config.beautifyFrame == Int32(BEAUTIFY_FRAME_MBP_BLACK), "mbp-black alias")
    defaults.set("mbp-silver", forKey: "beautify_frame")
    try requireAnnotation(config.beautifyFrame == Int32(BEAUTIFY_FRAME_MBP_SILVER), "mbp-silver alias")
    for (idx, name) in AnnotationConfig.beautifyPaddingNames.enumerated() {
        defaults.set(name, forKey: "beautify_padding")
        try requireAnnotation(config.beautifyPadding == Int32(idx), "parse padding \(name)")
    }
    let parsed = DrawQueue.sync { config.beautifyPrefs }
    try requireAnnotation(parsed.frame == BEAUTIFY_FRAME_MBP_SILVER && parsed.padding == BEAUTIFY_PAD_WIDE &&
                          parsed.preset == BEAUTIFY_BG_MIST, "reentrant beautify parsers")
    print("PASS preset, frame and padding parsers on DrawQueue including reentry")
    config.resetBeautifyDefaults()

    let sampleSrc = OwnedImg(width: 112, height: 76)!
    for y in 0..<76 {
        for x in 0..<112 {
            sampleSrc.raw.px[y * 112 + x] = 0xff000000 | UInt32((x * 2 + 20) << 16 | (y * 2 + 40) << 8 | 210)
        }
    }
    var matrixCombos = 0
    for preset in 0..<Int32(BEAUTIFY_BG_COUNT) {
        let lightSwatch = MicaSurface.renderBeautifySwatch(width: 88, height: 44, preset: preset, dark: false)
        let darkSwatch = MicaSurface.renderBeautifySwatch(width: 88, height: 44, preset: preset, dark: true)
        try requireAnnotation(lightSwatch != nil && darkSwatch != nil &&
                              lightSwatch!.width == 88 && lightSwatch!.height == 44, "swatch \(preset)")
        if preset == Int32(BEAUTIFY_BG_TRANSPARENT) {
            let lData = lightSwatch!.dataProvider!.data! as Data
            let dData = darkSwatch!.dataProvider!.data! as Data
            try requireAnnotation(lData != dData, "transparent checkerboard light vs dark")
        }
        for frame in 0..<Int32(BEAUTIFY_FRAME_COUNT) {
            for pad in 0..<Int32(BEAUTIFY_PAD_COUNT) {
                let prefs = BeautifyPrefs(enabled: true, preset: preset, padding: pad, frame: frame,
                                          shadow: true, round: true)
                guard let out = MicaSurface.applyBeautify(to: sampleSrc, prefs: prefs, colorSpace: p3),
                      let pvLight = MicaSurface.renderBeautifyPreview(width: 220, height: 110, prefs: prefs, dark: false),
                      let pvDark = MicaSurface.renderBeautifyPreview(width: 220, height: 110, prefs: prefs, dark: true)
                else {
                    throw AnnotationFailure(check: "beautify matrix \(preset)/\(frame)/\(pad)")
                }
                let expectAlpha: CGImageAlphaInfo = preset == Int32(BEAUTIFY_BG_TRANSPARENT) ? .first : .noneSkipFirst
                try requireAnnotation(out.width > 112 && out.height > 76 && out.colorSpace == p3 &&
                                      out.alphaInfo == expectAlpha &&
                                      (pvLight.dataProvider!.data! as Data) != (pvDark.dataProvider!.data! as Data),
                                      "beautify output \(preset)/\(frame)/\(pad)")
                matrixCombos += 1
            }
        }
    }
    print("PASS 10 presets × 7 frames × 3 paddings (\(matrixCombos) combos) beautify_apply, preview (light/dark) and swatch")

    // 2. BEAUTIFY_BG_TRANSPARENT straight-alpha PNG / pasteboard (corners alpha==0, zero white halo) & white-flattened JPEG (#FFFFFF corners)
    let tempDir = FileManager.default.temporaryDirectory.appendingPathComponent("mica-s2d-\(UUID().uuidString)")
    try FileManager.default.createDirectory(at: tempDir, withIntermediateDirectories: true)
    defer { try? FileManager.default.removeItem(at: tempDir) }
    let board = NSPasteboard.withUniqueName()
    defer { board.releaseGlobally() }

    var shadowSamples = 0
    var haloMismatches = 0
    var jpegCorners = Set<UInt32>()
    for frame in [Int32(BEAUTIFY_FRAME_NONE), Int32(BEAUTIFY_FRAME_GLASS)] {
        let prefs = BeautifyPrefs(enabled: true, preset: Int32(BEAUTIFY_BG_TRANSPARENT),
                                  padding: Int32(BEAUTIFY_PAD_STANDARD), frame: frame, shadow: true, round: true)
        var cOut = Img()
        var cAlpha = false
        let cOK = DrawQueue.sync {
            var p = prefs
            return withExtendedLifetime(sampleSrc) {
                beautify_apply(sampleSrc.raw.px, sampleSrc.raw.w, sampleSrc.raw.w, sampleSrc.raw.h, &p, &cOut, &cAlpha)
            }
        }
        try requireAnnotation(cOK && cAlpha && cOut.px != nil, "C transparent beautify")
        defer { img_destroy(&cOut) }
        let ow = Int(cOut.w), oh = Int(cOut.h)

        guard let cg = MicaSurface.applyBeautify(to: sampleSrc, prefs: prefs, colorSpace: p3) else {
            throw AnnotationFailure(check: "applyBeautify transparent")
        }
        try requireAnnotation(cg.alphaInfo == .first && cg.byteOrderInfo == .order32Little &&
                              cg.width == ow && cg.height == oh, "straight alpha CGImage")

        let pngURL = tempDir.appendingPathComponent("transparent-\(frame).png")
        let jpgURL = tempDir.appendingPathComponent("transparent-\(frame).jpg")
        try MicaSurface.writeImage(cg, format: .png, to: pngURL)
        try MicaSurface.writeImage(cg, format: .jpeg(quality: 0.92), to: jpgURL)
        try MicaSurface.copyToPasteboard(cg, pointSize: CGSize(width: ow / 2, height: oh / 2), to: board)

        for pngSource in [try Data(contentsOf: pngURL), board.data(forType: .png)!] {
            let src = CGImageSourceCreateWithData(pngSource as CFData, nil)!
            let dec = CGImageSourceCreateImageAtIndex(src, 0, [kCGImageSourceShouldCache: false] as CFDictionary)!
            try requireAnnotation(dec.width == ow && dec.height == oh && dec.alphaInfo == .last &&
                                  dec.bitsPerPixel == 32, "decoded PNG straight RGBA")
            let pixels = dec.dataProvider!.data! as Data
            let bpr = dec.bytesPerRow
            func rgba(_ x: Int, _ y: Int) -> (UInt8, UInt8, UInt8, UInt8) {
                let o = y * bpr + x * 4
                return (pixels[o], pixels[o + 1], pixels[o + 2], pixels[o + 3])
            }
            for (cx, cy) in [(0, 0), (ow - 1, 0), (0, oh - 1), (ow - 1, oh - 1)] {
                try requireAnnotation(rgba(cx, cy).3 == 0, "PNG corner (\(cx),\(cy)) alpha != 0")
            }
            var semiCount = 0
            for y in 0..<oh {
                for x in 0..<ow {
                    let expected = cOut.px[y * ow + x]
                    let ea = UInt8((expected >> 24) & 255)
                    let er = UInt8((expected >> 16) & 255)
                    let eg = UInt8((expected >> 8) & 255)
                    let eb = UInt8(expected & 255)
                    let (ar, ag, ab, aa) = rgba(x, y)
                    if aa > 0 && aa < 255 {
                        semiCount += 1
                        if (ar, ag, ab, aa) != (er, eg, eb, ea) { haloMismatches += 1 }
                    } else {
                        try requireAnnotation(aa == ea && (aa == 0 || (ar == er && ag == eg && ab == eb)),
                                              "pixel mismatch at (\(x),\(y))")
                    }
                }
            }
            shadowSamples += semiCount
            try requireAnnotation(semiCount > 200, "expected semi-transparent shadow/bezel pixels")
        }

        let tiffData = board.data(forType: .tiff)!
        let tiffDec = CGImageSourceCreateImageAtIndex(CGImageSourceCreateWithData(tiffData as CFData, nil)!, 0, nil)!
        let tiffPixels = MicaSurface.copyToOwnedImg(tiffDec)!.img
        try requireAnnotation(tiffDec.width == ow && tiffDec.height == oh &&
                              tiffPixels.raw.px[0] >> 24 == 0, "TIFF corner transparent")

        guard let flat = MicaSurface.flattenStraightAlphaToWhite(cg) else {
            throw AnnotationFailure(check: "flattenStraightAlphaToWhite")
        }
        try requireAnnotation(flat.alphaInfo == .noneSkipFirst, "flattened alphaInfo")
        let flatImg = MicaSurface.copyToOwnedImg(flat)!.img
        for (cx, cy) in [(0, 0), (ow - 1, 0), (0, oh - 1), (ow - 1, oh - 1)] {
            try requireAnnotation(flatImg.raw.px[cy * ow + cx] & 0xffffff == 0xffffff, "flattened corner white")
        }

        let jpgDec = CGImageSourceCreateImageAtIndex(CGImageSourceCreateWithURL(jpgURL as CFURL, nil)!, 0, nil)!
        let jpgImg = MicaSurface.copyToOwnedImg(jpgDec)!.img
        for (cx, cy) in [(0, 0), (ow - 1, 0), (0, oh - 1), (ow - 1, oh - 1)] {
            let rgb = jpgImg.raw.px[cy * ow + cx] & 0xffffff
            jpegCorners.insert(rgb)
            try requireAnnotation(rgb == 0xffffff, "JPEG corner (\(cx),\(cy)) expected #FFFFFF got \(String(format: "%06X", rgb))")
        }
    }
    try requireAnnotation(haloMismatches == 0, "transparent pixels with mismatched channels: \(haloMismatches)")
    print("PASS BEAUTIFY_BG_TRANSPARENT straight-alpha PNG (4 corners alpha==0), TIFF transparency and white-flattened JPEG")
    print(String(format: "VERIFY_ALPHA samples=%d transparent_alpha_halo=%d jpeg_corners=%06X",
                 shadowSamples, haloMismatches, jpegCorners.first!))

    // 3. Standalone isPictureMode == true contract (pure memory, zero ScreenCapturer / OverlayPanel / OverlaySessionController)
    DrawQueue.sync { DrawQueue.releaseScratch() }
    let existingOverlaysBefore = NSApp.windows.compactMap { $0 as? OverlayPanel }.count
    config.beautifyEnabled = true
    config.beautifyPreset = Int32(BEAUTIFY_BG_OCEAN)
    config.beautifyFrame = Int32(BEAUTIFY_FRAME_MACOS)

    let picW = 217, picH = 149
    let picBase = OwnedImg(width: picW, height: picH)!
    for i in 0..<(picW * picH) {
        picBase.raw.px[i] = 0xff000000 | UInt32(((i * 37) & 0xff) << 16 | ((i * 17) & 0xff) << 8 | ((i * 53) & 0xff))
    }
    let presetRect = OwnedAnno()
    presetRect.raw.tool = T_RECT
    presetRect.raw.color = 0xef4444
    presetRect.raw.size = 4
    presetRect.raw.fill = SHAPE_SOLID
    try requireAnnotation(presetRect.setPoints([POINT(x: 18, y: 20), POINT(x: 86, y: 74)]), "presetRect points")

    let presetArrow = OwnedAnno()
    presetArrow.raw.tool = T_ARROW
    presetArrow.raw.color = 0x2563eb
    presetArrow.raw.size = 5
    presetArrow.raw.stroke = (ARROW_HEAD_TAPERED << STROKE_HEAD_SHIFT) | STROKE_GRADIENT
    try requireAnnotation(presetArrow.setPoints([POINT(x: 96, y: 34), POINT(x: 132, y: 12),
                                                 POINT(x: 166, y: 92), POINT(x: 198, y: 68)]), "presetArrow points")

    guard let picSession = AnnotationSession(baseImg: picBase.copy()!, colorSpace: p3, scale: 2,
                                             annotations: [presetRect, presetArrow],
                                             isPictureMode: true) else {
        throw AnnotationFailure(check: "init isPictureMode")
    }
    let existingOverlaysDuring = NSApp.windows.compactMap { $0 as? OverlayPanel }.count
    try requireAnnotation(existingOverlaysBefore == 0 && existingOverlaysDuring == 0, "zero OverlayPanel created")
    try requireAnnotation(!picSession.isBeautifyEnabled &&
                          picSession.toolbar.beautifyButton == nil &&
                          !picSession.toolbar.main.buttons.contains {
                              $0.tag == ToolbarItem.beautify.tag || $0.tag == ToolbarItem.long.tag
                          }, "picture mode hides beautify and long capture")
    let confirmBtn = picSession.toolbar.main.buttons.first { $0.tag == -5 }!
    try requireAnnotation(confirmBtn.toolTip == L10n.tr("PIN_EDIT_DONE") &&
                          confirmBtn.accessibilityLabel() == L10n.tr("PIN_EDIT_DONE"),
                          "picture mode PIN_EDIT_DONE label")
    picSession.toggleBeautify()
    let shiftCmdB = NSEvent.keyEvent(with: .keyDown, location: .zero, modifierFlags: [.command, .shift],
                                     timestamp: 0, windowNumber: 0, context: nil, characters: "B",
                                     charactersIgnoringModifiers: "b", isARepeat: false, keyCode: UInt16(kVK_ANSI_B))!
    _ = picSession.keyDown(shiftCmdB)
    try requireAnnotation(!picSession.isBeautifyEnabled, "picture mode ignores beautify toggle")

    let picExpected2 = picBase.copy()!
    DrawQueue.sync {
        picExpected2.withSurf { picSession.renderer.replay([presetRect, presetArrow], on: $0) }
    }
    let picExport2 = picSession.exportImage()!
    let picActual2 = MicaSurface.copyToOwnedImg(picExport2)!.img
    try requireAnnotation(picExport2.width == picW && picExport2.height == picH &&
                          fnv1a64(picActual2) == fnv1a64(picExpected2),
                          "picture mode export 1:1 dimensions and preset pixels")

    picSession.selectTool(T_ELLIPSE)
    try requireAnnotation(picSession.toolbar.properties?.buttons.contains { $0.toolTip == L10n.tr("COLOR_SAMPLE") } == false,
                          "picture mode hides screen eyedropper")
    config.fill = 0
    config[color: T_ELLIPSE] = 0x16a34a
    config[size: T_ELLIPSE] = 3
    for (idx, pt) in [CGPoint(x: 20, y: 42), CGPoint(x: 55, y: 58), CGPoint(x: 88, y: 70)].enumerated() {
        let type: NSEvent.EventType = idx == 0 ? .leftMouseDown : (idx == 2 ? .leftMouseUp : .leftMouseDragged)
        let ev = NSEvent.mouseEvent(with: type, location: pt, modifierFlags: [], timestamp: 0, windowNumber: 0,
                                    context: nil, eventNumber: idx, clickCount: 1, pressure: 1)!
        picSession.handle(ev, at: pt)
    }
    let picExport3 = picSession.exportImage()!
    let picActual3 = MicaSurface.copyToOwnedImg(picExport3)!.img
    let picExpected3 = picBase.copy()!
    DrawQueue.sync {
        picExpected3.withSurf { picSession.renderer.replay(picSession.history.annotations, on: $0) }
    }
    try requireAnnotation(picSession.history.annotations.count == 3 &&
                          picExport3.width == picW && picExport3.height == picH &&
                          fnv1a64(picActual3) == fnv1a64(picExpected3) &&
                          fnv1a64(picActual3) != fnv1a64(picActual2),
                          "picture mode append stroke")
    picSession.undo()
    let picAfterUndo = MicaSurface.copyToOwnedImg(picSession.exportImage()!)!.img
    try requireAnnotation(fnv1a64(picAfterUndo) == fnv1a64(picActual2), "picture mode undo exact")
    picSession.redo()
    let picAfterRedo = MicaSurface.copyToOwnedImg(picSession.exportImage()!)!.img
    try requireAnnotation(fnv1a64(picAfterRedo) == fnv1a64(picActual3), "picture mode redo exact")
    picSession.teardown()
    config.resetBeautifyDefaults()
    print("PASS standalone AnnotationSession(isPictureMode: true) contract: hidden beautify, PIN_EDIT_DONE, 217×149 1:1 export, append + undo/redo exact")

    // 4. Fixed OvAnno full tool combination Swift AnnotationRenderer vs direct C reference FNV-1a 64-bit hash 100% equal
    let parity = try verifyCReferenceParity()
    print(String(format: "PASS %d-item all-tool OvAnno scene Swift vs C reference FNV-1a 100%% identical (1x=%016llx, 2x=%016llx)",
                 parity.cases, parity.hash1x, parity.hash2x))

    print(String(format: "VERIFY_M7 cases=%d hash1x=%016llx hash2x=%016llx picture_mode=PASS",
                 parity.cases, parity.hash1x, parity.hash2x))

    // 5. Preferences 9 pages × 8 languages layout check, dual palette 1..12 persistence & reset, and toolbar Shift+Cmd+B
    let settings = SettingsWindowController()
    defer { settings.close() }
    let win = try checkSettingsLayout(settings)

    // BeautifySettingsView appearance, click + arrow keys, and reset
    settings.select(.beautify)
    guard let beautifyPage = win.contentView as? BeautifySettingsView else {
        throw AnnotationFailure(check: "BeautifySettingsView")
    }
    for theme in ["light", "dark"] {
        AppConfig.shared.theme = theme
        win.layoutIfNeeded()
        beautifyPage.previewCard.display()
        beautifyPage.swatchGrid.display()
    }
    AppConfig.shared.theme = "auto"
    let cell0 = beautifyPage.swatchGrid.cellRect(for: 0)
    let clickLoc = beautifyPage.swatchGrid.convert(CGPoint(x: cell0.midX, y: cell0.midY), to: nil)
    beautifyPage.swatchGrid.mouseDown(with: NSEvent.mouseEvent(with: .leftMouseDown, location: clickLoc,
                                                               modifierFlags: [], timestamp: 0,
                                                               windowNumber: win.windowNumber, context: nil,
                                                               eventNumber: 1, clickCount: 1, pressure: 1)!)
    try requireAnnotation(config.beautifyPreset == Int32(BEAUTIFY_BG_TRANSPARENT), "swatch mouse click")
    for (keyCode, expected) in [(kVK_RightArrow, BEAUTIFY_BG_WHITE),
                                (kVK_DownArrow, BEAUTIFY_BG_VIOLET),
                                (kVK_LeftArrow, BEAUTIFY_BG_SUNSET),
                                (kVK_UpArrow, BEAUTIFY_BG_TRANSPARENT)] {
        let ev = NSEvent.keyEvent(with: .keyDown, location: .zero, modifierFlags: [], timestamp: 0,
                                  windowNumber: win.windowNumber, context: nil, characters: "",
                                  charactersIgnoringModifiers: "", isARepeat: false, keyCode: UInt16(keyCode))!
        beautifyPage.swatchGrid.keyDown(with: ev)
        try requireAnnotation(config.beautifyPreset == Int32(expected), "swatch key \(keyCode)")
    }
    config.beautifyEnabled = true
    config.beautifyFrame = Int32(BEAUTIFY_FRAME_MBP_BLACK)
    config.beautifyPadding = Int32(BEAUTIFY_PAD_WIDE)
    config.beautifyShadow = false
    config.beautifyRound = false
    beautifyPage.resetPage()
    try requireAnnotation(!config.beautifyEnabled &&
                          config.beautifyPreset == Int32(BEAUTIFY_BG_OCEAN) &&
                          config.beautifyFrame == Int32(BEAUTIFY_FRAME_NONE) &&
                          config.beautifyPadding == Int32(BEAUTIFY_PAD_COMPACT) &&
                          config.beautifyShadow && config.beautifyRound, "beautify resetPage")

    // AnnotationSettingsView & Dual Palette Editor 1..12 colors add/edit/drag-reorder/delete/reset
    settings.select(.annotation)
    guard let annoPage = win.contentView as? AnnotationSettingsView else {
        throw AnnotationFailure(check: "AnnotationSettingsView")
    }
    guard let row = annoPage.arrangedSubviews.first as? NSStackView,
          let sameColor = row.arrangedSubviews.first as? NSButton,
          let edit = row.arrangedSubviews.last as? NSButton else {
        throw AnnotationFailure(check: "edit palette button")
    }
    let original = config.sameColor
    sameColor.performClick(nil)
    try requireAnnotation(config.sameColor != original, "checkbox action")
    sameColor.performClick(nil)
    try requireAnnotation(config.sameColor == original, "checkbox restore")
    try press(edit)
    guard let palEditor = win.attachedSheet?.contentView as? AnnotationSettingsView.PaletteEditorView,
          let footer = palEditor.arrangedSubviews.last as? NSStackView,
          let ok = footer.arrangedSubviews.last as? NSButton else {
        throw AnnotationFailure(check: "palette sheet")
    }
    palEditor.layoutSubtreeIfNeeded()
    try requireAnnotation(palEditor.drafts[0].count == 8 && palEditor.drafts[1].count == 6, "initial palette counts")
    // Grow both palettes to 12 and verify 13th is rejected
    while palEditor.drafts[0].count < 12 {
        try requireAnnotation(palEditor.addColor(group: 0, rgb: UInt32(0x102030 + palEditor.drafts[0].count)), "add common")
    }
    while palEditor.drafts[1].count < 12 {
        try requireAnnotation(palEditor.addColor(group: 1, rgb: UInt32(0xa0b0c0 + palEditor.drafts[1].count)), "add marker")
    }
    try requireAnnotation(!palEditor.addColor(group: 0, rgb: 0x111111) &&
                          !palEditor.addColor(group: 1, rgb: 0x222222) &&
                          palEditor.drafts[0].count == 12 && palEditor.drafts[1].count == 12, "max 12 enforced")
    try requireAnnotation(palEditor.setColor(group: 0, index: 0, rgb: 0xabcdef), "edit swatch 0")
    // Drag-reorder swatch 0 -> slot 3 via mouse events on SwatchCanvasView
    let slot0 = palEditor.canvas.swatchRect(group: 0, slot: 0)
    let slot3 = palEditor.canvas.swatchRect(group: 0, slot: 3)
    for (type, pt) in [(NSEvent.EventType.leftMouseDown, CGPoint(x: slot0.midX, y: slot0.midY)),
                       (.leftMouseDragged, CGPoint(x: slot0.midX + 12, y: slot0.midY)),
                       (.leftMouseDragged, CGPoint(x: slot3.midX, y: slot3.midY)),
                       (.leftMouseUp, CGPoint(x: slot3.midX, y: slot3.midY))] {
        let loc = palEditor.canvas.convert(pt, to: nil)
        palEditor.canvas.performMouse(type: type, locationInWindow: loc)
    }
    try requireAnnotation(palEditor.drafts[0][3] == 0xabcdef, "drag reorder swatch 0 -> 3")
    palEditor.apply()
    try requireAnnotation(config.commonPalette.count == 12 && config.markerPalette.count == 12 &&
                          config.commonPalette[3] == 0xabcdef, "12-color persistence")

    // Shrink both palettes down to 1 and verify deletion below 1 is rejected
    while palEditor.drafts[0].count > 1 {
        try requireAnnotation(palEditor.removeColor(group: 0, index: 0), "remove common")
    }
    while palEditor.drafts[1].count > 1 {
        try requireAnnotation(palEditor.removeColor(group: 1, index: 0), "remove marker")
    }
    try requireAnnotation(!palEditor.removeColor(group: 0, index: 0) &&
                          !palEditor.removeColor(group: 1, index: 0) &&
                          palEditor.drafts[0].count == 1 && palEditor.drafts[1].count == 1, "min 1 enforced")
    try press(ok)
    try requireAnnotation(config.commonPalette.count == 1 && config.markerPalette.count == 1, "1-color persistence")

    // Reset palettes & annotation page
    config.sameColor = false
    config.reedit = .textOnly
    config.quickMark = false
    config.penCursor = .dot
    config.rememberTool = true
    config.clipSelection = false
    annoPage.resetPage()
    try requireAnnotation(config.sameColor &&
                          config.commonPalette == AnnotationConfig.defaultCommonPalette &&
                          config.markerPalette == AnnotationConfig.defaultMarkerPalette &&
                          config.reedit == .on && config.quickMark && config.penCursor == .crossDot &&
                          !config.rememberTool && config.clipSelection, "annotation resetPage")

    // Capture-mode toolbar beautify button + Shift+Cmd+B / Shift+Ctrl+B toggle
    let capSession = AnnotationSession(baseImg: sampleSrc.copy()!, colorSpace: p3, scale: 2,
                                       annotations: [], isPictureMode: false)!
    try requireAnnotation(!capSession.isBeautifyEnabled &&
                          capSession.toolbar.moreMenu.item(withTag: ToolbarItem.beautify.tag) != nil, "folded beautify button")
    try pressToolbar(capSession.toolbar, .beautify)
    try requireAnnotation(capSession.isBeautifyEnabled && capSession.exportImage()!.width > 112, "toolbar beautify on")
    let shiftCtrlB = NSEvent.keyEvent(with: .keyDown, location: .zero, modifierFlags: [.control, .shift],
                                      timestamp: 0, windowNumber: 0, context: nil, characters: "B",
                                      charactersIgnoringModifiers: "b", isARepeat: false, keyCode: UInt16(kVK_ANSI_B))!
    try requireAnnotation(capSession.keyDown(shiftCtrlB) && !capSession.isBeautifyEnabled &&
                          capSession.exportImage()!.width == 112, "Shift+Ctrl+B toggle off")
    try requireAnnotation(capSession.keyDown(shiftCmdB) && capSession.isBeautifyEnabled, "Shift+Cmd+B toggle on")
    capSession.teardown()
    try checkCopyOnSelect(directory: tempDir)

    guard let close = win.accessibilityCloseButton() as? NSButton else {
        throw AnnotationFailure(check: "settings close button")
    }
    try press(close)
    try requireAnnotation(!win.isVisible && win.contentView == nil, "settings close button teardown")
    settings.present(.beautify)
    win.cancelOperation(nil)
    try requireAnnotation(!win.isVisible && win.contentView == nil, "settings Escape teardown")
    print("PASS annotation settings 3 Mac tooltips × 8 languages")
    print("PASS 11 preference pages × 8 languages zero clipping, dual palettes 1..12 CRUD/drag/reset, Shift+Cmd+B/Shift+Ctrl+B and Built-in shortcuts")
}

private extension AnnotationSettingsView.SwatchCanvasView {
    func performMouse(type: NSEvent.EventType, locationInWindow: CGPoint) {
        let ev = NSEvent.mouseEvent(with: type, location: locationInWindow, modifierFlags: [],
                                    timestamp: 0, windowNumber: window?.windowNumber ?? 0,
                                    context: nil, eventNumber: 0, clickCount: 1, pressure: 1)!
        switch type {
        case .leftMouseDown: mouseDown(with: ev)
        case .leftMouseDragged: mouseDragged(with: ev)
        case .leftMouseUp: mouseUp(with: ev)
        default: break
        }
    }
}

@MainActor func checkSettingsLayout(_ settings: SettingsWindowController) throws -> NSWindow {
    try requireAnnotation(SettingsWindowController.Tab.allCases == [.general, .capture, .annotation, .toolbar, .beautify,
                                                                     .pin, .ocr, .record, .hotkeys, .translate, .agent], "eleven preference pages")
    settings.present(.general)
    guard let win = settings.window else { throw AnnotationFailure(check: "settings window") }

    func verifyNoOverflow(in root: NSView, context: String) throws {
        let bounds = root.bounds.insetBy(dx: -1.5, dy: -1.5)
        var tips = Set<String>()
        func walk(_ view: NSView) throws {
            guard !view.isHidden else { return }
            if let tip = view.toolTip { tips.insert(tip) }
            if view !== root {
                let frame = view.convert(view.bounds, to: root)
                try requireAnnotation(bounds.contains(frame),
                                      "overflow in \(context): \(type(of: view)) frame=\(frame) root=\(root.bounds)")
            }
            if let field = view as? NSTextField, field.maximumNumberOfLines == 1 || field.usesSingleLineMode,
               field.lineBreakMode != .byTruncatingMiddle {
                let needed = ceil((field.stringValue as NSString).size(withAttributes: [.font: field.font!]).width)
                try requireAnnotation(field.bounds.width + 4 >= needed,
                                      "text clipped in \(context): '\(field.stringValue)' \(field.bounds.width) < \(needed)")
            }
            if let button = view as? NSButton, !(view is NSPopUpButton), !button.title.isEmpty {
                let font = button.font ?? .systemFont(ofSize: 13)
                let needed = ceil((button.title as NSString).size(withAttributes: [.font: font]).width)
                try requireAnnotation(button.bounds.width + 4 >= needed,
                                      "button clipped in \(context): '\(button.title)' \(button.bounds.width) < \(needed)")
            }
            if let popup = view as? NSPopUpButton, let item = popup.selectedItem {
                let needed = ceil((item.title as NSString).size(withAttributes: [.font: popup.font!]).width) + 20
                try requireAnnotation(popup.bounds.width >= needed,
                                      "popup clipped in \(context): '\(item.title)' \(popup.bounds.width) < \(needed)")
            }
            if let scroll = view as? NSScrollView, let table = scroll.documentView as? NSTableView {
                try requireAnnotation(table.frame.width <= scroll.contentSize.width + 1, "table exceeds viewport " + context)
                return
            }
            for child in view.subviews { try walk(child) }
        }
        try walk(root)
        if win.title == SettingsWindowController.Tab.annotation.label {
            for key in ["MAC_ANNO_QUICK_MARK_TIP", "MAC_ANNO_CAP_REMEMBER_TIP", "MAC_ANNO_CLIP_SEL_TIP"] {
                let value = L10n.tr(key)
                try requireAnnotation(!value.isEmpty && value != key && tips.contains(value), "missing tip \(context) \(key)")
            }
        }
    }

    let requiredShortcutKeys = ["⌘L", "⌘1–⌘9", "⌘Z / ⇧⌘Z", "⌘E", "⇧⌘B", "⌘B / ⌘I / ⌘U", "+ / -", "⌫",
                                "⌘O", "⇧⌘C", "⇧⌘O", "⌘A", "⇧⌘R", "⇧⌘G", "⌃⇧P"]
    let previousShelfMaximum = ShelfConfig.shared.maximum
    defer { ShelfConfig.shared.maximum = previousShelfMaximum }
    for language in L10n.languages {
        AppConfig.shared.lang = language
        for (index, tab) in SettingsWindowController.Tab.allCases.enumerated() {
            if tab == .pin { ShelfConfig.shared.maximum = 100 }
            settings.sidebar.selectRowIndexes(IndexSet(integer: index), byExtendingSelection: false)
            try checkSidebar(settings)
            win.layoutIfNeeded()
            win.displayIfNeeded()
            try requireAnnotation(win.title == tab.label, "tab selection \(language)/\(tab.rawValue)")
            guard let content = win.contentView else { throw AnnotationFailure(check: "content \(tab)") }
            try verifyNoOverflow(in: content, context: "\(language)/\(tab.rawValue)")
            if tab == .pin {
                let label = (content as! PinSettingsView).maximumValue
                try requireAnnotation(label.stringValue == "100" && label.frame.width >= label.fittingSize.width,
                                      "shelf_max_items 100 clipping \(language)")
            }
        }
        let builtIn = HotkeysSettingsView.builtInShortcuts()
        for key in requiredShortcutKeys {
            try requireAnnotation(builtIn.contains { $0.keys == key && !$0.description.isEmpty && !$0.description.hasPrefix("MAC_") },
                                  "missing built-in shortcut \(key) in \(language)")
        }
    }
    AppConfig.shared.lang = "zh-Hans"
    return win
}

@MainActor private func checkS2DDesktop(suite: String) async throws {
    let defaults = AppConfig.shared.defaults
    let saved = defaults.persistentDomain(forName: suite)
    defaults.removePersistentDomain(forName: suite)
    defer { defaults.setPersistentDomain(saved ?? [:], forName: suite) }

    let coordinator = CaptureCoordinator()
    let screens = NSScreen.screens
    let geometry = DisplayGeometry(screens: screens)
    let desktopContent = try await SCShareableContent.excludingDesktopWindows(false, onScreenWindowsOnly: true)
    let board = NSPasteboard.withUniqueName()
    defer { board.releaseGlobally() }
    let tempDir = FileManager.default.temporaryDirectory.appendingPathComponent("mica-s2d-desk-\(UUID().uuidString)")
    try FileManager.default.createDirectory(at: tempDir, withIntermediateDirectories: true)
    defer { try? FileManager.default.removeItem(at: tempDir) }

    for (index, screen) in screens.enumerated() {
        if index > 0 {
            try await Task.sleep(for: .milliseconds(1300))
            try requireAnnotation(!NSApp.windows.contains { $0 is OverlayPanel }, "idle overlay panels retained")
        }
        coordinator.startCapture()
        let deadline = ContinuousClock.now + .seconds(8)
        while NSApp.windows.compactMap({ $0 as? OverlayPanel }).filter(\.isVisible).count < screens.count {
            if .now > deadline { throw AnnotationFailure(check: "desktop capture") }
            try await Task.sleep(for: .milliseconds(20))
        }
        guard let panel = NSApp.windows.compactMap({ $0 as? OverlayPanel }).first(where: { $0.screen == screen }),
              let overlay = panel.canvas.session else { throw AnnotationFailure(check: "desktop panel") }
        defer { if coordinator.isOverlayActive { overlay.teardown() } }

        let scale = screen.backingScaleFactor
        let frame = geometry.toQuartz(screen.frame)
        panel.makeKey()
        func send(_ type: NSEvent.EventType, _ p: CGPoint) {
            let loc = CGPoint(x: p.x, y: frame.height - p.y)
            NSApp.sendEvent(NSEvent.mouseEvent(with: type, location: loc, modifierFlags: [],
                                              timestamp: ProcessInfo.processInfo.systemUptime,
                                              windowNumber: panel.windowNumber, context: nil,
                                              eventNumber: 0, clickCount: 1, pressure: 1)!)
        }
        let sel = CGRect(x: 120, y: 120, width: 320, height: 200)
        send(.leftMouseDown, sel.origin)
        send(.leftMouseDragged, CGPoint(x: sel.maxX, y: sel.maxY))
        send(.leftMouseUp, CGPoint(x: sel.maxX, y: sel.maxY))
        guard let editor = overlay.editor as? AnnotationSession else { throw AnnotationFailure(check: "desktop editor") }
        let driver = EditCheck(panel: panel, editor: editor, origin: sel.origin, desktop: true)
        try press(editor.toolbar.main.buttons[0])
        driver.drag(CGPoint(x: 30, y: 30), CGPoint(x: 240, y: 150))
        // Deselect so UI handle CAShapeLayers do not sit above the 1:1 IOSurface pixels on screen.
        editor.selectTool(T_PEN)

        // Verify live 1:1 un-beautified canvas on screen matches IOSurface even after Shift+Cmd+B enables beautify
        try driver.key(kVK_ANSI_B, [.command, .shift])
        try requireAnnotation(editor.isBeautifyEnabled, "desktop Shift+Cmd+B")
        let display = desktopContent.displays.first { $0.displayID == screen.displayID }!
        let filter = SCContentFilter(display: display, excludingWindows: [])
        CATransaction.flush()
        try await Task.sleep(for: .milliseconds(120))
        let wPx = Int(frame.width * scale), hPx = Int(frame.height * scale)
        let liveFrame: CGImage
        if #available(macOS 26.0, *) {
            let capture = SCScreenshotConfiguration()
            capture.width = wPx
            capture.height = hPx
            capture.showsCursor = false
            capture.displayIntent = .local
            capture.dynamicRange = .sdr
            guard let img = try await SCScreenshotManager.captureScreenshot(contentFilter: filter,
                                                                            configuration: capture).sdrImage else {
                throw AnnotationFailure(check: "desktop SDR")
            }
            liveFrame = img
        } else {
            let capCfg = SCStreamConfiguration()
            capCfg.width = wPx
            capCfg.height = hPx
            capCfg.showsCursor = false
            liveFrame = try await SCScreenshotManager.captureImage(contentFilter: filter, configuration: capCfg)
        }
        let inner = CGRect(x: sel.minX + 16, y: sel.minY + 16, width: 260, height: 150)
        let clip = MicaSurface.pixelRect(inner, scale: scale)
        let screenImg = MicaSurface.copyToOwnedImg(liveFrame.cropping(to: DisplayPx(clip: clip).rect)!)!.img
        let localClip = MicaSurface.pixelRect(CGRect(x: 16, y: 16, width: 260, height: 150), scale: scale)
        let diff = DrawQueue.sync {
            var count = 0
            MicaSurface.withLockedSurf(surface: editor.ioSurface!, clip: localClip) { surf in
                for y in 0..<Int(screenImg.raw.h) {
                    let row = surf.px + (y + Int(localClip.top)) * Int(surf.stride) + Int(localClip.left)
                    for x in 0..<Int(screenImg.raw.w) where row[x] != screenImg.raw.px[y * Int(screenImg.raw.w) + x] {
                        count += 1
                    }
                }
            }
            return count
        }
        try requireAnnotation(diff == 0, "desktop live canvas 1:1 diff=\(diff)")

        let config = AnnotationConfig.shared
        config.beautifyPreset = Int32(BEAUTIFY_BG_TRANSPARENT)
        config.beautifyFrame = Int32(BEAUTIFY_FRAME_MACOS)
        let pngURL = tempDir.appendingPathComponent("desk-\(screen.displayID).png")
        let jpgURL = tempDir.appendingPathComponent("desk-\(screen.displayID).jpg")
        let autoDir = tempDir.appendingPathComponent("auto-\(screen.displayID)", isDirectory: true)
        defaults.set(true, forKey: "also_save")
        defaults.set(autoDir.path, forKey: "save_dir")
        overlay.onSave = { image, _ in
            try MicaSurface.writeImage(image, format: .png, to: pngURL)
            try MicaSurface.writeImage(image, format: .jpeg(quality: 0.92), to: jpgURL)
            return false
        }
        overlay.pasteboard = board
        try press(editor.toolbar.main.buttons.first { $0.tag == -3 }!)
        try press(editor.toolbar.main.buttons.first { $0.tag == -5 }!)
        coordinator.flushSaves()
        let files = try FileManager.default.contentsOfDirectory(at: autoDir, includingPropertiesForKeys: nil)
        guard files.count == 1, let clip = board.data(forType: .png) else {
            throw AnnotationFailure(check: "desktop copy and auto-save")
        }
        let pngDec = CGImageSourceCreateImageAtIndex(CGImageSourceCreateWithURL(pngURL as CFURL, nil)!, 0, nil)!
        let jpgDec = CGImageSourceCreateImageAtIndex(CGImageSourceCreateWithURL(jpgURL as CFURL, nil)!, 0, nil)!
        let jpgPixels = MicaSurface.copyToOwnedImg(jpgDec)!.img
        let pngPixels = pngDec.dataProvider!.data! as Data
        try requireAnnotation(pngDec.width > Int(sel.width * scale) && pngDec.alphaInfo == .last &&
                              pngPixels[3] == 0 && (jpgPixels.raw.px[0] & 0xffffff) == 0xffffff,
                              "desktop beautify exports")
        for data in [clip, try Data(contentsOf: files[0])] {
            let decoded = CGImageSourceCreateImageAtIndex(CGImageSourceCreateWithData(data as CFData, nil)!, 0, nil)!
            try requireAnnotation(decoded.width == pngDec.width && decoded.height == pngDec.height &&
                                  decoded.colorSpace == pngDec.colorSpace && decoded.dataProvider!.data! as Data == pngPixels,
                                  "desktop beautified PNG, clipboard and auto-save differ")
        }
        print("PASS desktop \(screen.localizedName) \(Int(scale))x frame=\(frame) Shift+Cmd+B live 1:1 diff=0, transparent macOS-frame PNG/clipboard/auto-save identical & white JPEG")
    }

    // Present SettingsWindowController on live desktop and cycle all tabs
    let settings = SettingsWindowController()
    for tab in SettingsWindowController.Tab.allCases {
        settings.present(tab)
        settings.window?.displayIfNeeded()
        try await Task.sleep(for: .milliseconds(60))
    }
    settings.close()
    print("PASS live 5-tab Preferences")
}

private final class BackgroundRedrawProbe: NSObject, CALayerDelegate {
    var displayCalls = 0
    func display(_ layer: CALayer) { displayCalls += 1 }
}

@MainActor func measureEditing(
    _ mode: String,
    pins: (() -> PinManager)?,
    capture: () -> Void,
    preferences: (SettingsWindowController.Tab) -> SettingsWindowController
) async throws {
    enum Failure: Error { case mode, handshake, timeout, selection, teardown, verification(String) }

    func sample(_ phase: String) async throws {
        print("PHASE=\(phase) pid=\(getpid())")
        fflush(stdout)
        let ack = await withCheckedContinuation { continuation in
            DispatchQueue.global().async { continuation.resume(returning: readLine()) }
        }
        guard ack == "sampled" else { throw Failure.handshake }
    }

    let expectedScreens = args.contains("--single-screen") ? 1 : 2
    func freeze() async throws -> (panel: OverlayPanel, screens: Int) {
        capture()
        let deadline = ContinuousClock.now + .seconds(5)
        while .now < deadline {
            try await Task.sleep(for: .milliseconds(10))
            let panels = NSApp.windows.compactMap { $0 as? OverlayPanel }.filter(\.isVisible)
            if panels.count == NSScreen.screens.count,
               let panel = panels.first(where: { $0.canvas.sampledColor != nil }) {
                guard panels.count == expectedScreens else {
                    throw Failure.verification("expected \(expectedScreens) screens, froze \(panels.count)")
                }
                return (panel, panels.count)
            }
        }
        throw Failure.timeout
    }

    func select(_ panel: OverlayPanel, width: CGFloat = 340, height: CGFloat = 220) throws {
        let start = CGPoint(x: max(40, panel.frame.width / 4), y: max(60, panel.frame.height / 3))
        let end = CGPoint(x: start.x + width, y: start.y + height)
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
        try await Task.sleep(for: .seconds(2))
        for _ in 1...10 {
            let (panel, _) = try await freeze()
            panel.canvas.session!.escape()
            try await Task.sleep(for: .seconds(1))
        }
        return
    }

    if let pins {
        try await measurePins(mode, makePins: pins, sample: sample, capturePin: {
            let (panel, screens) = try await freeze()
            try select(panel)
            let overlay = panel.canvas.session!
            overlay.pinActiveSelection()
            guard !overlay.hasActiveEscapeHotKey, !panel.isVisible else { throw Failure.teardown }
            return screens
        }, preferences: preferences)
        return
    }

    if mode == "brush5k" {
        let wPx = 5120, hPx = 2880
        let scale: CGFloat = 2
        let wPt = CGFloat(wPx) / scale, hPt = CGFloat(hPx) / scale
        let p3 = CGColorSpace(name: CGColorSpace.displayP3)!
        guard let base = OwnedImg(width: wPx, height: hPx) else {
            throw Failure.verification("5K OwnedImg allocation")
        }
        for i in 0..<(wPx * hPx) {
            base.raw.px[i] = 0xff000000 | UInt32((i & 0xff) << 16 | ((i >> 8) & 0xff) << 8 | 0x58)
        }
        guard let frozenCG = MicaSurface.makeCGImage(from: base, colorSpace: p3),
              let editorBase = base.copy(),
              let editor = AnnotationSession(baseImg: editorBase, colorSpace: p3, scale: scale,
                                             annotations: [], isPictureMode: false) else {
            throw Failure.verification("5K session setup")
        }
        let frame = CGRect(x: 0, y: 0, width: wPt, height: hPt)
        let snapshot = DisplaySnapshot(displayID: 5000, appKitFrame: frame, quartzFrame: frame,
                                       safeTopInset: 0, scale: scale, colorSpace: .displayP3, cgImage: frozenCG)
        let panel = OverlayPanel()
        panel.setFrame(frame.offsetBy(dx: -16000, dy: -16000), display: false)
        panel.canvas.show(snapshot)
        panel.canvas.render(rect: frame, editing: true, dimensions: "5120 × 2880", safeTop: 0)
        panel.canvas.mount(editor, rect: frame, controls: true, safeTop: 0)
        defer {
            editor.teardown()
            panel.park()
        }

        guard let bgLayer = panel.canvas.layer?.sublayers?.first else {
            throw Failure.verification("background layer missing")
        }
        let initialBgContents = bgLayer.contents as AnyObject?
        let probe = BackgroundRedrawProbe()
        bgLayer.delegate = probe
        defer { bgLayer.delegate = nil }

        let config = AnnotationConfig.shared
        config[size: T_PEN] = 6
        config[size: T_MARKER] = 20
        config.marker = MARKER_SMART

        func runStroke(tool: Int32, yBase: CGFloat, steps: Int) throws -> (times: [Double], maxDirtyPct: Double) {
            let before = editor.history.annotations.count
            editor.selectTool(tool)
            let startPt = CGPoint(x: 120, y: yBase)
            editor.handle(NSEvent.mouseEvent(with: .leftMouseDown, location: startPt, modifierFlags: [],
                                             timestamp: 0, windowNumber: panel.windowNumber, context: nil,
                                             eventNumber: 0, clickCount: 1, pressure: 1)!, at: startPt)
            var times = [Double]()
            times.reserveCapacity(steps)
            var maxPct = 0.0
            let totalPixels = Double(wPx * hPx)
            for step in 1...steps {
                let x = 120 + CGFloat(step) * 18
                let y = yBase + sin(CGFloat(step) * 0.25) * 32
                let pt = CGPoint(x: x, y: y)
                let t0 = now_ms()
                editor.handle(NSEvent.mouseEvent(with: .leftMouseDragged, location: pt, modifierFlags: [],
                                                 timestamp: 0, windowNumber: panel.windowNumber, context: nil,
                                                 eventNumber: step, clickCount: 1, pressure: 1)!, at: pt)
                editor.tick()
                let elapsed = now_ms() - t0
                try checkBrushWrite(editor, at: pt, base: base)
                times.append(elapsed)
                let d = editor.lastDirtyRect
                let area = Double(max(0, d.right - d.left)) * Double(max(0, d.bottom - d.top))
                maxPct = max(maxPct, (area / totalPixels) * 100.0)
            }
            let endPt = CGPoint(x: 120 + CGFloat(steps) * 18, y: yBase)
            editor.handle(NSEvent.mouseEvent(with: .leftMouseUp, location: endPt, modifierFlags: [],
                                             timestamp: 0, windowNumber: panel.windowNumber, context: nil,
                                             eventNumber: steps + 1, clickCount: 1, pressure: 1)!, at: endPt)
            guard !editor.isDrawing, editor.history.annotations.count == before + 1,
                  let stroke = editor.history.annotations.last, stroke.raw.tool == tool, stroke.raw.npt > 1 else {
                throw Failure.verification("brush commit tool=\(tool)")
            }
            return (times, maxPct)
        }

        // Warm-up 4-step stroke then undo so cold caches don't skew steady-state drag measurement
        _ = try runStroke(tool: T_PEN, yBase: 200, steps: 4)
        editor.undo()

        let penRun = try runStroke(tool: T_PEN, yBase: 520, steps: 120)
        let markerRun = try runStroke(tool: T_MARKER, yBase: 920, steps: 120)
        let bgUnchanged = (bgLayer.contents as AnyObject?) === initialBgContents
        let bgRedraws = probe.displayCalls + (bgUnchanged ? 0 : 1)

        func stats(_ values: [Double]) -> (p50: Double, p95: Double, max: Double) {
            let sorted = values.sorted()
            let p50 = sorted[sorted.count / 2]
            let idx95 = min(sorted.count - 1, Int(ceil(Double(sorted.count) * 0.95)) - 1)
            return (p50, sorted[idx95], sorted.last!)
        }
        let penStats = stats(penRun.times)
        let markerStats = stats(markerRun.times)
        let allStats = stats(penRun.times + markerRun.times)
        let maxDirty = max(penRun.maxDirtyPct, markerRun.maxDirtyPct)

        print(String(format: "BRUSH5K canvas=5120x2880 steps=120+120 writes=%d+%d commits=%d " +
                     "pen_p50=%.3f pen_p95=%.3f pen_max=%.3f marker_p50=%.3f marker_p95=%.3f marker_max=%.3f " +
                     "all_p50=%.3f all_p95=%.3f all_max=%.3f max_dirty_pct=%.4f bg_redraws=%d",
                     penRun.times.count, markerRun.times.count, editor.history.annotations.count,
                     penStats.p50, penStats.p95, penStats.max,
                     markerStats.p50, markerStats.p95, markerStats.max,
                     allStats.p50, allStats.p95, allStats.max,
                     maxDirty, bgRedraws))
        guard penStats.p95 <= 4.0, markerStats.p95 <= 4.0, allStats.p95 <= 4.0,
              maxDirty < 5.0, bgRedraws == 0 else {
            throw Failure.verification("5K brush threshold failed")
        }
        return
    }

    if mode == "verify" {
        // M8: Display P3 IOSurface preview == clipboard PNG == saved PNG (0 pixel diff) + negative-origin dual-screen
        let p3 = CGColorSpace(name: CGColorSpace.displayP3)!
        let w = 320, h = 200
        let src = OwnedImg(width: w, height: h)!
        for i in 0..<(w * h) { src.raw.px[i] = 0xff000000 | UInt32((i * 19) & 0xffffff) }
        let mark = OwnedAnno()
        mark.raw.tool = T_ARROW
        mark.raw.color = 0xef4444
        mark.raw.size = 6
        mark.raw.stroke = (ARROW_HEAD_TAPERED << STROKE_HEAD_SHIFT) | STROKE_GRADIENT
        try requireAnnotation(mark.setPoints([POINT(x: 24, y: 30), POINT(x: 110, y: 16),
                                              POINT(x: 190, y: 174), POINT(x: 288, y: 150)]), "mark points")
        AnnotationConfig.shared.beautifyEnabled = false
        guard let session = AnnotationSession(baseImg: src.copy()!, colorSpace: p3, scale: 2,
                                              annotations: [mark], isPictureMode: false),
              let exported = session.exportImage(),
              let surface = session.ioSurface else {
            throw Failure.verification("M8 session")
        }
        let dir = FileManager.default.temporaryDirectory.appendingPathComponent("mica-m8-\(UUID().uuidString)")
        try FileManager.default.createDirectory(at: dir, withIntermediateDirectories: true)
        defer { try? FileManager.default.removeItem(at: dir) }
        let board = NSPasteboard.withUniqueName()
        defer { board.releaseGlobally() }
        let pngURL = dir.appendingPathComponent("m8.png")
        try MicaSurface.writeImage(exported, format: .png, to: pngURL)
        try MicaSurface.copyToPasteboard(exported, pointSize: CGSize(width: 160, height: 100), to: board)
        let savedDec = CGImageSourceCreateImageAtIndex(CGImageSourceCreateWithURL(pngURL as CFURL, nil)!, 0, nil)!
        let clipDec = CGImageSourceCreateImageAtIndex(CGImageSourceCreateWithData(board.data(forType: .png)! as CFData, nil)!, 0, nil)!
        let savedImg = MicaSurface.copyToOwnedImg(savedDec)!
        let clipImg = MicaSurface.copyToOwnedImg(clipDec)!
        let preview = try checkPreviewPixels(surface, width: w, height: h, saved: savedImg.img, copied: clipImg.img)
        session.teardown()
        guard savedImg.colorSpace == p3, clipImg.colorSpace == p3 else {
            throw Failure.verification("M8 Display P3")
        }
        let geometry = DisplayGeometry(primaryHeight: 982)
        let local = CGRect(x: 32, y: 20, width: 210, height: 135)
        let expected = MicaSurface.copyToOwnedImg(exported.cropping(to: local)!)!.img
        let config = AnnotationConfig.shared
        config.beautifyEnabled = true
        config.beautifyFrame = Int32(BEAUTIFY_FRAME_BROWSER)
        let reference = MicaSurface.applyBeautify(to: expected, prefs: config.beautifyPrefs, colorSpace: p3)!
        for origin in [CGPoint(x: -w, y: 0), CGPoint(x: 0, y: -h)] {
            let frame = CGRect(origin: origin, size: CGSize(width: w, height: h))
            let snap = DisplaySnapshot(displayID: 77, appKitFrame: geometry.toAppKit(frame), quartzFrame: frame,
                                       safeTopInset: 0, scale: 1, colorSpace: .displayP3, cgImage: exported)
            let selection = local.offsetBy(dx: origin.x, dy: origin.y)
            guard let crop = MicaSurface.cropSelection(selection, from: [snap]),
                  let pixels = MicaSurface.copyToOwnedImg(crop.image),
                  let editor = AnnotationSession(baseImg: pixels.img, colorSpace: p3, scale: 1,
                                                 annotations: [], isPictureMode: false) else {
                throw Failure.verification("negative display selection")
            }
            defer { editor.teardown() }
            editor.attach(AnnotationDesktop(initial: selection, bounds: frame, frozen: { _ in nil }, windowAt: { _ in nil }))
            try requireAnnotation(editor.exportImage()?.dataProvider?.data as Data? == reference.dataProvider?.data as Data?,
                                  "negative display offset \(origin)")
        }
        print("VERIFY_M8 compared=\(preview.compared) preview_export_diff=\(preview.diff) icc=DisplayP3 neg_origin=PASS")
        return
    }

    guard mode == "stress" else { throw Failure.mode }
    let defaults = AppConfig.shared.defaults
    defaults.set(false, forKey: "exit_ask")
    try await Task.sleep(for: .seconds(10))
    try await sample("BASELINE")

    let directory = expectedScreens == 2 ? "build/s2-metrics" : "build/s2-metrics-single"
    let file = URL(filePath: "\(directory)/selection-\(getpid()).png")
    let presets: [Int32] = [
        Int32(BEAUTIFY_BG_OCEAN), Int32(BEAUTIFY_BG_TRANSPARENT), Int32(BEAUTIFY_BG_AURORA),
        Int32(BEAUTIFY_BG_SUNSET), Int32(BEAUTIFY_BG_WHITE)
    ]
    let frames: [Int32] = [
        Int32(BEAUTIFY_FRAME_MACOS), Int32(BEAUTIFY_FRAME_GLASS), Int32(BEAUTIFY_FRAME_BROWSER),
        Int32(BEAUTIFY_FRAME_STACK), Int32(BEAUTIFY_FRAME_MBP_BLACK)
    ]

    for round in 1...20 {
        let (panel, screens) = try await freeze()
        let overlay = panel.canvas.session!
        try select(panel)
        try await Task.sleep(for: .milliseconds(30))
        guard let editor = overlay.editor as? AnnotationSession else { throw Failure.selection }

        try autoreleasepool {
            let config = AnnotationConfig.shared
            let origin = editor.history.selection.origin
            let driver = EditCheck(panel: panel, editor: editor, origin: origin, desktop: false)

            // 1. T_RECT
            config.fill = 0
            editor.selectTool(T_RECT)
            driver.drag(CGPoint(x: 16, y: 16), CGPoint(x: 96, y: 72))
            // 2. T_ELLIPSE
            editor.selectTool(T_ELLIPSE)
            driver.drag(CGPoint(x: 108, y: 16), CGPoint(x: 186, y: 72), .option)
            // 3. T_LINE
            editor.selectTool(T_LINE)
            driver.drag(CGPoint(x: 198, y: 20), CGPoint(x: 312, y: 44), .option)
            // 4. T_ARROW + curve bend (CTRL_A -> 4-point Bezier)
            editor.selectTool(T_ARROW)
            driver.drag(CGPoint(x: 198, y: 66), CGPoint(x: 316, y: 92), .option)
            let handle = try driver.handle(2)
            driver.drag(handle, CGPoint(x: handle.x, y: handle.y - 18))
            // 5. T_PEN (50-point freehand stroke)
            editor.selectTool(T_PEN)
            driver.mouse(.leftMouseDown, CGPoint(x: 20, y: 96), flags: .option)
            for step in 1..<50 {
                let pt = CGPoint(x: 20 + CGFloat(step) * 5.5, y: 96 + sin(CGFloat(step) * 0.3) * 10)
                driver.mouse(step == 49 ? .leftMouseUp : .leftMouseDragged, pt, flags: .option)
            }
            // 6. T_MARKER (freehand highlighter)
            config.marker = MARKER_SMART
            editor.selectTool(T_MARKER)
            driver.mouse(.leftMouseDown, CGPoint(x: 20, y: 124), flags: .option)
            for step in 1...12 {
                let pt = CGPoint(x: 20 + CGFloat(step) * 20, y: 124 + CGFloat(step % 3) * 2)
                driver.mouse(step == 12 ? .leftMouseUp : .leftMouseDragged, pt, flags: .option)
            }
            // 7. T_MOSAIC (Gaussian blur)
            config.mosaic = MOSAIC_BLUR
            editor.selectTool(T_MOSAIC)
            driver.drag(CGPoint(x: 20, y: 144), CGPoint(x: 112, y: 196), .option)
            // 8. T_TEXT (multi-line CJK + Latin)
            editor.selectTool(T_TEXT)
            let textPt = CGPoint(x: 126, y: 144)
            driver.mouse(.leftMouseDown, textPt, flags: .option)
            driver.mouse(.leftMouseUp, textPt, flags: .option)
            editor.textEditor?.insertText("Mica S2\n标注 \(round)", replacementRange: NSRange(location: 0, length: 0))
            _ = editor.commitTextEdit()
            // 9. T_NUMBER (callout box with text)
            config.numberStyle = NUM_STYLE_CARD
            editor.selectTool(T_NUMBER)
            let numPt = CGPoint(x: 230, y: 156)
            driver.mouse(.leftMouseDown, numPt, flags: .option)
            driver.mouse(.leftMouseUp, numPt, flags: .option)
            editor.textEditor?.insertText("步骤 \(round)", replacementRange: NSRange(location: 0, length: 0))
            _ = editor.commitTextEdit()
            // 10. T_SPOT (spotlight)
            editor.selectTool(T_SPOT)
            driver.drag(CGPoint(x: 16, y: 16), CGPoint(x: 190, y: 110), .option)
            // 11. T_LENS (magnifier)
            editor.selectTool(T_LENS)
            driver.drag(CGPoint(x: 244, y: 14), CGPoint(x: 320, y: 74), .option)

            let marks = editor.history.annotations
            try requireAnnotation(marks.map { $0.raw.tool } == ToolbarItem.tools.map { Int32($0.tag) } &&
                                  marks[3].raw.npt == 4 && marks[4].raw.npt == 50 &&
                                  marks[6].raw.fill == MOSAIC_BLUR && marks[7].text.contains("\n") &&
                                  marks[8].numberStyle == NUM_STYLE_CARD && !marks[8].text.isEmpty,
                                  "round \(round) incomplete annotations")
            for _ in 0..<5 { editor.undo() }
            try requireAnnotation(editor.history.annotations.count == 6, "round \(round) undo")
            for _ in 0..<3 { editor.redo() }
            try requireAnnotation(editor.history.annotations.count == 9, "round \(round) redo")
        }

        if round == 20 { try await sample("PEAK") }
        if round.isMultiple(of: 2) {
            overlay.escape()
        } else {
            let idx = (round / 2) % presets.count
            AnnotationConfig.shared.beautifyPreset = presets[idx]
            AnnotationConfig.shared.beautifyFrame = frames[idx]
            if !editor.isBeautifyEnabled { editor.toggleBeautify() }
            overlay.onSave = { image, _ in
                try MicaSurface.writeImage(image, format: .png, to: file)
                return true
            }
            overlay.save()
            try FileManager.default.removeItem(at: file)
        }
        guard !overlay.hasActiveEscapeHotKey, !panel.isVisible else { throw Failure.teardown }

        // Open Preferences, switch between「标注」and「美化」tabs (rendering live preview & swatches), then close
        do {
            let settings = preferences(.annotation)
            settings.window?.displayIfNeeded()
            try await Task.sleep(for: .milliseconds(45))
            settings.select(.beautify)
            settings.window?.displayIfNeeded()
            try await Task.sleep(for: .milliseconds(45))
            settings.close()
        }
        try await Task.sleep(for: .milliseconds(30))
        print("ROUND=\(round) screens=\(screens) tools=11 result=\(round.isMultiple(of: 2) ? "cancel" : "beautify-png")")
        fflush(stdout)
    }
    AnnotationConfig.shared.resetBeautifyDefaults()

    let end = ContinuousClock.now
    try await Task.sleep(until: end + .seconds(5), clock: .continuous)
    try await sample("IDLE_5S")
    try await Task.sleep(until: end + .seconds(30), clock: .continuous)
    try await sample("IDLE_30S")
}

@MainActor func runSelfTests(_ app: NSApplication) {
    if let index = args.firstIndex(of: "--self-test") {
        PermissionState.recordLaunchIdentity()
        let valid = ["s1a", "s1b", "s1c", "s2a", "s2b", "s2c", "s2d", "s3a", "s3b", "s3c",
                     "s4a", "s4b", "s4c", "s4d", "s5a", "s5b", "s5c", "s5", "s6a", "s6b", "s6c", "s6", "s7a", "s7b", "s7c", "s7", "s8a1", "s8a2", "s8a3", "s8a", "s8b1", "s8b2", "s8b3", "s8b", "s8c1", "s8c2", "s8c3", "s8c", "s8", "s9a1", "s9a2", "s9a3", "s9a", "s9b1", "s9b2", "s9b3", "s9b", "s9c1", "s9c2", "s9c3", "s9c", "s9"]
        guard index + 1 < args.count, valid.contains(args[index + 1]), let suite = AppConfig.defaultsSuite else {
            FileHandle.standardError.write(Data("Usage: Mica --defaults-suite <name> --self-test \(valid.joined(separator: "|"))\n".utf8))
            exit(1)
        }
        do {
            let test = args[index + 1]
            if test == "s9b1" {
                try checkS9B1()
                print("S9B1_SELF_TEST_OK")
                exit(0)
            }
            if test == "s4d" && !args.contains("--desktop") {
                try checkS4D(suite: suite)
                print("S4D_SELF_TEST_OK")
                exit(0)
            }
            if ["s3b", "s3c", "s4a", "s4b", "s4c", "s4d", "s5a", "s5b", "s5c", "s5", "s6a", "s6b", "s6c", "s6", "s7a", "s7b", "s7c", "s7", "s8a1", "s8a2", "s8a3", "s8a", "s8b1", "s8b2", "s8b3", "s8b", "s8c1", "s8c2", "s8c3", "s8c", "s8", "s9a1", "s9a2", "s9a3", "s9a", "s9b2", "s9b3", "s9b", "s9c1", "s9c2", "s9c3", "s9c", "s9"].contains(test) {
                let desktop = args.contains("--desktop")
                Task {
                    do {
                        if test == "s9c2" { try await checkS9C2() }
                        if test == "s9c3" { try await checkS9C3(desktop: desktop) }
                        if test == "s9c" { try checkS9C1(); try await checkS9C2(); try await checkS9C3(desktop: desktop) }
                        if test == "s9" {
                            try checkS9A1()
                            try await checkS9A2()
                            try await checkS9A3(suite: suite, desktop: desktop)
                            try checkS9B1()
                            try await checkS9B2(suite: suite)
                            try await checkS9B3(suite: suite)
                            try checkS7C(suite: suite, desktop: desktop)
                            try checkS9C1()
                            try await checkS9C2()
                            try await checkS9C3(desktop: desktop)
                        }
                        if test == "s9c1" { try checkS9C1() }
                        if test == "s9b2" { try await checkS9B2(suite: suite) }
                        if test == "s9b3" { try await checkS9B3(suite: suite) }
                        if test == "s9b" {
                            try checkS9B1()
                            try await checkS9B2(suite: suite)
                            try await checkS9B3(suite: suite)
                        }
                        if test == "s9a1" || test == "s9a" { try checkS9A1() }
                        if test == "s9a2" || test == "s9a" { try await checkS9A2() }
                        if test == "s9a3" || test == "s9a" { try await checkS9A3(suite: suite, desktop: desktop) }
                        if test == "s9a" { try checkS7C(suite: suite, desktop: desktop) }
                        if test == "s8a1" { try checkS8A1(suite: suite) }
                        if test == "s8a2" { try await checkS8A2(suite: suite, desktop: desktop) }
                        if test == "s8a3" { try await checkS8A3(suite: suite, desktop: desktop) }
                        if test == "s8a" { try await checkS8A(suite: suite, desktop: desktop) }
                        if test == "s8b1" { try await checkS8B1(suite: suite) }
                        if test == "s8b2" { try await checkS8B2(suite: suite) }
                        if test == "s8b3" { try await checkS8B3() }
                        if test == "s8b" { try await checkS8B(suite: suite, desktop: desktop) }
                        if test == "s8c1" { try await checkS8C1(suite: suite) }
                        if test == "s8c2" { try await checkS8C2(suite: suite) }
                        if test == "s8c3" { try await checkS8C3() }
                        if test == "s8c" || test == "s8" {
                            try await checkS8C1(suite: suite)
                            try await checkS8C2(suite: suite)
                            try await checkS8C3()
                        }
                        if test == "s8" {
                            try await checkS8A(suite: suite, desktop: desktop)
                            try await checkS8B(suite: suite, desktop: desktop)
                            try checkS7C(suite: suite, desktop: desktop)
                        }
                        if test == "s7a" { try await checkS7A(suite: suite) }
                        if test == "s7b" { try await checkS7B(suite: suite) }
                        if test == "s7c" { try checkS7C(suite: suite) }
                        if test == "s7" {
                            if desktop { try await checkS6(suite: suite, desktop: true) }
                            try await checkS7A(suite: suite)
                            try await checkS7B(suite: suite)
                            try checkS7C(suite: suite, desktop: desktop)
                        }
                        if test == "s6" { try await checkS6(suite: suite, desktop: desktop) }
                        if test == "s6c" { try await checkS6C(suite: suite, desktop: desktop) }
                        if test == "s6b" { try await checkS6B(suite: suite) }
                        if test == "s6a" { try await checkS6A(suite: suite) }
                        if test == "s5a" || test == "s5" { try await checkS5A(suite: suite) }
                        if test == "s5b" || test == "s5" { try checkS5B() }
                        if test == "s5c" || test == "s5" { try checkS5C() }
                        if test == "s5" && desktop { try await checkS5Desktop() }
                        if test == "s3b" { try await checkS3B(suite: suite, desktop: desktop) }
                        if test == "s4a" { try await checkS4A(suite: suite, desktop: desktop) }
                        if test == "s4b" { try await checkS4B(suite: suite, desktop: desktop) }
                        if test == "s4c" { try await checkS4C(suite: suite, desktop: desktop) }
                        if test == "s4d" { try await checkS4DDesktop(suite: suite) }
                        if test == "s3c" { try await checkS3C(suite: suite, desktop: desktop) }
                        print("\(test.uppercased())_\(desktop ? "DESKTOP" : "SELF_TEST")_OK")
                        exit(0)
                    } catch {
                        print("\(test.uppercased()) failed: \(error)")
                        exit(1)
                    }
                }
                app.run()
            }
            if test == "s3a" {
                if args.contains("--desktop") {
                    Task {
                        do {
                            try await checkS3ADesktop(suite: suite)
                            print("S3A_DESKTOP_OK")
                            exit(0)
                        } catch {
                            print("S3A desktop failed: \(error)")
                            exit(1)
                        }
                    }
                    app.run()
                }
                try checkS3A(suite: suite)
                print("S3A_SELF_TEST_OK")
                exit(0)
            }
            if ["s2a", "s2b", "s2c", "s2d"].contains(test) {
                if args.contains("--desktop") {
                    Task {
                        do {
                            if test == "s2a" { try await checkAnnotationDesktop(suite: suite) }
                            if test == "s2b" { try await checkS2BDesktop(suite: suite) }
                            if test == "s2c" { try await checkS2CDesktop(suite: suite) }
                            if test == "s2d" { try await checkS2DDesktop(suite: suite) }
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
                if test == "s2d" { try checkS2D(suite: suite) }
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
}
#endif
