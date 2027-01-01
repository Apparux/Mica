#if MICA_SELF_TEST
import AppKit
import AVFoundation
import Carbon
import MicaCore

@MainActor func checkS9A1() throws {
    let release = AppBundle.bundleURL.deletingLastPathComponent().deletingLastPathComponent()
        .appendingPathComponent("Mica.app/Contents")
    for path in ["Info.plist", "XPCServices/io.github.dark-hxx.Mica.OCRService.xpc/Contents/Info.plist"] {
        let data = try Data(contentsOf: release.appendingPathComponent(path))
        let info = try PropertyListSerialization.propertyList(from: data, format: nil) as! [String: Any]
        let environment = info["LSEnvironment"] as? [String: String]
        try requireAnnotation(environment?["MallocLargeCache"] == "0", path)
    }
    for lang in L10n.languages {
        let folder = release.appendingPathComponent("Resources/\(lang).lproj")
        let data = try Data(contentsOf: folder.appendingPathComponent("InfoPlist.strings"))
        let table = try PropertyListSerialization.propertyList(from: data, format: nil) as! [String: String]
        let localized = Bundle(url: folder)!
        for (key, source) in [("NSMicrophoneUsageDescription", "MAC_PLIST_MIC_USAGE"),
                              ("NSLocalNetworkUsageDescription", "MAC_PLIST_LOCAL_NET_USAGE")] {
            let value = localized.localizedString(forKey: source, value: nil, table: nil)
            try requireAnnotation(!value.isEmpty && value != source && table[key] == value, "\(lang) \(key)")
        }
    }
    let binary = try Data(contentsOf: release.appendingPathComponent("MacOS/Mica"))
    for marker in ["SelfTests", "SELF_TEST_OK", "DESKTOP_OK", "--self-test", "--measure-s", "measureEditing", "checkS9A"] {
        try requireAnnotation(binary.range(of: Data(marker.utf8)) == nil, "Release leaked \(marker)")
    }
    print("S9A1 release MallocLargeCache=0 main+XPC languages=8 privacy=16 markers=0")
}

@MainActor func checkS9A2() async throws {
    let original = AppConfig.shared.lang
    let guide = PermissionGuideWindowController {}
    defer {
        guide.close()
        PermissionState.simulated = nil
        AppConfig.shared.lang = original
    }
    try requireAnnotation(!PermissionState.isAppReplaced, "launch stat identity")
    var issues = [String]()
    for lang in L10n.languages {
        AppConfig.shared.lang = lang
        for mask in 0..<8 {
            PermissionState.simulated = (mask & 1 != 0, mask & 2 != 0, mask & 4 != 0 ? .authorized : .denied, false, false)
            guide.refresh()
            for (index, row) in guide.rows.enumerated() {
                let off = index == 2 ? "MAC_PERM_REFUSED" : "MAC_PERM_OFF"
                let key = mask & (1 << index) != 0 ? "MAC_PERM_STATUS_OK" : off
                try requireAnnotation(row.status.stringValue == L10n.tr(key) && row.action.isEnabled &&
                                      row.action.accessibilityLabel()?.contains(row.heading.stringValue) == true &&
                                      row.action.nextKeyView != nil, "permission row \(lang) \(mask) \(index)")
            }
            checkS7LocalizedView(guide.window!.contentView!, path: "\(lang)/permissions/\(mask)", issues: &issues)
        }
        for replaced in [true, false] {
            PermissionState.simulated = (true, true, .notDetermined, !replaced, replaced)
            guide.refresh()
            try requireAnnotation(!guide.warning.isHidden &&
                guide.warning.stringValue == L10n.tr(replaced ? "MAC_PERM_CHANGED" : "MAC_PERM_TEMP") &&
                guide.rows.allSatisfy { !$0.action.isEnabled }, "deployment state \(lang)")
            checkS7LocalizedView(guide.window!.contentView!, path: "\(lang)/install", issues: &issues)
        }
        for kind in GuidePermission.allCases {
            let panel = PermissionDockPanel(kind) {}
            checkS7LocalizedView(panel.contentView!, path: "\(lang)/dock/\(kind)", issues: &issues)
            panel.testStart()
            try requireAnnotation(panel.polling, "dock poll")
            panel.close()
            try requireAnnotation(!panel.polling, "dock close")
        }
    }
    try requireAnnotation(issues.isEmpty, issues.prefix(8).joined(separator: "\n"))
    let visible = CGRect(x: -1440, y: 25, width: 1440, height: 850)
    let size = CGSize(width: 200, height: 210)
    for (x, expected) in [(-1280, -550), (-760, -970)] {
        let settings = CGRect(x: x, y: 100, width: 720, height: 700)
        let pt = PermissionDockPanel.origin(settings: settings, visible: visible, size: size)
        try requireAnnotation(pt.x == CGFloat(expected) && visible.contains(CGRect(origin: pt, size: size)), "dock side")
    }
    let narrow = PermissionDockPanel.origin(settings: visible, visible: visible, size: size)
    try requireAnnotation(narrow.x == visible.minX, "narrow sidebar")
    var refreshed = 0
    let panel = PermissionDockPanel(.screen) { refreshed += 1 }
    panel.testStart()
    panel.testComplete()
    try requireAnnotation(panel.polling && refreshed == 1, "green success state")
    try await Task.sleep(for: .seconds(1))
    try requireAnnotation(!panel.polling, "automatic timer release")
    var releasingGuide: PermissionGuideWindowController? = PermissionGuideWindowController {}
    releasingGuide?.testShowDock(.screen)
    guard let releasingDock = releasingGuide?.testDock else { throw AnnotationFailure(check: "permission dock created") }
    releasingDock.testStart()
    try requireAnnotation(releasingDock.polling, "guide dock timer started")
    releasingGuide?.close()
    releasingGuide = nil
    try requireAnnotation(!releasingDock.polling && !releasingDock.isVisible, "guide release closes dock timer")
    let closingGuide = PermissionGuideWindowController {}
    closingGuide.testShowDock(.screen)
    guard let closingDock = closingGuide.testDock else { throw AnnotationFailure(check: "closing dock created") }
    closingDock.testStart()
    closingDock.testComplete()
    try await Task.sleep(for: .seconds(1))
    try requireAnnotation(closingGuide.testDockIsNil && !closingDock.polling, "dock close clears controller")
    print("S9A2 languages=8 permission_states=64 deployment=16 dock_layouts=24 sides=right,left,sidebar timers=0")
}

@MainActor private func checkSelectionRecall() throws {
    let layer = Int(CGWindowLevelForKey(.dockWindow))
    for screen in NSScreen.screens {
        let bounds = CGDisplayBounds(screen.displayID)
        try requireAnnotation(ScreenCapturer.isDockSurface(owner: "Dock", layer: layer, rect: bounds) &&
            !ScreenCapturer.isDockSurface(owner: "Finder", layer: layer, rect: bounds) &&
            !ScreenCapturer.isDockSurface(owner: "Dock", layer: 1, rect: bounds) &&
            !ScreenCapturer.isDockSurface(owner: "Dock", layer: layer, rect: bounds.insetBy(dx: 10, dy: 10)), "Dock surface")
    }
    let session = OverlaySessionController()
    session.makeEditor = { AnnotationSession(baseImg: $0, colorSpace: $1, scale: $2, annotations: [],
                                              isPictureMode: false, toolbarSnapshot: $3) }
    let window = NSWindow()
    window.isReleasedWhenClosed = false
    defer { session.teardown(); window.close() }
    let area = CGRect(x: 0, y: 0, width: 960, height: 600)
    let image = MicaSurface.makeCGImage(from: OwnedImg(width: 960, height: 600)!,
                                        colorSpace: CGColorSpace(name: CGColorSpace.sRGB)!)!
    func begin(_ desktop: CGRect) {
        session.begin(geometry: DisplayGeometry(primaryHeight: area.height), desktop: desktop, mode: .selection)
        session.present(DisplaySnapshot(displayID: 1, appKitFrame: area.offsetBy(dx: -12000, dy: -12000),
            quartzFrame: area, safeTopInset: 0, scale: 1, colorSpace: .sRGB, cgImage: image))
    }
    let saved = CGRect(x: 110, y: 80, width: 720, height: 415)
    begin(area)
    try requireAnnotation(!session.keyDown(qualityKey(window, kVK_ANSI_R)) &&
                          session.keyDown(qualityKey(window, kVK_ANSI_A, .command)), "empty recall")
    session.editor?.onAction?(.selection(.set(saved)))
    session.onSave = { _, _ in true }
    session.performOnSelection(.save)
    try requireAnnotation(session.editor == nil, "confirmed selection")
    begin(area)
    session.onSave = { _, _ in false }
    _ = session.keyDown(qualityKey(window, kVK_ANSI_A, .command))
    session.performOnSelection(.save)
    try requireAnnotation(session.editor != nil, "cancel save")
    let desktop = area.insetBy(dx: 150, dy: 100)
    begin(desktop)
    _ = session.keyDown(qualityKey(window, kVK_ANSI_R, .option))
    try requireAnnotation(session.editor == nil && session.keyDown(qualityKey(window, kVK_ANSI_R)), "plain R")
    guard let editor = session.editor as? AnnotationSession else { throw AnnotationFailure(check: "restore editor") }
    try requireAnnotation(editor.history.selection == saved.intersection(desktop), "clipped previous selection")
    editor.selectTool(T_RECT)
    for cancel in [true, false] {
        editor.onAction?(.sample)
        func mouse(_ type: NSEvent.EventType) -> NSEvent {
            NSEvent.mouseEvent(with: type, location: CGPoint(x: 300, y: 300), modifierFlags: [], timestamp: 0,
                windowNumber: 0, context: nil, eventNumber: 0, clickCount: 1, pressure: 1)!
        }
        session.down(mouse(.leftMouseDown))
        try requireAnnotation(session.isSampling && editor.toolbar.isHidden &&
                              editor.toolbar.properties?.isHiddenOrHasHiddenAncestor == true, "hide sampling controls")
        if cancel { session.escape() }
        if !cancel { session.up(mouse(.leftMouseUp)) }
        try requireAnnotation(!session.isSampling && !editor.toolbar.isHidden &&
                              editor.toolbar.properties?.isHiddenOrHasHiddenAncestor == false, "restore sampling controls")
    }
    print("S9A3 Dock displays=\(NSScreen.screens.count) recall=confirmed,clipped sampler=cancel,release")
}

@MainActor private func checkTopRow() throws {
    for rules in ["editor | !Editor.app", " !EDITOR.EXE | editor "] {
        try requireAnnotation(GlobalHotkeyManager.matches(rules, name: "Editor", executable: nil, bundle: nil) == .keep,
                              "exception priority")
    }
    func media(_ code: Int, _ value: Int) -> NSEvent {
        NSEvent.otherEvent(with: .systemDefined, location: .zero, modifierFlags: [], timestamp: 0, windowNumber: 0,
                           context: nil, subtype: 8, data1: code << 16 | value, data2: -1)!
    }
    let window = NSWindow()
    window.isReleasedWhenClosed = false
    defer { window.close() }
    for (index, code) in [kVK_F1, kVK_F2, kVK_F3, kVK_F4].enumerated() {
        let raw = [3, 2, 160, 131][index]
        let press = media(raw, 0xa00)
        let key = HotkeyBinding.topRow(press)!
        let binding = HotkeyBinding(event: press, topRowCode: key.code)
        try requireAnnotation(key.code == UInt32(code) && key.down && !key.repeated &&
            HotkeyBinding.topRow(media(raw, 0xb00))?.down == false &&
            HotkeyBinding.topRow(media(raw, 0xa01))?.repeated == true &&
            HotkeyBinding.topRow(qualityKey(window, code))?.code == key.code && binding?.isTopRow == true &&
            binding?.iniString == "F\(index + 1)", "media F\(index + 1)")
    }
    try requireAnnotation(HotkeyBinding.topRow(media(0, 0xa00)) == nil && HotkeyBinding("Cmd+F1")?.isTopRow == false,
                          "ignore volume and modified binding")
    let config = AppConfig.shared
    let app = NSRunningApplication.current
    let id = app.bundleIdentifier!
    config[.record] = "Cmd+Ctrl+Alt+Shift+7"
    config.blockFullscreen = true
    let manager = GlobalHotkeyManager()
    defer { manager.isTemporarilyDisabled = true }
    var presses = 0
    manager.onTrigger = { if $0 == .record { presses += 1 } }
    for rule in [id, "!\(id)|\(id)"] {
        config.blockApps = rule
        NSWorkspace.shared.notificationCenter.post(name: NSWorkspace.didActivateApplicationNotification,
            object: NSWorkspace.shared, userInfo: [NSWorkspace.applicationUserInfoKey: app])
        manager.trigger(.record, fullscreen: true)
        try requireAnnotation(manager.status[.record] == (rule == id ? .unset : .registered), "fullscreen exception")
    }
    try requireAnnotation(presses == 1 && manager.canStopRecording, "fullscreen routing")
    config.blockApps = ""
    NSWorkspace.shared.notificationCenter.post(name: NSWorkspace.activeSpaceDidChangeNotification, object: NSWorkspace.shared)
    manager.trigger(.record, fullscreen: true)
    try requireAnnotation(presses == 1, "Space reevaluation")
    config.blockFullscreen = false
    let trusted = PermissionState.accessibilityGranted
    config[.record] = "F4"
    try requireAnnotation(manager.hasTopRowTap == trusted, "AX tap registration")
    config[.record] = "none"
    try requireAnnotation(!manager.hasTopRowTap, "unbound tap release")
    config[.record] = "F1"
    PermissionState.simulated = (true, false, .denied, false, false)
    manager.testRecoverTap()
    PermissionState.simulated = nil
    try requireAnnotation(!manager.hasTopRowTap, "AX revocation and tap release")
    manager.registerHotkeys()
    manager.isTemporarilyDisabled = true
    try requireAnnotation(!manager.canStopRecording && !manager.hasTopRowTap, "disabled hotkeys")

    config[.record] = "none"
    config[.pinThrough] = "F3"
    config.blockApps = id
    config.blockFullscreen = false
    manager.hasClickThroughPins = { true }
    manager.isTemporarilyDisabled = false
    var pinTriggers = 0
    manager.onTrigger = { if $0 == .pinThrough { pinTriggers += 1 } }
    manager.testApplyRegistrations(excluding: true)
    try requireAnnotation(manager.hasTopRowTap == PermissionState.accessibilityGranted &&
                          manager.status[.pinThrough] == .registered, "blocked pin F3 tap registration")
    manager.trigger(.pinThrough, fullscreen: true)
    config.blockApps = ""
    config.blockFullscreen = true
    manager.testApplyRegistrations(excluding: true)
    manager.trigger(.pinThrough, fullscreen: true)
    try requireAnnotation(manager.hasTopRowTap == PermissionState.accessibilityGranted &&
                          manager.status[.pinThrough] == .registered && pinTriggers == 2,
                          "fullscreen-yield pin F3 registration and trigger")
    manager.hasClickThroughPins = { false }
    manager.pinsChanged()
    try requireAnnotation(!manager.hasTopRowTap && manager.status[.pinThrough] == .unset,
                          "release pin F3 tap after last through pin")
    manager.hasClickThroughPins = { true }
    config.blockFullscreen = false

    let recording = HotkeyRecorderControl(label: "record hotkey") { _ in true }
    window.contentView = NSView(frame: CGRect(x: 0, y: 0, width: 240, height: 90))
    window.contentView?.addSubview(recording)
    var recordingState = false
    recording.onRecording = { recordingState = $0 }
    PermissionState.simulated = (true, false, .denied, false, false)
    recording.testBeginRecording()
    try requireAnnotation(recordingState && !recording.hasTopRowTap, "recorder without AX has no tap")
    recording.testEndRecording()
    try requireAnnotation(!recording.hasTopRowTap, "recorder tap cleared after stop")
    PermissionState.simulated = nil
    if trusted {
        recording.testBeginRecording()
        try requireAnnotation(recording.hasTopRowTap, "recorder AX tap active")
        recording.testEndRecording()
        try requireAnnotation(!recording.hasTopRowTap, "recorder AX tap released")
    }
    print("S9A3 exceptions=priority,fullscreen,Space F1-F4=media,function,repeat,release AX=\(PermissionState.accessibilityGranted)")
}

@MainActor private func checkRecordFrameChrome(_ request: RecordRequest) throws {
    let panel = RecordFramePanel(request)
    defer { panel.close() }
    let size = panel.frame.size
    let points = [CGPoint(x: -10, y: size.height / 2), CGPoint(x: size.width + 10, y: size.height / 2),
                  CGPoint(x: size.width / 2, y: -10), CGPoint(x: size.width / 2, y: size.height + 10)]
    for local in points {
        try requireAnnotation(panel.testEdges(at: local).isEmpty, "outside frame edge classification \(local)")
        let point = panel.convertPoint(toScreen: local)
        let converted = panel.testLocalPoint(point)
        try requireAnnotation(abs(converted.x - local.x) < 0.1 && abs(converted.y - local.y) < 0.1,
                              "outside frame screen conversion \(local) to \(converted)")
        panel.beginDrag(at: point, flags: [])
        panel.drag(to: point.applying(CGAffineTransform(translationX: 12, y: 12)))
        try requireAnnotation(panel.testRequest.pixels == request.pixels,
                              "outside frame extension drag at \(local) -> \(panel.testRequest.pixels)")
    }
    let center = CGPoint(x: size.width / 2, y: size.height / 2)
    let border = CGPoint(x: 1, y: size.height / 2)
    let pausedGap = CGPoint(x: 15, y: 7)
    for state in [RecordSessionState.recording, .paused] {
        try requireAnnotation(panel.testAlpha(at: border, state: state) > 0.0, "live 14pt frame hit band \(state)")
        try requireAnnotation(panel.testAlpha(at: center, state: state) == 0.0, "live frame center transparent \(state)")
    }
    try requireAnnotation(panel.testAlpha(at: pausedGap, state: .paused) > 0.0, "paused dashed gap hit band")
    print("S9A frame bounds=4-outside-lines live_hit_band=14pt paused_gap=alpha center=transparent")
}

@MainActor func checkS9A3(suite: String, desktop: Bool) async throws {
    let defaults = AppConfig.shared.defaults
    let saved = defaults.persistentDomain(forName: suite)
    let board = NSPasteboard.withUniqueName()
    let dir = FileManager.default.temporaryDirectory.appendingPathComponent(UUID().uuidString)
    try FileManager.default.createDirectory(at: dir, withIntermediateDirectories: false)
    defer {
        RecordToastPanel.current?.close()
        board.releaseGlobally()
        defaults.setPersistentDomain(saved ?? [:], forName: suite)
        try? FileManager.default.removeItem(at: dir)
    }
    try checkSelectionRecall()
    try checkTopRow()
    try requireAnnotation(defaults.object(forKey: "rec_hide_bar") == nil, "lazy bar setting")
    RecordConfig.current = RecordConfig(directory: dir.path, countdown: 0, hideBar: true)
    let initial = try recordingRequest(.mp4)
    let fixture = try recordFrame()
    try checkRecordFrameChrome(initial)
    var available = true
    var result: RecordResult?
    let callbacks = RecordSessionCallbacks(pasteboard: board, onState: { _ in }, onEnd: { result = $0 },
        showMessage: { print($0) }, canStopExternally: { available })
    let controller = RecordSessionController(request: initial, callbacks: callbacks) { engine in
        if desktop { return try await engine.start() }
        engine.video.sync { engine.receive(fixture, at: RecordCaptureEngine.now) }
    }
    controller.start()
    let frame = controller.frame
    let center = CGPoint(x: frame.frame.midX, y: frame.frame.midY)
    let offset = CGPoint(x: center.x + 20, y: center.y - 10)
    frame.beginDrag(at: center, flags: .option)
    frame.drag(to: offset)
    try requireAnnotation(controller.request.pixels == initial.pixels && controller.isBarVisible, "ready Option passes through")
    frame.beginDrag(at: center, flags: [])
    frame.drag(to: offset)
    let ready = controller.request.sourceRect
    try requireAnnotation(ready == initial.sourceRect.offsetBy(dx: 20, dy: 10), "ready pan")
    controller.perform(.start)
    try await waitRecord("first frame") { controller.engine?.hasFrame == true || controller.ended }
    guard let engine = controller.engine else { throw AnnotationFailure(check: "recording launch") }
    try requireAnnotation(!controller.isBarVisible && engine.currentRequest.sourceRect == ready, "auto hide")
    let grip = CGPoint(x: frame.frame.midX, y: frame.frame.maxY - 7)
    frame.beginDrag(at: grip, flags: [])
    frame.drag(to: .zero)
    try requireAnnotation(controller.request.sourceRect == ready, "live requires Option")
    frame.beginDrag(at: grip, flags: .option)
    for dx in [12, 24, 36] { frame.drag(to: CGPoint(x: grip.x + CGFloat(dx), y: grip.y)) }
    let live = ready.offsetBy(dx: 36, dy: 0)
    try await waitRecord("coalesced pan") { engine.currentRequest.sourceRect == live }
    available = false
    try await waitRecord("restore stop path") { controller.isBarVisible }
    controller.togglePause()
    available = true
    try requireAnnotation(controller.state == .paused && controller.isBarVisible, "paused bar")
    frame.beginDrag(at: CGPoint(x: frame.frame.minX + 7, y: frame.frame.midY), flags: .option)
    frame.drag(to: CGPoint(x: -50000, y: 50000))
    let paused = controller.request
    try requireAnnotation(paused.displayID == initial.displayID && paused.pixels.origin == .zero &&
        paused.pixels.size == initial.pixels.size && engine.currentRequest.sourceRect == live, "clamp and defer")
    engine.testFailNextUpdate = true
    controller.togglePause()
    try await waitRecord("failed resume rollback") { !controller.testIsResuming }
    try requireAnnotation(controller.state == .paused && controller.request.sourceRect == live &&
                          frame.testRequest.sourceRect == live, "failed update restores request and frame")
    frame.beginDrag(at: CGPoint(x: frame.frame.minX + 7, y: frame.frame.midY), flags: .option)
    frame.drag(to: CGPoint(x: -50000, y: 50000))
    let retry = controller.request
    let moved = engine.testPrepareUpdate(retry)
    try requireAnnotation(moved && !engine.hasLatestFrame, "paused move clears old frame before update")
    engine.video.sync { engine.receive(fixture, at: RecordCaptureEngine.now - CMTime(seconds: 1, preferredTimescale: 600)) }
    try requireAnnotation(!engine.hasLatestFrame, "pre-update frame rejected")
    engine.video.sync { engine.receive(fixture, at: RecordCaptureEngine.now) }
    engine.testFinishUpdate(retry, moved: moved, cursor: RecordConfig.current.cursor)
    try requireAnnotation(engine.hasLatestFrame && engine.currentRequest.pixels == retry.pixels,
                          "new frame survives configuration completion")
    controller.togglePause()
    try await waitRecord("resume pan") { controller.state == .recording && engine.currentRequest.pixels == retry.pixels }
    try requireAnnotation(!controller.isBarVisible, "resume hide")
    if desktop {
        try await waitRecord("updated SCStream frame") { engine.capturedWidth == initial.width }
        controller.stop()
        try await waitRecord("save MP4") { controller.ended }
        guard let result else { throw AnnotationFailure(check: "save panned movie") }
        let asset = AVURLAsset(url: result.url)
        guard try await asset.load(.isPlayable), let track = try await asset.loadTracks(withMediaType: .video).first else {
            throw AnnotationFailure(check: "panned playback")
        }
        try requireAnnotation(try await track.load(.naturalSize) == initial.pixels.size, "locked output dimensions")
        print("S9A3 SCStream MP4 playable=\(initial.width)x\(initial.height) bytes=\(result.bytes)")
    }
    if !desktop {
        controller.perform(.discard)
        try await waitRecord("discard MP4") { controller.ended }
    }
    try requireAnnotation(!controller.isFrameVisible && !controller.isBarVisible && controller.keys.isEmpty, "release")
    print("S9A3 pan=ready,live,paused,resume locked_size=1 hide=guarded")
}
#endif
