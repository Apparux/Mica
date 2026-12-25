import AppKit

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
    pooled.canvas.render(rect: CGRect(x: 40, y: 40, width: 240, height: 160), editing: true,
                         dimensions: "480 × 320", showActions: true, safeTop: 0)
    let visibleOrigin = pooled.canvas.capsuleState.origin
    var distinctCapsules = Set<String>()
    for language in L10n.languages {
        AppConfig.shared.lang = language
        let expectedTitles = ["SC_SAVE", "SC_CANCEL", "SC_COPY"].map(L10n.tr)
        let state = pooled.canvas.capsuleState
        try expect(pooled.canvas.actionTitles == expectedTitles &&
                   !state.isHidden && state.origin == visibleOrigin && state.isAboveMagnifier,
                   "pooled capsule refresh \(language)")
        distinctCapsules.insert(expectedTitles.joined(separator: "|"))
    }
    try expect(distinctCapsules.count == 8, "eight distinct capsule localizations")
    pooled.canvas.clear()
    AppConfig.shared.lang = "en"
    try expect(pooled.canvas.capsuleState.isHidden &&
               pooled.canvas.actionTitles == ["SC_SAVE", "SC_CANCEL", "SC_COPY"].map(L10n.tr),
               "hidden capsule language refresh")
    print("PASS pooled OverlayCanvasView capsule live refresh across 8 languages")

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
        guard index + 1 < args.count, ["s1a", "s1b", "s1c"].contains(args[index + 1]), let suite = AppConfig.defaultsSuite else {
            FileHandle.standardError.write(Data("Usage: Mica --defaults-suite <name> --self-test s1a|s1b|s1c\n".utf8))
            exit(1)
        }
        do {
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
