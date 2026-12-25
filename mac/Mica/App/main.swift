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
        try expect(L10n.tr("M_EXIT") != "M_EXIT" && L10n.format("M_UPDATE_AVAIL", "1.2").contains("1.2") &&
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
    print("PASS Carbon registration, conflict notification, disable and restore")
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
    session.begin(geometry: geometry, desktop: top, copyOnSelect: false)
    try expect(session.hasActiveEscapeHotKey, "session Escape")
    session.suspendEscapeHotKey()
    try expect(!session.hasActiveEscapeHotKey, "modal suspension")
    session.resumeEscapeHotKey()
    try expect(session.hasActiveEscapeHotKey, "modal resume")
    session.teardown()
    try expect(!session.hasActiveEscapeHotKey, "Escape release")
    print("PASS Carbon Escape registration, modal suspension, resume and teardown")
}

MainActor.assumeIsolated {
    let app = NSApplication.shared
    app.setActivationPolicy(.accessory)
    if let index = args.firstIndex(of: "--self-test") {
        guard index + 1 < args.count, ["s1a", "s1b"].contains(args[index + 1]), let suite = AppConfig.defaultsSuite else {
            FileHandle.standardError.write(Data("Usage: Mica --defaults-suite <name> --self-test s1a|s1b\n".utf8))
            exit(1)
        }
        do {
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
