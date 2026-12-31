#if MICA_SELF_TEST
import AppKit
import Carbon
import MicaCore

@MainActor func pressToolbar(_ toolbar: AnnotationToolbarView, _ item: ToolbarItem) throws {
    if let button = toolbar.main.buttons.first(where: { $0.tag == item.tag }) {
        try press(button)
        return
    }
    let menu = toolbar.moreMenu
    let index = menu.indexOfItem(withTag: item.tag)
    try requireAnnotation(index >= 0 && menu.items[index].isEnabled, "missing toolbar item \(item)")
    menu.performActionForItem(at: index)
}

@MainActor func checkSidebar(_ settings: SettingsWindowController) throws {
    let window = settings.window!
    window.layoutIfNeeded()
    let table = settings.sidebar
    try requireAnnotation(table.numberOfRows == 9 && (720...760).contains(window.frame.width) &&
                          (160...180).contains(table.frame.width), "sidebar geometry \(window.frame) \(table.frame)")
    var bottom: CGFloat = 0
    for (index, page) in SettingsWindowController.Tab.allCases.enumerated() {
        guard let cell = table.view(atColumn: 0, row: index, makeIfNecessary: true) as? NSTableCellView,
              let label = cell.textField, cell.imageView?.image != nil else {
            throw AnnotationFailure(check: "sidebar row \(index) \(page)")
        }
        cell.layoutSubtreeIfNeeded()
        let frame = table.rect(ofRow: index)
        let width = max(label.fittingSize.width, ceil((page.label as NSString).size(withAttributes: [.font: label.font!]).width))
        try requireAnnotation(label.stringValue == page.label && page.label != page.rawValue &&
                              label.frame.width + 1 >= width && cell.bounds.contains(label.frame) &&
                              frame.minY >= bottom && table.visibleRect.insetBy(dx: -1, dy: -1).contains(frame),
                              "sidebar \(page.label) needs \(width) \(label.frame) cell=\(cell.bounds) row=\(frame) visible=\(table.visibleRect)")
        bottom = frame.maxY
    }
}

@MainActor private func checkToolbarSnapshot(_ defaults: UserDefaults) throws {
    let standard = ToolbarConfig(defaults: defaults).snapshot()
    try requireAnnotation(standard.main.suffix(4) == [.save, .more, .close, .copy] &&
                          standard.more == [.number, .spotlight, .magnifier, .redo, .ocrcopy, .beautify] &&
                          standard.shortcut(.number) == "⌘9", "default folded layout")
    defaults.set("pen,-rect,ellipse,pen,unknown", forKey: "toolbar_tools")
    defaults.set("pin,save,-copy,-close", forKey: "toolbar_actions")
    defaults.set("pen,spotlight", forKey: "toolbar_tools_more")
    defaults.set("pin,close,copy", forKey: "toolbar_actions_more")
    defaults.set("ellipse=Cmd+1,arrow=none,number=Cmd+J", forKey: "toolbar_tool_keys")
    defaults.set("save=Cmd+2,pin=Cmd+Alt+P,close=Cmd+H,copy=Cmd+K", forKey: "toolbar_action_keys")
    let config = ToolbarConfig(defaults: defaults)
    let snapshot = config.snapshot()
    try requireAnnotation(config.tools.count == 11 && config.tools.prefix(3) == [.pen, .rect, .ellipse] &&
                          !snapshot.main.contains(.rect) && !snapshot.more.contains(.rect) &&
                          snapshot.shortcut(.pen) == "⌘3" && snapshot.shortcut(.line) == "⌘4" &&
                          snapshot.keys[.arrow] == nil && snapshot.shortcut(.save) == "⌘2" &&
                          config.custom[.close] == nil && config.custom[.copy] == nil, "toolbar parse and assignment")
    let picture = config.snapshot(picture: true)
    try requireAnnotation(picture.main.contains(.close) && picture.main.contains(.copy) &&
                          ToolbarItem.pictureOff.isDisjoint(with: picture.main + picture.more) &&
                          picture.tip(.copy) == L10n.tr("PIN_EDIT_DONE"), "picture recovery")
    config.save(to: defaults)
    let reloaded = ToolbarConfig(defaults: defaults)
    try requireAnnotation(defaults.integer(forKey: "toolbar_ver") == 3 && reloaded.tools == config.tools &&
                          reloaded.actions == config.actions && reloaded.disabled == config.disabled &&
                          reloaded.folded == config.folded && reloaded.custom == config.custom, "toolbar round trip")
    let area = CGRect(x: 0, y: 0, width: 960, height: 600)
    let geometry = DisplayGeometry(primaryHeight: area.height)
    let session = OverlaySessionController()
    session.makeEditor = { AnnotationSession(baseImg: $0, colorSpace: $1, scale: $2, annotations: [],
                                              isPictureMode: false, toolbarSnapshot: $3) }
    session.begin(geometry: geometry, desktop: area, mode: .selection)
    defer { session.teardown() }
    ToolbarConfig().save(to: defaults)
    let space = CGColorSpace(name: CGColorSpace.sRGB)!
    let frame = OwnedImg(width: Int(area.width), height: Int(area.height))!
    session.present(DisplaySnapshot(displayID: 1, appKitFrame: area.offsetBy(dx: -12000, dy: -12000),
                                    quartzFrame: area, safeTopInset: 0, scale: 1, colorSpace: .sRGB,
                                    cgImage: MicaSurface.makeCGImage(from: frame, colorSpace: space)!))
    let window = NSWindow()
    window.isReleasedWhenClosed = false
    defer { window.close() }
    try requireAnnotation(session.keyDown(qualityKey(window, kVK_ANSI_A, .command)), "enter editor")
    guard let editor = session.editor as? AnnotationSession else { throw AnnotationFailure(check: "snapshot editor") }
    let toolbar = editor.toolbar
    try requireAnnotation(toolbar.snapshot.main == snapshot.main && toolbar.snapshot.keys == snapshot.keys &&
                          session.keyDown(qualityKey(window, kVK_ANSI_3, .command)) && toolbar.tool == T_PEN,
                          "capture freezes toolbar before selection")
    try requireAnnotation(session.keyDown(qualityKey(window, kVK_ANSI_J, .command)) && toolbar.tool == T_NUMBER &&
                          !session.keyDown(qualityKey(window, kVK_ANSI_S, .command)), "custom tools and previous save key")
    var actions = [String]()
    editor.onAction = { action in
        if case .save = action { actions.append("save") }
        if case .pin = action { actions.append("pin") }
    }
    try pressToolbar(toolbar, .spotlight)
    try requireAnnotation(toolbar.tool == T_SPOT &&
                          toolbar.moreMenu.item(withTag: ToolbarItem.spotlight.tag)?.state == .on, "folded tool")
    try pressToolbar(toolbar, .pin)
    try requireAnnotation(editor.keyDown(qualityKey(window, kVK_ANSI_2, .command)) &&
                          editor.keyDown(qualityKey(window, kVK_ANSI_P, [.option, .command])) &&
                          actions == ["pin", "save", "pin"], "custom actions")
    print("PASS toolbar v3 parse, round trip, frozen capture, menu dispatch, dynamic digits, custom actions and picture mode")
}

@MainActor private func checkAppExclusions() throws {
    let config = AppConfig.shared
    let list = " Xcode.app | Editor.EXE | com.example.test "
    try requireAnnotation(GlobalHotkeyManager.matches(list, name: "XCODE", executable: nil, bundle: nil) &&
                          GlobalHotkeyManager.matches(list, name: nil, executable: "Editor", bundle: nil) &&
                          GlobalHotkeyManager.matches(list, name: nil, executable: nil, bundle: "COM.EXAMPLE.Test") &&
                          !GlobalHotkeyManager.matches(list, name: "EditorTool", executable: nil, bundle: nil),
                          "exclusion identity")
    config[.capture] = "Cmd+Ctrl+Alt+Shift+7"
    config[.pin] = "none"
    config[.pinThrough] = "Cmd+Ctrl+Alt+Shift+8"
    let manager = GlobalHotkeyManager()
    let pins = PinManager { LiveTextSession() }
    defer { manager.isTemporarilyDisabled = true; pins.closeAll() }
    manager.hasClickThroughPins = { pins.hasClickThroughPins }
    pins.onStateChanged = { [weak manager] in manager?.pinsChanged() }
    manager.registerHotkeys()
    try requireAnnotation(manager.status[.capture] == .registered && manager.status[.pinThrough] == .registered,
                          "registered before exclusion")
    let app = NSRunningApplication.current
    config.blockApps = app.bundleIdentifier!
    NSWorkspace.shared.notificationCenter.post(name: NSWorkspace.didActivateApplicationNotification,
        object: NSWorkspace.shared, userInfo: [NSWorkspace.applicationUserInfoKey: app])
    try requireAnnotation(manager.status.values.allSatisfy { $0 == .unset }, "Carbon hotkeys yielded")
    guard let pin = pins.addCapturePin(img: OwnedImg(width: 80, height: 40)!,
        colorSpace: CGColorSpace(name: CGColorSpace.sRGB)!, originScale: 1,
        frame: CGRect(x: 110, y: 110, width: 80, height: 40), makeKey: false) else {
        throw AnnotationFailure(check: "click-through pin")
    }
    pin.enableClickThrough()
    try requireAnnotation(manager.status[.pinThrough] == .registered && manager.status[.capture] == .unset,
                          "exempt click-through recovery")
    manager.onTrigger = { action in if action == .pinThrough { pins.handleThroughHotkey() } }
    manager.trigger(.pinThrough, fullscreen: true)
    try requireAnnotation(!pins.hasClickThroughPins && manager.status[.pinThrough] == .unset, "through recovery disarms")
    config.blockApps = ""
    try requireAnnotation(manager.status[.capture] == .registered, "Carbon hotkeys restored")
    print("PASS application activation, Carbon unregister / restore, pin click-through exemption")
}

@MainActor func checkS8A1(suite: String) throws {
    let config = AppConfig.shared
    let defaults = config.defaults
    let saved = defaults.persistentDomain(forName: suite)
    defaults.removePersistentDomain(forName: suite)
    defer {
        defaults.removePersistentDomain(forName: suite)
        if let saved { defaults.setPersistentDomain(saved, forName: suite) }
        L10n.reload()
    }
    let settings = SettingsWindowController()
    defer { settings.close() }
    settings.present(.general)
    let window = settings.window!
    let sidebar = settings.sidebar
    try checkSidebar(settings)
    sidebar.keyDown(with: qualityKey(window, kVK_DownArrow))
    try requireAnnotation(window.title == SettingsWindowController.Tab.capture.label, "sidebar down")
    sidebar.keyDown(with: qualityKey(window, kVK_UpArrow))
    try requireAnnotation(window.title == SettingsWindowController.Tab.general.label, "sidebar up")
    settings.select(.beautify)
    let grid = (window.contentView as! BeautifySettingsView).swatchGrid
    window.makeFirstResponder(grid)
    grid.keyDown(with: qualityKey(window, kVK_RightArrow))
    var selectedPreset: Int?
    let select = grid.onSelect
    grid.onSelect = { selectedPreset = $0; select?($0) }
    try requireAnnotation(window.performKeyEquivalent(with: qualityKey(window, kVK_ANSI_KeypadEnter)) &&
                          selectedPreset == grid.selectedPreset,
                          "keypad enter reaches swatch")
    settings.select(.hotkeys)
    settings.select(.toolbar)
    guard let page = window.contentView as? ToolbarSettingsView else { throw AnnotationFailure(check: "toolbar page") }
    let keys = defaults.persistentDomain(forName: suite)?.keys.filter { $0.hasPrefix("toolbar_") || $0 == "block_apps" } ?? []
    try requireAnnotation(keys.isEmpty && config.blockApps.isEmpty && page.table.numberOfRows == 22,
                          "lazy toolbar and exclusion settings")
    page.table.keyDown(with: qualityKey(window, kVK_DownArrow, .option))
    let layout = ToolbarConfig(defaults: defaults)
    try requireAnnotation(layout.tools.first == .ellipse && page.preview.arrangedSubviews.first?.tag == Int(T_ELLIPSE),
                          "Option-down previews and saves")
    guard let recorder = page.focusControls.compactMap({ $0 as? HotkeyRecorderControl }).first,
          let placement = page.focusControls.compactMap({ $0 as? NSPopUpButton }).first else {
        throw AnnotationFailure(check: "toolbar placement and shortcut controls")
    }
    try press(recorder)
    NSApp.sendEvent(qualityKey(window, kVK_ANSI_J, [.option, .command]))
    try requireAnnotation(ToolbarConfig(defaults: defaults).custom[.rect] == HotkeyBinding("Cmd+Alt+J"),
                          "shortcut recorder writes binding")
    for (index, location) in ["main", "more", "off"].enumerated() {
        placement.selectItem(at: index)
        try press(placement)
        let snapshot = ToolbarConfig(defaults: defaults).snapshot()
        try requireAnnotation(snapshot.main.contains(.rect) == (index == 0) &&
                              snapshot.more.contains(.rect) == (index == 1), "toolbar placement \(location)")
    }
    for row in [20, 21] {
        page.table.selectRowIndexes(IndexSet(integer: row), byExtendingSelection: false)
        try requireAnnotation(!recorder.isEnabled, "read-only button \(row)")
    }
    page.resetPage()
    try requireAnnotation(ToolbarConfig(defaults: defaults).tools == ToolbarItem.tools &&
                          ToolbarConfig(defaults: defaults).custom.isEmpty, "toolbar reset")
    print("PASS native sidebar, keypad Enter, lazy keys, Option-arrow reorder, recorder, placements and reset")
    settings.close()
    try checkToolbarSnapshot(defaults)
    try checkAppExclusions()
    try checkSettingsAccess()
}
@MainActor func checkS8A2(suite: String, desktop: Bool = false) async throws {
    var geometry = RulerGeom(ax: 0, ay: 0, bx: 3, by: 4, cx: 1, cy: 2, px: 30, py: 40)
    ruler_move(&geometry, 2, 1, 0)
    try requireAnnotation(geometry.ax == 0 && geometry.ay == 0 && geometry.bx == 40 && geometry.by == 40,
                          "shared ruler diagonal snap A=(\(geometry.ax),\(geometry.ay)) B=(\(geometry.bx),\(geometry.by))")
    geometry.cx = 20
    geometry.cy = 30
    geometry.px = 30
    geometry.py = 50
    ruler_move(&geometry, 2, 0, 1)
    try requireAnnotation(geometry.ax == 10 && geometry.ay == 10 && geometry.bx == 30 && geometry.by == 50,
                          "shared ruler centre measurement")
    var label = [UInt16](repeating: 0, count: 96)
    let length = label.withUnsafeMutableBufferPointer {
        ruler_label($0.baseAddress, Int32($0.count), &geometry)
    }
    let readout = String(decoding: label.prefix(Int(length)), as: UTF16.self)
    try requireAnnotation(readout == "20 × 40  44 px  63.4°", "shared ruler measurement \(readout)")
    for scale in [1000, 2000, 3000] {
        let step = ruler_tick_step(Int32(scale), Int32(68 * scale / 1000))
        try requireAnnotation(step >= 50 && step.isMultiple(of: 10), "shared ruler tick \(scale) \(step)")
    }

    let area = CGRect(x: 0, y: 0, width: 640, height: 480)
    let space = CGColorSpace(name: CGColorSpace.sRGB)!
    let base = OwnedImg(width: 640, height: 480)!
    let snapshot = DisplaySnapshot(displayID: 1, appKitFrame: area, quartzFrame: area,
                                   safeTopInset: 0, scale: 1, colorSpace: .sRGB,
                                   cgImage: MicaSurface.makeCGImage(from: base, colorSpace: space)!)
    let overlay = RulerOverlaySession()
    overlay.mount(snapshot, in: OverlayCanvasView(frame: area))
    overlay.handle(qualityKey(NSWindow(), kVK_Escape), at: .zero)
    let down = rulerMouse(.leftMouseDown, CGPoint(x: 20, y: 25))
    overlay.handle(down, at: CGPoint(x: 20, y: 25))
    overlay.handle(rulerMouse(.leftMouseDragged, CGPoint(x: 50, y: 65)), at: CGPoint(x: 50, y: 65))
    try requireAnnotation(overlay.line?.bx == 50 && overlay.line?.by == 65 && overlay.views.count == 1,
                          "frozen-screen ruler drag and lazy backing surface")
    overlay.handle(rulerMouse(.leftMouseUp, CGPoint(x: 50, y: 65)), at: CGPoint(x: 50, y: 65))
    let view = overlay.views.values.first!
    try requireAnnotation(view.label.stringValue == "30 × 40  50 px  53.1°" &&
                          !view.label.isHidden && view.label.accessibilityLabel() == L10n.tr("SC_RULER"),
                          "accessible ruler label")
    overlay.teardown()
    try requireAnnotation(overlay.views.isEmpty && overlay.line == nil,
                          "ruler teardown")

    guard let screen = NSScreen.screens.first else { throw AnnotationFailure(check: "ruler self test requires a display") }
    let before = AppConfig.shared.defaults.persistentDomain(forName: suite)
    let defaults = AppConfig.shared.defaults
    defaults.removePersistentDomain(forName: suite)
    defer {
        if let before { defaults.setPersistentDomain(before, forName: suite) }
        else { defaults.removePersistentDomain(forName: suite) }
    }
    let config = RulerConfig(defaults: defaults)
    let defaultColor = config.crossColor
    try requireAnnotation(defaultColor == 0x00D6F5 &&
                          defaults.persistentDomain(forName: suite)?.keys.contains(where: {
                              ["cross_color", "mac_edge_ruler", "mac_crosshair"].contains($0)
                          }) != true,
                          "lazy ruler defaults")
    config.crossColor = 0x123456
    try requireAnnotation(config.crossColor == 0x123456, "persisted crosshair color")
    config.crossColor = defaultColor

    let delegate = AppDelegate()
    let menu = delegate.statusMenu
    delegate.menuNeedsUpdate(menu)
    let rulerItem = menu.items.first { $0.title == L10n.tr("SC_RULER") }
    let edgeItem = menu.items.first { $0.title == L10n.tr("SC_EDGE_RULER") }
    let crossItem = menu.items.first { $0.title == L10n.tr("SC_EDGE_CROSS") }
    guard let rulerItem, let edgeItem, let crossItem else {
        throw AnnotationFailure(check: "ruler menu labels")
    }
    try requireAnnotation(delegate.edges == nil && delegate.cross == nil &&
                          rulerItem.isEnabled && edgeItem.state == .off && crossItem.state == .off,
                          "ruler menu initial states")
    menu.performActionForItem(at: menu.index(of: edgeItem))
    guard let edge = delegate.edges else { throw AnnotationFailure(check: "edge ruler menu toggle") }
    try requireAnnotation(edge.panels.count == NSScreen.screens.count * 2 &&
                          edge.panels.allSatisfy { $0.ignoresMouseEvents && !$0.canBecomeKey &&
                              $0.collectionBehavior.contains(.fullScreenAuxiliary) &&
                              $0.collectionBehavior.contains(.canJoinAllSpaces) } && edgeItem.state == .on,
                          "transparent all-space edge ruler panels")
    menu.performActionForItem(at: menu.index(of: edgeItem))
    try requireAnnotation(delegate.edges == nil && edge.panels.isEmpty && edgeItem.state == .off,
                          "edge ruler toggle and teardown")
    menu.performActionForItem(at: menu.index(of: crossItem))
    guard let cross = delegate.cross else { throw AnnotationFailure(check: "crosshair menu toggle") }
    cross.follow(CGPoint(x: screen.frame.midX, y: screen.frame.midY))
    try requireAnnotation(cross.lines.count == 2 && cross.monitoring && crossItem.state == .on &&
                          cross.lines.allSatisfy { $0.ignoresMouseEvents && !$0.canBecomeKey &&
                              $0.collectionBehavior.contains(.fullScreenAuxiliary) },
                          "event-driven crosshair panels")
    await cross.inspect(CGPoint(x: screen.frame.midX, y: screen.frame.midY), on: screen, granted: false)
    guard let hud = cross.hud?.contentView as? CrosshairHUD else {
        cross.close()
        throw AnnotationFailure(check: "coordinate-only HUD")
    }
    try requireAnnotation(hud.sample == nil &&
                          hud.readout == "\(Int(screen.frame.width * screen.backingScaleFactor / 2)), \(Int(screen.frame.height * screen.backingScaleFactor / 2))",
                          "no-permission coordinate-only fallback")
    if PermissionState.granted {
        await cross.inspect(CGPoint(x: screen.frame.midX, y: screen.frame.midY), on: screen, granted: true)
        guard let sampled = cross.hud?.contentView as? CrosshairHUD else {
            cross.close()
            throw AnnotationFailure(check: "pixel color HUD")
        }
        try requireAnnotation(sampled.sample != nil && sampled.readout.contains("#"),
                              "ScreenCaptureKit pixel color sample")
    }
    menu.performActionForItem(at: menu.index(of: crossItem))
    try requireAnnotation(delegate.cross == nil && !cross.monitoring && cross.lines.isEmpty &&
                          cross.hud == nil && cross.inspection == nil && crossItem.state == .off,
                          "crosshair cancellation and buffer teardown")

    if desktop { try await checkRulerDesktop(delegate) }
    print("PASS shared ruler geometry, screen pixels, isolated displays, click-through panels, one-shot HUD fallback and teardown")
}

@MainActor func checkS8A3(suite: String, desktop: Bool = false) async throws {
    let defaults = AppConfig.shared.defaults
    let saved = defaults.persistentDomain(forName: suite)
    defaults.removePersistentDomain(forName: suite)
    defer {
        if let saved { defaults.setPersistentDomain(saved, forName: suite) }
        else { defaults.removePersistentDomain(forName: suite) }
    }

    let config = ShelfConfig(defaults: defaults)
    let keys = defaults.persistentDomain(forName: suite)?.keys ?? Dictionary<String, Any>().keys
    try requireAnnotation(config.enabled && !config.autoCapture && config.maximum == 24 &&
                          !keys.contains("shelf_enabled") && !keys.contains("shelf_auto_capture") &&
                          !keys.contains("shelf_max_items"), "lazy shelf defaults")
    try requireAnnotation(AppConfig.shared[.shelfToggle] == "none" && AppConfig.shared[.shelfAdd] == "none",
                          "shelf hotkeys default to none")
    config.maximum = 4
    try requireAnnotation(config.maximum == 5, "shelf minimum clamp")
    config.maximum = 101
    try requireAnnotation(config.maximum == 100, "shelf maximum clamp")
    config.maximum = 5

    let directory = FileManager.default.temporaryDirectory.appendingPathComponent("Mica-S8A-\(UUID().uuidString)")
    defer { try? FileManager.default.removeItem(at: directory) }
    let pixels = OwnedImg(width: 96, height: 48)!
    DrawQueue.sync {
        for y in 0..<48 {
            for x in 0..<96 { pixels.raw.px[y * 96 + x] = 0xff3270d5 }
        }
    }
    let colorSpace = CGColorSpace(name: CGColorSpace.sRGB)!
    let image = MicaSurface.makeCGImage(from: pixels, colorSpace: colorSpace)!
    let firstSaveDirectory = directory.appendingPathComponent("save-one", isDirectory: true)
    let nextSaveDirectory = directory.appendingPathComponent("save-two", isDirectory: true)
    defaults.set(firstSaveDirectory.path, forKey: "save_dir")
    let changingStore = ShelfStore(defaults: defaults, maximum: { config.maximum })
    guard let firstSaved = changingStore.add(image) else { throw AnnotationFailure(check: "initial save directory") }
    defaults.set(nextSaveDirectory.path, forKey: "save_dir")
    guard let nextSaved = changingStore.add(image) else { throw AnnotationFailure(check: "updated save directory") }
    try requireAnnotation(firstSaved.url.deletingLastPathComponent() == firstSaveDirectory.appendingPathComponent("Shelf") &&
                          nextSaved.url.deletingLastPathComponent() == nextSaveDirectory.appendingPathComponent("Shelf") &&
                          FileManager.default.fileExists(atPath: firstSaved.url.path),
                          "new shelf writes follow save directory changes")

    let store = ShelfStore(directory: directory, defaults: defaults, maximum: { config.maximum })
    for _ in 0..<6 {
        try requireAnnotation(store.add(image) != nil, "write real PNG shelf item")
    }
    try requireAnnotation(store.count == 5 && store.items.allSatisfy { FileManager.default.fileExists(atPath: $0.url.path) },
                          "LRU maximum and on-disk PNGs")
    guard let thumbnail = store.thumbnail(for: store.items[0]),
          let cachedThumbnail = store.thumbnail(for: store.items[0]) else {
        throw AnnotationFailure(check: "real PNG thumbnail")
    }
    try requireAnnotation(thumbnail === cachedThumbnail, "thumbnail cache reuse")
    store.releaseThumbnails()
    let clearDirectory = directory.appendingPathComponent("clear", isDirectory: true)
    let clearStore = ShelfStore(directory: clearDirectory, defaults: defaults, maximum: { config.maximum })
    guard let clearedItem = clearStore.add(image) else { throw AnnotationFailure(check: "clear all item") }
    clearStore.clear()
    try requireAnnotation(clearStore.count == 0 && !FileManager.default.fileExists(atPath: clearedItem.url.path),
                          "clear all deletes files immediately")
    let restoredStore = ShelfStore(directory: directory, defaults: defaults, maximum: { config.maximum })
    try requireAnnotation(restoredStore.count == 5 && restoredStore.image(for: restoredStore.items[0])?.size == NSSize(width: 96, height: 48),
                          "disk reload and PNG decoding")
    let removed = restoredStore.items.last!
    restoredStore.remove(removed, after: 30)
    try requireAnnotation(restoredStore.count == 4 && FileManager.default.fileExists(atPath: removed.url.path),
                          "drag grace period preserves file")
    restoredStore.remove(removed)
    try await Task.sleep(for: .milliseconds(40))
    try requireAnnotation(!FileManager.default.fileExists(atPath: removed.url.path), "cancelable delayed deletion")

    guard !NSScreen.screens.isEmpty else { throw AnnotationFailure(check: "shelf test requires a display") }
    var busy = false
    var fullscreen = false
    let trigger = ShelfEdgeTrigger(enabled: { config.enabled }, itemCount: { restoredStore.count }, busy: { busy },
                                   fullscreen: { fullscreen }, onEnter: { _ in })
    defer { trigger.close() }
    try requireAnnotation(trigger.isActive && trigger.regions.count == NSScreen.screens.count,
                          "one tracking area per available screen")
    config.enabled = false
    trigger.update()
    try requireAnnotation(!trigger.isActive, "trigger removed when shelf is disabled")
    config.enabled = true
    trigger.update()
    try requireAnnotation(trigger.isActive, "trigger restored when shelf is enabled")
    for screen in NSScreen.screens {
        guard let region = trigger.regions.first(where: { $0.intersects(screen.frame) }) else {
            throw AnnotationFailure(check: "missing shelf trigger region for \(screen.localizedName) frame=\(screen.frame) regions=\(trigger.regions)")
        }
        let menuBar = CGRect(x: screen.frame.minX, y: screen.visibleFrame.maxY, width: screen.frame.width,
                             height: screen.frame.maxY - screen.visibleFrame.maxY)
        let auxiliary = [screen.auxiliaryTopLeftArea, screen.auxiliaryTopRightArea].compactMap { $0 }
        try requireAnnotation(screen.visibleFrame.contains(region) && !region.intersects(menuBar) &&
                              !auxiliary.contains(where: { $0.intersects(region) }),
                              "trigger avoids menu bar and notch regions on \(screen.localizedName)")
    }
    busy = true
    trigger.update()
    try requireAnnotation(!trigger.isActive, "trigger removed during active capture")
    busy = false
    fullscreen = true
    trigger.update()
    try requireAnnotation(!trigger.isActive, "trigger removed for fullscreen frontmost app")
    fullscreen = false
    trigger.update()

    config.maximum = 6
    var restored = 0
    var recognized = 0
    let board = NSPasteboard.withUniqueName()
    try MicaSurface.copyToPasteboard(image, pointSize: CGSize(width: 96, height: 48), to: board)
    let shelf = ShelfPanelController(config: config, store: restoredStore, isBusy: { busy },
                                     onPinImage: { restored += $0.width == 96 ? 1 : 0 },
                                     onOCRImage: { recognized += $0.height == 48 ? 1 : 0 })
    defer { shelf.close() }
    try requireAnnotation(shelf.addClipboardImage(from: board) && shelf.itemCount == 5 && shelf.isVisible,
                          "decode clipboard image and reveal shelf panel")
    shelf.restoreItem(restoredStore.items[0])
    shelf.recognizeItem(restoredStore.items[0])
    try requireAnnotation(restored == 1 && recognized == 1, "restore and OCR handoff")
    guard let region = shelf.triggerRegions.first else { throw AnnotationFailure(check: "active shelf trigger region") }
    try requireAnnotation(shelf.dropPin(image, at: CGPoint(x: region.midX, y: region.midY)) && shelf.itemCount == 6,
                          "drop pin onto top-edge shelf")
    config.maximum = 5
    shelf.updateMaximum()
    try requireAnnotation(shelf.itemCount == 5, "maximum change immediately prunes the shelf")
    shelf.toggle()
    try requireAnnotation(!shelf.isVisible, "hide shelf panel")
    if desktop {
        try requireAnnotation(shelf.triggerRegions.count == NSScreen.screens.count,
                              "desktop trigger spans all connected displays")
    }
    print("PASS lazy shelf config, real PNG LRU/reload, cancellable 30 s drag grace, safe event triggers, clipboard, restore, OCR handoff and drag-in")
}

@MainActor func checkS8A(suite: String, desktop: Bool = false) async throws {
    try checkS8A1(suite: suite)
    try await checkS8A2(suite: suite, desktop: desktop)
    try await checkS8A3(suite: suite, desktop: desktop)
    let settings = SettingsWindowController()
    defer { settings.close() }
    _ = try checkSettingsLayout(settings)
    print("PASS 9 preference pages across all eight languages without clipping")
}

@MainActor private func checkRulerDesktop(_ delegate: AppDelegate) async throws {
    try requireAnnotation(PermissionState.granted, "desktop ruler verification needs screen recording permission")
    let coordinator = delegate.coordinator
    delegate.menuNeedsUpdate(delegate.statusMenu)
    let menu = delegate.statusMenu
    guard let item = menu.items.first(where: { $0.title == L10n.tr("SC_RULER") }) else {
        throw AnnotationFailure(check: "desktop ruler menu")
    }
    menu.performActionForItem(at: menu.index(of: item))
    let deadline = ContinuousClock.now + .seconds(20)
    while coordinator.session.ruler == nil ||
          (coordinator.session.ruler as? RulerOverlaySession)?.views.count != NSScreen.screens.count {
        try requireAnnotation(.now < deadline, "desktop ruler capture timed out")
        try await Task.sleep(for: .milliseconds(50))
    }
    guard let ruler = coordinator.session.ruler as? RulerOverlaySession,
          let view = ruler.views.values.first else {
        throw AnnotationFailure(check: "desktop multi-display ruler")
    }
    let point = CGPoint(x: view.snapshot.quartzFrame.midX, y: view.snapshot.quartzFrame.midY)
    ruler.handle(rulerMouse(.leftMouseDown, point), at: point)
    let end = CGPoint(x: point.x + 96, y: point.y + 48)
    ruler.handle(rulerMouse(.leftMouseDragged, end), at: end)
    ruler.handle(rulerMouse(.leftMouseUp, end), at: end)
    let labels = ruler.views.values.filter { !$0.label.isHidden }
    try requireAnnotation(ruler.views.count == NSScreen.screens.count && labels.count == 1 &&
                          ruler.line?.bx == Int32((end.x * view.snapshot.scale).rounded()) &&
                          ruler.line?.by == Int32((end.y * view.snapshot.scale).rounded()),
                          "live multi-display ruler drawing views=\(ruler.views.count) labels=\(labels.count) " +
                          "line=\(String(describing: ruler.line.map { ($0.bx, $0.by) })) expected=\(end)")
    coordinator.session.escape()
    let cleanup = ContinuousClock.now + .seconds(3)
    while coordinator.isOverlayActive {
        try requireAnnotation(.now < cleanup, "desktop ruler capture cancellation")
        try await Task.sleep(for: .milliseconds(50))
    }
    try requireAnnotation(coordinator.session.ruler == nil, "desktop ruler close")
    print("PASS desktop ScreenCaptureKit ruler on all displays, shared pixel geometry and cancellation")
}

@MainActor private func rulerMouse(_ type: NSEvent.EventType, _ point: CGPoint) -> NSEvent {
    NSEvent.mouseEvent(with: type, location: point, modifierFlags: [],
                       timestamp: ProcessInfo.processInfo.systemUptime,
                       windowNumber: 0, context: nil, eventNumber: 1, clickCount: 1, pressure: 1)!
}
#endif
