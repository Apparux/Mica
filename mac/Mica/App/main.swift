import AppKit

let args = CommandLine.arguments

if let index = args.firstIndex(of: "--s0-export") {
    guard index + 2 == args.count else {
        FileHandle.standardError.write(Data("Usage: Mica --s0-export <path>\n".utf8))
        exit(1)
    }
    do {
        try S0AnnotationPreview.exportPNG(to: args[index + 1])
        exit(0)
    } catch {
        FileHandle.standardError.write(Data("Mica: \(error)\n".utf8))
        exit(1)
    }
}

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

MainActor.assumeIsolated {
    let app = NSApplication.shared
    app.setActivationPolicy(.accessory)
    if let index = args.firstIndex(of: "--self-test") {
        guard index + 1 < args.count, args[index + 1] == "s1a", let suite = AppConfig.defaultsSuite else {
            FileHandle.standardError.write(Data("Usage: Mica --defaults-suite <name> --self-test s1a\n".utf8))
            exit(1)
        }
        do {
            try checkS1A(suite: suite)
            print("S1A_SELF_TEST_OK")
            exit(0)
        } catch {
            FileHandle.standardError.write(Data("S1-A failed: \(error)\n".utf8))
            exit(1)
        }
    }
    let delegate = AppDelegate()
    app.delegate = delegate
    withExtendedLifetime(delegate) { app.run() }
}
