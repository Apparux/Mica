import AppKit
import Carbon

enum OverlayMode { case selection, copyOnSelect, colorPicker, ruler }

@MainActor final class OverlaySessionController: NSObject {
    private typealias Edges = AnnotationEdges

    private enum Drag {
        case sample
        case select(CGPoint)
        case move(CGPoint, CGRect)
        case resize(CGPoint, CGRect, Edges)
    }

    private var panels = [CGDirectDisplayID: OverlayPanel]()
    private var panelRelease: DispatchWorkItem?
    private var snapshots = [DisplaySnapshot]()
    private var windows = [WindowCandidate]()
    private var geometry: DisplayGeometry!
    private var desktop = CGRect.null
    private var selection: CGRect?
    private var lastSelection: CGRect?
    private var ocrArea: CGRect?
    private var directOcr = false
    private var drag: Drag?
    private var pointer = CGPoint.zero
    private var warpedPosition: CGPoint?
    private var pendingSnap: DispatchWorkItem?
    private var sessionSerial = 0
    var makeRuler: (() -> RulerSessionControlling)!
    private(set) var ruler: RulerSessionControlling?
    private(set) var snapSession: OverlaySnapSession?
    private var mode = OverlayMode.selection
    private(set) var pendingSelectionAction: AnnotationAction?
    private var shiftDown = false
    private var modal = false
    private var escapeHotKeyRef: EventHotKeyRef?
    private var handler: EventHandlerRef?
    private var monitor: Any?
    var hasActiveEscapeHotKey: Bool { escapeHotKeyRef != nil }
    var isDraggingSelection: Bool { drag != nil }
    private var toolbar: ToolbarSnapshot!
    var makeEditor: ((OwnedImg, CGColorSpace, CGFloat, ToolbarSnapshot) -> AnnotationSessionControlling?)?
    var makeReplayEditor: ((OwnedImg, CGColorSpace, CGFloat, ToolbarSnapshot, [OwnedAnno]) -> AnnotationSessionControlling?)?
    private(set) var editor: AnnotationSessionControlling?
    private(set) var isSampling = false
    private var editorOrigin = CGPoint.zero
    private var rightTracking = false
    var onEnd: (() -> Void)?
    var onSelectionOutput: ((CGImage?, String?, CGPoint) -> Void)?
    var pasteboard: NSPasteboard?
    var onSave: ((CGImage, FileNaming) throws -> Bool)?
    var onAutoSave: ((CGImage, FileNaming) -> Void)?
    var onShelfOutput: ((CGImage) -> Void)?
    var onPin: CapturePinHandler?
    var onRecord: ((RecordRequest) -> Void)?
    var onLongCapture: ((ScrollCaptureRequest) -> Void)?
    var makeTranslationCard: (() -> TranslatePictureControlling)?
    private(set) var translationCard: TranslatePictureControlling?
    private var pictureArea: CGRect?
    private var translatedImage: CGImage?
    var makeLiveText: (() -> LiveTextControlling)?
    var showToast: ((String, CGRect) -> Void)?
    private(set) var liveText: LiveTextControlling?
    private var liveArea: CGRect?
    var scanQr: QrScan?
    var makeQrCapsule: QrCapsuleFactory?
    var detectPrivacy: PrivacyDetection?
    private(set) var qrTask: Task<Void, Never>?
    private var codes: [QrDecodedItem]?
    private var capsule: NSView?
    private weak var controlsCanvas: OverlayCanvasView?
    private var privacyTask: Task<Void, Never>?
    private var privacyPending = false
    private var privacySerial = 0
    private var selectingText = false
    private var overText = false
    private let historyStore = OverlayHistoryStore.shared
    private var historyIDs = [UInt64]()
    private var historyPath: String?
    private var historyIndex = -1
    private var historyLoading = false
    private var historyLive: (snapshots: [DisplaySnapshot], selection: CGRect?, origin: CGPoint,
                              editor: AnnotationSessionControlling?)?
    private var replayScene: Data?

#if MICA_SELF_TEST
    var s9bHistoryIndex: Int { historyIndex }
    var s9bSnapshotPixel: UInt32? {
        guard let snapshot = snapshots.first, let copy = MicaSurface.copyToOwnedImg(snapshot.cgImage) else { return nil }
        return copy.img.raw.px.pointee
    }

    func s9bInstallHistoryTest(snapshots: [DisplaySnapshot], selection: CGRect, ids: [UInt64], savePath: String) {
        self.snapshots = snapshots
        self.selection = selection
        historyIDs = ids
        historyPath = savePath
        historyIndex = -1
        geometry = DisplayGeometry(screens: NSScreen.screens)
        desktop = snapshots.reduce(CGRect.null) { $0.union($1.quartzFrame) }
        mode = .selection
        toolbar = ToolbarConfig(defaults: AppConfig.shared.defaults).snapshot()
        for snapshot in snapshots { panel(for: snapshot.displayID).mount(snapshot, session: self) }
        render()
    }
#endif

    func prepare(screens: [NSScreen]) {
        for screen in screens {
            let panel = panel(for: screen.displayID)
            if !panel.isVisible { panel.canvas.prepareDimensions(screen) }
        }
    }

    func begin(geometry: DisplayGeometry, desktop: CGRect, mode: OverlayMode, action: AnnotationAction? = nil) {
        panelRelease?.cancel()
        panelRelease = nil
        if handler != nil || monitor != nil || escapeHotKeyRef != nil || !snapshots.isEmpty {
            resetSession()
        }
        sessionSerial += 1
        self.geometry = geometry
        self.desktop = desktop
        self.mode = mode
        if mode == .selection && AppConfig.shared.captureHistory {
            let serial = sessionSerial
            let path = AppConfig.shared.defaults.string(forKey: "save_dir")!
            historyPath = path
            historyStore.newestIDs(savePath: path) { [weak self] ids in
                guard let self, self.sessionSerial == serial else { return }
                self.historyIDs = ids
            }
        }
        if mode == .ruler { ruler = makeRuler() }
        toolbar = ToolbarConfig(defaults: AppConfig.shared.defaults).snapshot()
        pendingSelectionAction = action
        shiftDown = NSEvent.modifierFlags.contains(.shift)
        pointer = geometry.toQuartz(AppKitPt(point: NSEvent.mouseLocation)).point
        var type = EventTypeSpec(eventClass: OSType(kEventClassKeyboard), eventKind: UInt32(kEventHotKeyPressed))
        let status = InstallEventHandler(GetApplicationEventTarget(), { _, event, context in
            var key = EventHotKeyID()
            let status = GetEventParameter(event, EventParamName(kEventParamDirectObject),
                                           EventParamType(typeEventHotKeyID), nil,
                                           MemoryLayout<EventHotKeyID>.size, nil, &key)
            guard status == noErr, key.signature == 0x4D455343 else { return OSStatus(eventNotHandledErr) }
            let session = Unmanaged<OverlaySessionController>.fromOpaque(context!).takeUnretainedValue()
            MainActor.assumeIsolated { session.escape() }
            return noErr
        }, 1, &type, Unmanaged.passUnretained(self).toOpaque(), &handler)
        if status != noErr { NSLog("Escape handler failed (%d)", status) }
        resumeEscapeHotKey()
        let events: NSEvent.EventTypeMask = [.keyDown, .flagsChanged, .rightMouseDown, .rightMouseDragged, .rightMouseUp]
        monitor = NSEvent.addLocalMonitorForEvents(matching: events) { [weak self] event in
            guard let self else { return event }
            if event.type == .keyDown || event.type == .flagsChanged {
                return self.keyDown(event) ? nil : event
            }
            return self.trackRight(event) ? nil : event
        }
        let center = NSWorkspace.shared.notificationCenter
        for name in [NSWorkspace.didActivateApplicationNotification, NSWorkspace.activeSpaceDidChangeNotification] {
            center.addObserver(self, selector: #selector(focus), name: name, object: nil)
        }
    }

    func suspendEscapeHotKey() {
        if let escapeHotKeyRef { UnregisterEventHotKey(escapeHotKeyRef) }
        escapeHotKeyRef = nil
    }

    func resumeEscapeHotKey() {
        guard !modal, editor?.isEditingText != true, editor?.ocrPanel?.hasFocus != true,
              handler != nil, escapeHotKeyRef == nil else { return }
        let id = EventHotKeyID(signature: 0x4D455343, id: 1)
        let result = RegisterEventHotKey(UInt32(kVK_Escape), 0, id, GetApplicationEventTarget(),
                                         OptionBits(kEventHotKeyExclusive), &escapeHotKeyRef)
        if result != noErr { NSLog("Escape registration failed (%d)", result) }
    }

    private func resetSession() {
        sessionSerial += 1
        suspendEscapeHotKey()
        if modal { NSApp.abortModal() }
        modal = false
        if let handler { RemoveEventHandler(handler) }
        handler = nil
        if let monitor { NSEvent.removeMonitor(monitor) }
        monitor = nil
        NSWorkspace.shared.notificationCenter.removeObserver(self)
        pendingSnap?.cancel()
        pendingSnap = nil
        snapSession?.stop()
        snapSession = nil
        ruler?.teardown()
        ruler = nil
        let hadEditor = editor != nil
        if hadEditor { discardEditor() }
        historyLive?.editor?.teardown()
        historyLive = nil
        historyIDs.removeAll()
        historyPath = nil
        historyIndex = -1
        historyLoading = false
        replayScene = nil
        for panel in panels.values { panel.park() }
        if hadEditor { CATransaction.flush() }
        snapshots.removeAll()
        windows.removeAll()
        pendingSelectionAction = nil
        selection = nil
        drag = nil
        warpedPosition = nil
        NSCursor.arrow.set()
    }

    func teardown() {
        resetSession()
        // Reuse parked panels for consecutive captures, then release their AppKit backing views.
        panelRelease?.cancel()
        let release = DispatchWorkItem { [weak self] in self?.panels.removeAll() }
        panelRelease = release
        DispatchQueue.main.asyncAfter(deadline: .now() + 1, execute: release)
        onEnd?()
    }

    private func panel(for displayID: CGDirectDisplayID) -> OverlayPanel {
        if let panel = panels[displayID] { return panel }
        let panel = OverlayPanel()
        panels[displayID] = panel
        return panel
    }

    func present(_ snapshot: DisplaySnapshot) {
        if snapshots.isEmpty { pointer = geometry.toQuartz(AppKitPt(point: NSEvent.mouseLocation)).point }
        snapshots.removeAll { $0.displayID == snapshot.displayID }
        snapshots.append(snapshot)
        if let selection, snapshot.quartzFrame.intersects(selection) || editor?.hasMarks == true {
            editor?.updateFrozenImage()
            liveArea = nil
            ocrArea = nil
            pictureArea = nil
        }
        let panel = panel(for: snapshot.displayID)
        panel.mount(snapshot, session: self)
        if let ruler {
            ruler.mount(snapshot, in: panel.canvas)
            focus()
            return
        }
        render()
        focus()
        guard mode != .colorPicker else { return }
        if let snapSession {
            snapSession.add(snapshot)
            return
        }
        // ScreenCapturer flushes the cursor panel before returning to the main queue.
        guard pendingSnap == nil else { return }
        let serial = sessionSerial
        let start = DispatchWorkItem { [weak self] in
            guard let self, self.sessionSerial == serial else { return }
            self.pendingSnap = nil
            guard !self.snapshots.isEmpty, self.mode != .ruler, self.snapSession == nil else { return }
            let mode = CaptureDetectMode.current
            let session = OverlaySnapSession(desktop: self.desktop, windows: self.windows, mode: mode,
                                             accessibilityGranted: mode == .elements && PermissionState.accessibilityGranted)
            self.snapSession = session
            session.onUpdate = { [weak self] in
                guard let self, self.selection == nil, self.drag == nil else { return }
                self.render()
            }
            for screen in self.snapshots { session.add(screen) }
            if self.selection == nil { self.render() }
        }
        pendingSnap = start
        DispatchQueue.main.async(execute: start)
    }

    func updateWindows(_ candidates: [WindowCandidate], cursor: NSScreen) {
        windows = candidates
        snapSession?.windows = candidates
        if snapshots.isEmpty {
            // Lay out the cursor panel while ScreenCaptureKit is capturing its display.
            let panel = panel(for: cursor.displayID)
            panel.setFrame(cursor.frame, display: false)
            panel.layoutIfNeeded()
            return
        }
        if ruler == nil && mode != .colorPicker && selection == nil { render() }
    }

    @objc func focus() {
        guard !modal, !snapshots.isEmpty else { return }
        for screen in snapshots { panels[screen.displayID]?.orderFrontRegardless() }
        if editor?.isEditingText == true { return }
        if let panel = editor?.ocrPanel, panel.isVisible {
            if !panel.hasFocus { panel.makeKey() }
            return
        }
        let point = geometry.toQuartz(AppKitPt(point: NSEvent.mouseLocation)).point
        panels[display(at: point).displayID]?.makeKey()
    }

    private func display(at point: CGPoint) -> DisplaySnapshot {
        if let hit = snapshots.first(where: { $0.quartzFrame.contains(point) }) { return hit }
        return snapshots.min {
            DisplayGeometry.distanceSquared(point, $0.quartzFrame) < DisplayGeometry.distanceSquared(point, $1.quartzFrame)
        }!
    }

    func window(at point: CGPoint) -> CGRect? {
        windows.first { $0.quartzBounds.contains(point) }?.quartzBounds
    }

    private var highlight: CGRect {
        if historyIndex >= 0 { return display(at: pointer).quartzFrame }
        if let snapSession { return aligned(snapSession.highlight(at: pointer, on: display(at: pointer))) }
        if let hit = window(at: pointer) {
            return aligned(hit.intersection(desktop))
        }
        return display(at: pointer).quartzFrame
    }

    private func aligned(_ rect: CGRect) -> CGRect {
        let scale = editor?.scale ?? (rect.isEmpty ? display(at: rect.origin).scale : DisplayGeometry.scale(for: rect, in: snapshots))
        let width = min(desktop.width, max(1, (rect.width * scale).rounded()) / scale)
        let height = min(desktop.height, max(1, (rect.height * scale).rounded()) / scale)
        let x = min(max((rect.minX * scale).rounded() / scale, desktop.minX), desktop.maxX - width)
        let y = min(max((rect.minY * scale).rounded() / scale, desktop.minY), desktop.maxY - height)
        let result = CGRect(x: x, y: y, width: width, height: height)
        if snapshots.contains(where: { !$0.quartzFrame.intersection(result).isEmpty }) { return result }
        let nearest = display(at: result.origin).quartzFrame
        return result.offsetBy(dx: min(max(x, nearest.minX), nearest.maxX - width) - x,
                               dy: min(max(y, nearest.minY), nearest.maxY - height) - y)
    }

    private func discardEditor(preserving: Bool = false) {
        translationCard?.close()
        translatedImage = nil
        NotificationCenter.default.removeObserver(self, name: .micaConfigDidChange, object: nil)
        resetCodes()
        controlsCanvas = nil
        privacyPending = false
        stopPrivacy()
        liveText?.cancelScan()
        liveText?.text = nil
        liveText = nil
        liveArea = nil
        selectingText = false
        overText = false
        ocrArea = nil
        if preserving { editor?.suspendForHistory() }
        if !preserving { editor?.teardown() }
        editor = nil
        rightTracking = false
        isSampling = false
        for panel in panels.values { panel.canvas.unmount() }
    }

    private func switchHistory(older: Bool) {
        guard let savePath = historyPath, canSwitchHistory, !historyLoading,
              !snapshots.isEmpty, snapshots.reduce(CGRect.null, { $0.union($1.quartzFrame) }) == desktop else { return }
        let ids = older ? Array(historyIDs.dropFirst(historyIndex + 1)) :
            Array(historyIDs.prefix(max(0, historyIndex)).reversed())
        if ids.isEmpty {
            if !older { restoreLiveHistory() }
            return
        }
        historyLoading = true
        let serial = sessionSerial
        historyStore.load(ids: ids, snapshots: historyLive?.snapshots ?? snapshots, savePath: savePath) { [weak self] replay in
            guard let self, self.sessionSerial == serial else { return }
            self.historyLoading = false
            guard self.canSwitchHistory else { return }
            guard let replay else {
                if !older { self.restoreLiveHistory() }
                return
            }
            let entering = self.historyLive == nil
            if entering {
                self.historyLive = (self.snapshots, self.selection, self.editorOrigin, self.editor)
            }
            self.discardEditor(preserving: entering)
            self.replayScene = replay.scene
            self.historyIndex = self.historyIDs.firstIndex(of: replay.id)!
            self.snapshots = replay.snapshots
            self.selection = replay.selection
            for snapshot in replay.snapshots { self.panels[snapshot.displayID]?.canvas.show(snapshot) }
            self.render(replay: replay)
        }
    }

    private var canSwitchHistory: Bool {
        AppConfig.shared.captureHistory && !modal && !isSampling && drag == nil && !selectingText &&
            editor?.isEditingText != true && editor?.isDrawing != true
    }

    private func restoreLiveHistory() {
        guard let original = historyLive else { return }
        discardEditor()
        snapshots = original.snapshots
        selection = original.selection
        historyLive = nil
        historyIndex = -1
        replayScene = nil
        editor = original.editor
        editorOrigin = original.origin
        if editor != nil { observeEditorConfig() }
        for snapshot in snapshots { panels[snapshot.displayID]?.canvas.show(snapshot) }
        render()
    }

    private func recordCaptureHistory(_ area: CGRect) {
        guard AppConfig.shared.captureHistory else { return }
        let scale = editor?.scale ?? DisplayGeometry.scale(for: area, in: snapshots)
        let layoutScale = snapshots.map(\.scale).max()!
        let annotations = editor?.historyAnnotations(origin: editorOrigin, scale: scale, layoutScale: layoutScale) ?? []
        guard let scene = OverlayHistoryStore.scene(selection: area, scale: scale,
                                                                     annotations: annotations, snapshots: snapshots),
              replayScene != scene else { return }
        historyStore.record(snapshots: snapshots, scene: scene, savePath: AppConfig.shared.defaults.string(forKey: "save_dir")!)
    }

    private func edit(_ rect: CGRect, scale: CGFloat, replay: OverlayHistoryReplay?) {
        guard let crop = MicaSurface.cropSelection(rect, from: snapshots),
              let base = MicaSurface.copyToOwnedImg(crop.image) else {
            teardown()
            NSApp.presentError(CocoaError(.fileReadUnknown))
            return
        }
        let editorScale = replay?.scale ?? scale
        let editor: AnnotationSessionControlling?
        if historyIndex >= 0 {
            let liveOnly: Set<ToolbarItem> = [.long, .rec, .gif]
            let replayToolbar = ToolbarSnapshot(main: toolbar.main.filter { !liveOnly.contains($0) },
                                                more: toolbar.more.filter { !liveOnly.contains($0) },
                                                keys: toolbar.keys.filter { !liveOnly.contains($0.key) },
                                                picture: toolbar.picture)
            let image = editorScale == scale ? base.img : frozen(rect, scale: editorScale, colorSpace: base.colorSpace)
            let offsetX = (rect.minX * editorScale).rounded()
            let offsetY = (rect.minY * editorScale).rounded()
            let layoutScale = snapshots.map(\.scale).max()!
            let saved = replay?.annotations ?? []
            let annotations = saved.compactMap { item -> OwnedAnno? in
                guard let copy = item.clone() else { return nil }
                for index in 0..<Int(copy.raw.npt) {
                    copy.raw.pt[index].x = Int32((CGFloat(copy.raw.pt[index].x) * editorScale / layoutScale - offsetX).rounded())
                    copy.raw.pt[index].y = Int32((CGFloat(copy.raw.pt[index].y) * editorScale / layoutScale - offsetY).rounded())
                }
                return copy
            }
            editor = annotations.count == saved.count
                ? image.flatMap { makeReplayEditor?($0, base.colorSpace, editorScale, replayToolbar, annotations) } : nil
        } else {
            editor = makeEditor?(base.img, base.colorSpace, scale, toolbar)
        }
        guard let editor else {
            teardown()
            NSApp.presentError(CocoaError(.fileReadUnknown))
            return
        }
        self.editor = editor
        observeEditorConfig()
        editor.onTextEditingChanged = { [weak self] editing in
            editing ? self?.suspendEscapeHotKey() : self?.resumeEscapeHotKey()
        }
        editorOrigin = rect.origin
        let space = base.colorSpace
        editor.attach(AnnotationDesktop(initial: rect, bounds: desktop, frozen: { [weak self] area in
            self?.frozen(area, scale: editorScale, colorSpace: space)
        }, windowAt: { [weak self] point in
            guard let self, let clip = self.selection else { return nil }
            if self.historyIndex >= 0 { return nil }
            if let snapSession = self.snapSession { return snapSession.queryRect(at: point, clip: clip) }
            return self.window(at: point)
        }))
        editor.onAction = { [weak self] action in
            guard let self else { return }
            switch action {
            case .save: save()
            case .exit: escape()
            case .copy: copyImage()
            case .pin: pinImage()
            case .ocrPanel: openOcr(direct: false)
            case .ocrCopy: openOcr(direct: true)
            case .translatePicture:
                if let translationCard {
                    translationCard.close()
                    return
                }
                self.translatePicture()
            case .privacy:
                translationCard?.close()
                requestPrivacy()
            case .sample:
                self.editor?.beginSampling()
                isSampling = true
                render()
            case .toolChanged:
                if self.editor?.hasTool == true { translationCard?.close() }
                updateCursor(NSEvent.modifierFlags)
                render()
            case .cursorChanged: updateCursor(NSEvent.modifierFlags)
            case .selection(.longCapture): longCapture()
            case .selection(.record(let format)): record(format)
            case .selection(.set(let area)):
                selection = area
                render()
            case .canvasFailed:
                teardown()
                NSApp.presentError(CocoaError(.fileReadUnknown))
            }
        }
        if let replay, !replay.annotations.isEmpty { editor.updateFrozenImage() }
    }

    private func observeEditorConfig() {
        NotificationCenter.default.addObserver(self, selector: #selector(ocrConfigChanged),
                                               name: .micaConfigDidChange, object: OcrConfig.shared)
    }

    func performOnSelection(_ action: AnnotationAction) {
        guard mode == .selection, !snapshots.isEmpty, !modal, !isSampling,
              drag == nil, !selectingText else { return }
        guard let editor else {
            pendingSelectionAction = action
            return
        }
        guard !editor.isDrawing, editor.commitTextEdit() else { return }
        editor.onAction?(action)
    }

    private func record(_ format: RecordFormat) {
        guard let onRecord, mode == .selection, historyIndex < 0, !selectingText, !isSampling, !modal, drag == nil,
              editor?.isDrawing != true, editor?.isEditingText != true else { return }
        let area = selection ?? highlight
        guard let request = RecordRequest(format: format, selection: area, screens: snapshots, geometry: geometry) else {
            showToast?("MAC_REC_TOO_SMALL", geometry.toAppKit(area))
            return
        }
        lastSelection = area
        teardown()
        onRecord(request)
    }

    private func longCapture() {
        guard let onLongCapture, mode == .selection, historyIndex < 0, !selectingText, !isSampling, !modal, drag == nil,
              editor?.isDrawing != true, editor?.isEditingText != true else { return }
        let area = selection ?? highlight
        guard let request = ScrollCaptureRequest(selection: area, screens: snapshots, windows: windows,
                                                  geometry: geometry, hand: pointer) else {
            showToast?("LONG_TOO_SMALL", geometry.toAppKit(area))
            return
        }
        lastSelection = area
        teardown()
        onLongCapture(request)
    }

    private func openOcr(direct: Bool) {
        guard let editor, let selection else { return }
        if let panel = editor.ocrPanel {
            let toggle = !direct && !directOcr
            panel.close()
            if toggle { return }
        }
        guard let panel = editor.makeOcrPanel?() else { return }
        translationCard?.close()
        lastSelection = selection
        editor.ocrPanel = panel
        panel.onTranslate = { [weak self] _, _, lines, _ in
            guard let self, let editor = self.editor else { return }
            self.translatePicture(lines: editor.hasMarks || editor.isBeautifyEnabled ? nil : lines)
        }
        syncRecognition()
        refreshPointer()
        directOcr = direct
        panel.onFocusChange = { [weak self] focused in
            focused ? self?.suspendEscapeHotKey() : self?.resumeEscapeHotKey()
        }
        panel.onClose = { [weak self] copied in
            guard let self else { return }
            self.editor?.ocrPanel = nil
            self.ocrArea = nil
            if copied {
                self.teardown()
                return
            }
            self.resumeEscapeHotKey()
            guard !self.modal, let area = self.selection else { return }
            let center = CGPoint(x: area.midX, y: area.midY)
            self.panels[self.display(at: center).displayID]?.makeKey()
            self.syncRecognition()
            self.refreshPointer()
        }
        followOcr(selection)
    }

    private func translatePicture(lines: [TranslateOcrLine]? = nil) {
        guard let selection, let card = makeTranslationCard?() else { return }
        editor?.ocrPanel?.close()
        translationCard = card
        card.onDisplay = { [weak self] image in
            guard let self else { return }
            self.translatedImage = image
            for screen in self.snapshots {
                let local = (self.pictureArea ?? .zero).offsetBy(dx: -screen.quartzFrame.minX,
                                                                dy: -screen.quartzFrame.minY)
                self.panels[screen.displayID]?.canvas.showTranslation(image, in: local)
            }
        }
        card.onClose = { [weak self] in
            self?.pictureArea = nil
            self?.translationCard = nil
        }
        syncRecognition()
        followPicture(selection, lines: lines)
    }

    private func followPicture(_ rect: CGRect, lines: [TranslateOcrLine]? = nil) {
        guard let translationCard, pictureArea != rect else { return }
        if drag != nil {
            if pictureArea != nil { translationCard.selectionWillChange() }
            pictureArea = nil
            return
        }
        guard let image = editor?.exportImage() else {
            translationCard.close()
            showToast?("OCR_FAILED", geometry.toAppKit(rect))
            return
        }
        pictureArea = rect
        translationCard.present(image, lines: lines, beside: geometry.toAppKit(rect))
    }

    private func followOcr(_ rect: CGRect) {
        guard let panel = editor?.ocrPanel, rect != ocrArea else { return }
        if drag != nil {
            if ocrArea != nil { panel.suspend() }
            ocrArea = nil
            return
        }
        ocrArea = rect
        let crop = MicaSurface.cropSelection(rect, from: snapshots)
        let source = crop.flatMap { MicaSurface.copyToOwnedImg($0.image) }
        panel.show(source?.img, space: source?.colorSpace ?? CGColorSpaceCreateDeviceRGB(),
                   beside: geometry.toAppKit(rect), pasteboard: pasteboard ?? .general, direct: directOcr)
    }

    private func finishSampling(_ color: UInt32? = nil) {
        drag = nil
        isSampling = false
        editor?.sampled(color)
        render()
    }

    private func frozen(_ area: CGRect, scale: CGFloat, colorSpace: CGColorSpace) -> OwnedImg? {
        let width = Int((area.width * scale).rounded()), height = Int((area.height * scale).rounded())
        if snapshots.contains(where: { $0.isHDR && $0.quartzFrame.intersects(area) }) {
            guard let crop = MicaSurface.cropSelection(area, from: snapshots, at: scale) else { return nil }
            return MicaSurface.copyToOwnedImg(crop.image, in: colorSpace)
        }
        let format = CGBitmapInfo.byteOrder32Little.rawValue | CGImageAlphaInfo.premultipliedFirst.rawValue
        guard let base = OwnedImg(width: width, height: height),
              let context = CGContext(data: base.raw.px, width: width, height: height, bitsPerComponent: 8,
                                      bytesPerRow: width * 4, space: colorSpace, bitmapInfo: format) else { return nil }
        context.setFillColor(CGColor(gray: 0, alpha: 1))
        context.fill(CGRect(x: 0, y: 0, width: width, height: height))
        context.interpolationQuality = .none
        context.setBlendMode(.copy)
        for screen in snapshots where screen.quartzFrame.intersects(area) {
            let part = screen.quartzFrame.intersection(area)
            guard let crop = MicaSurface.cropSelection(part, from: [screen]) else { return nil }
            let clip = screen.pixels(part).rect
            let x = (screen.quartzFrame.minX - area.minX) * scale + clip.minX * scale / screen.scale
            let y = (area.maxY - screen.quartzFrame.minY) * scale - clip.maxY * scale / screen.scale
            context.draw(crop.image, in: CGRect(x: x, y: y, width: crop.pointSize.width * scale,
                                                 height: crop.pointSize.height * scale))
        }
        return base
    }

    private var editorPoint: CGPoint { CGPoint(x: pointer.x - editorOrigin.x, y: pointer.y - editorOrigin.y) }

    @discardableResult
    private func annotate(_ event: NSEvent, edges: Edges = []) -> Bool {
        editor?.handle(event, at: editorPoint, edges: edges) == true
    }

    @objc private func ocrConfigChanged() {
        syncRecognition()
        refreshPointer()
    }

    private var canSelectText: Bool {
        guard let editor else { return false }
        return !editor.hasTool && !editor.hasSelection && !editor.isDrawing && !isSampling &&
            !modal && drag == nil && editor.ocrPanel == nil && translationCard == nil && OcrConfig.shared.captureLiveText
    }

    private func stopPrivacy() {
        privacySerial += 1
        privacyTask?.cancel()
        privacyTask = nil
    }

    private func requestPrivacy() {
        editor?.ocrPanel?.close()
        cancelTextSelection()
        stopPrivacy()
        privacyPending = true
        syncRecognition()
    }

    private func syncPrivacy(_ editor: AnnotationSessionControlling, area: CGRect) {
        guard privacyPending, let detectPrivacy else { return }
        if drag != nil || editor.isDrawing || editor.isEditingText || modal {
            if privacyTask != nil { stopPrivacy() }
            return
        }
        guard privacyTask == nil else { return }
        guard let (image, space) = editor.liveTextSource else {
            privacyPending = false
            showToast?("OCR_FAILED", geometry.toAppKit(area))
            return
        }
        privacySerial += 1
        let serial = privacySerial
        privacyTask = Task { [weak self, weak editor] in
            let masks = try? await detectPrivacy(image, space)
            guard let self, let editor, self.privacySerial == serial else { return }
            self.privacyTask = nil
            self.privacyPending = false
            let key = editor.applyPrivacy(masks)
            self.showToast?(key, self.geometry.toAppKit(area))
        }
    }

    private func resetCodes() {
        qrTask?.cancel()
        qrTask = nil
        codes = nil
        capsule?.removeFromSuperview()
        capsule = nil
    }

    func syncCodes(_ editor: AnnotationSessionControlling, width: Int, height: Int) {
        guard OcrConfig.shared.qrDetect else {
            resetCodes()
            return
        }
        guard !editor.hasTool, !editor.hasSelection, !editor.isDrawing, !isSampling, !modal,
              drag == nil, !selectingText, editor.ocrPanel == nil, translationCard == nil, !privacyPending,
              width >= 24, height >= 24, width * height <= 36_000_000 else {
            qrTask?.cancel()
            qrTask = nil
            capsule?.removeFromSuperview()
            return
        }
        if let capsule { controlsCanvas?.showCapsule(capsule) }
        guard codes == nil, qrTask == nil, let scanQr else { return }
        qrTask = Task(priority: .utility) { [weak self, weak editor] in
            try? await Task.sleep(for: .milliseconds(150))
            guard !Task.isCancelled else { return }
            guard let editor, let source = editor.liveTextSource else {
                self?.qrTask = nil
                return
            }
            let items = await scanQr(source.0)
            guard !Task.isCancelled, let self else { return }
            self.qrTask = nil
            self.codes = items
            guard !items.isEmpty, let makeQrCapsule = self.makeQrCapsule else { return }
            let view = makeQrCapsule(items, self.pasteboard ?? .general, editor.scale) { [weak self] url in
                guard let self else { return }
                self.capsule?.removeFromSuperview()
                self.capsule = nil
                if let url {
                    self.teardown()
                    NSWorkspace.shared.open(url)
                }
            }
            self.capsule = view
            self.controlsCanvas?.showCapsule(view)
        }
    }

    private func syncRecognition() {
        guard let selection, let editor else { return }
        if liveArea != selection {
            resetCodes()
            if privacyTask != nil { stopPrivacy() }
            liveText?.cancelScan()
            liveText = nil
            liveArea = selection
            selectingText = false
            overText = false
            refreshText()
        }
        let selectable = canSelectText
        if !selectable { cancelTextSelection() }
        let smart = editor.usesSmartMarker && !isSampling && !modal && editor.ocrPanel == nil && translationCard == nil
        let width = Int((selection.width * editor.scale).rounded())
        let height = Int((selection.height * editor.scale).rounded())
        syncPrivacy(editor, area: selection)
        syncCodes(editor, width: width, height: height)
        guard selectable || smart, drag == nil, !editor.isDrawing, !editor.hasSelection,
              width >= 8, height >= 8, width * height <= 16_000_000 else {
            liveText?.cancelScan()
            return
        }
        if liveText == nil {
            liveText = makeLiveText?()
            editor.markerText = liveText
        }
        liveText?.scan(after: 180, source: { [weak editor] in editor?.liveTextSource }) { [weak self] in
            self?.refreshPointer()
        }
    }

    private func textPoint(_ rect: CGRect) -> CGPoint {
        let scale = editor!.scale
        return CGPoint(x: (pointer.x - rect.minX) * scale, y: (pointer.y - rect.minY) * scale)
    }

    private func refreshText() {
        guard let selection else { return }
        for screen in snapshots {
            let rect = selection.offsetBy(dx: -screen.quartzFrame.minX, dy: -screen.quartzFrame.minY)
            panels[screen.displayID]?.canvas.showText(liveText, in: rect)
        }
    }

    private func refreshPointer() {
        updateCursor(NSEvent.modifierFlags)
        updateMagnifier()
    }

    @discardableResult
    private func cancelTextSelection() -> Bool {
        guard selectingText || liveText?.hasSelection == true else { return false }
        selectingText = false
        liveText?.clearSelection()
        refreshText()
        refreshPointer()
        return true
    }

    private func trackRight(_ event: NSEvent) -> Bool {
        guard !modal, !isSampling, drag == nil, let editor, let panel = event.window as? OverlayPanel,
              panel.canvas.session === self else { return false }
        pointer = location(event)
        if event.type == .rightMouseDown {
            if cancelTextSelection() { return true }
            guard !editor.isDrawing, panel.canvas.hitTest(event.locationInWindow) === panel.canvas else { return false }
            rightTracking = annotate(event)
            return rightTracking
        }
        guard rightTracking else { return false }
        if editor.isDrawing { annotate(event) }
        if event.type == .rightMouseUp { rightTracking = false }
        return true
    }

    private func updateCursor(_ flags: NSEvent.ModifierFlags) {
        guard let editor, let selection, !isSampling else { return }
        let sides = edges(at: pointer, of: selection)
        overText = selectingText || (sides.isEmpty && canSelectText && !flags.contains(.option) &&
            selection.contains(pointer) && liveText?.hit(textPoint(selection)) == true)
        if overText {
            NSCursor.iBeam.set()
            return
        }
        editor.cursor(at: editorPoint, flags: flags, edges: sides).set()
    }

    private func render(replay: OverlayHistoryReplay? = nil) {
        defer { if !snapshots.isEmpty { updateMagnifier() } }
        if mode == .colorPicker { return }
        if selection == nil && editor != nil { discardEditor() }
        let rect = selection ?? highlight
        let scale = editor?.scale ?? DisplayGeometry.scale(for: rect, in: snapshots)
        let displayScale = replay?.scale ?? scale
        let hdr = snapshots.contains { screen in
            let part = screen.quartzFrame.intersection(rect)
            guard screen.isHDR, !part.isEmpty, let crop = screen.cgImage.cropping(to: screen.pixels(part).rect)
            else { return false }
            return MicaSurface.hasHighlights(crop)
        }
        let dimensions = "\(Int((rect.width * displayScale).rounded())) × \(Int((rect.height * displayScale).rounded()))" + (hdr ? "  HDR" : "")
        let visible = snapshots.filter { !$0.quartzFrame.intersection(rect).isEmpty }
        let start = visible.min {
            DisplayGeometry.distanceSquared(rect.origin, $0.quartzFrame) < DisplayGeometry.distanceSquared(rect.origin, $1.quartzFrame)
        }
        let corner = CGPoint(x: rect.maxX, y: rect.maxY)
        let end = visible.min {
            DisplayGeometry.distanceSquared(corner, $0.quartzFrame) < DisplayGeometry.distanceSquared(corner, $1.quartzFrame)
        }
        let editing = selection != nil && !selecting
        if editing { editor?.setSelection(rect, final: drag == nil) }
        if editing && drag == nil && editor == nil {
            edit(rect, scale: scale, replay: replay)
            if editor == nil { return }
        }
        if editing {
            followOcr(rect)
            followPicture(rect)
        }
        for screen in snapshots {
            let local = rect.offsetBy(dx: -screen.quartzFrame.minX, dy: -screen.quartzFrame.minY)
            let canvas = panel(for: screen.displayID).canvas
            canvas.render(rect: local, editing: editing,
                          dimensions: screen.displayID == start?.displayID ? dimensions : nil,
                          safeTop: screen.safeTopInset)
            if let editor {
                if screen.displayID == end?.displayID { controlsCanvas = canvas }
                canvas.mount(editor, rect: local, controls: screen.displayID == end?.displayID,
                             safeTop: screen.safeTopInset)
                canvas.annotationLayer?.isHidden = isSampling || (hdr && !editor.hasMarks && !editor.isDrawing && !editor.hasSelection)
            }
        }
        if editing {
            syncRecognition()
            if let action = pendingSelectionAction {
                pendingSelectionAction = nil
                performOnSelection(action)
            }
        }
    }

    private func updateMagnifier() {
        let current = display(at: pointer)
        let free = selection.map { drag == nil && edges(at: pointer, of: $0).isEmpty } ?? true
        let visible = isSampling || selecting || (editor?.hasTool != true && editor?.hasSelection != true &&
            free && !overText && liveText?.hasSelection != true)
        for screen in snapshots {
            let local = CGPoint(x: pointer.x - screen.quartzFrame.minX, y: pointer.y - screen.quartzFrame.minY)
            let show = visible && screen.displayID == current.displayID
            panels[screen.displayID]?.canvas.updateMagnifier(at: show ? local : nil)
        }
    }

    private var sampledColor: String? {
        panels[display(at: pointer).displayID]?.canvas.sampledColor
    }

    private func copyColor() {
        guard let sampledColor else { return }
        if let onSelectionOutput {
            onSelectionOutput(nil, sampledColor, pointer)
            return teardown()
        }
        let board = NSPasteboard.general
        board.clearContents()
        board.setString(sampledColor, forType: .string)
        teardown()
    }

    private var selecting: Bool {
        if case .select = drag { return true }
        return false
    }

    private func location(_ event: NSEvent) -> CGPoint {
        let point = event.window?.convertPoint(toScreen: event.locationInWindow) ?? event.locationInWindow
        let location = geometry.toQuartz(AppKitPt(point: point)).point
        if location == warpedPosition { return pointer }
        warpedPosition = nil
        return location
    }

    private func stepCursor(_ delta: CGPoint, fast: Bool) {
        let screen = display(at: pointer)
        let scale = screen.scale
        let step: CGFloat = fast ? 10 : 1
        let x = ((pointer.x * scale).rounded() + step * delta.x) / scale
        let y = ((pointer.y * scale).rounded() + step * delta.y) / scale
        let target = CGPoint(x: x, y: y)
        guard snapshots.contains(where: { $0.quartzFrame.contains(target) }),
              CGWarpMouseCursorPosition(target) == .success else { return }

        // WindowServer truncates the warp to whole points. Keep the physical pixel for the next key or drag.
        pointer = target
        let actual = geometry.toQuartz(AppKitPt(point: NSEvent.mouseLocation)).point
        warpedPosition = actual
        let cursor = NSCursor.crosshair
        let hotSpot = CGPoint(x: cursor.hotSpot.x + actual.x - x, y: cursor.hotSpot.y + actual.y - y)
        NSCursor(image: cursor.image, hotSpot: hotSpot).set()
        render()
    }

    private func edges(at point: CGPoint, of rect: CGRect) -> Edges {
        var result: Edges = []
        let radius: CGFloat = 5
        if (editor?.hasTool == true || editor?.hasMarks == true) && !rect.insetBy(dx: -radius, dy: -radius).contains(point) { return [] }
        if point.x <= min(rect.minX + radius, rect.midX) { result.insert(.left) }
        if point.x >= max(rect.maxX - radius, rect.midX) && !result.contains(.left) { result.insert(.right) }
        if point.y <= min(rect.minY + radius, rect.midY) { result.insert(.top) }
        if point.y >= max(rect.maxY - radius, rect.midY) && !result.contains(.top) { result.insert(.bottom) }
        return result
    }

    func down(_ event: NSEvent) {
        pointer = location(event)
        warpedPosition = nil
        if let ruler { return ruler.handle(event, at: pointer) }
        if mode == .colorPicker {
            updateMagnifier()
            copyColor()
            return
        }
        guard let rect = selection else {
            drag = .select(pointer)
            return
        }
        if isSampling {
            drag = .sample
            updateMagnifier()
            return
        }
        let sides = edges(at: pointer, of: rect)
        if annotate(event, edges: sides) {
            translationCard?.close()
            syncRecognition()
            updateMagnifier()
            return
        }
        if sides.isEmpty, canSelectText, !event.modifierFlags.contains(.option), rect.contains(pointer),
           liveText?.beginSelection(at: textPoint(rect), word: event.clickCount == 2) == true {
            selectingText = event.clickCount != 2
            syncRecognition()
            refreshText()
            updateCursor(event.modifierFlags)
            updateMagnifier()
            return
        }
        if sides.isEmpty && (editor?.hasTool == true || !rect.contains(pointer)) { return }
        if rect.contains(pointer) && event.clickCount == 2 {
            copyImage()
            return
        }
        cancelTextSelection()
        liveText?.cancelScan()
        overText = false
        panels[display(at: pointer).displayID]?.canvas.updateMagnifier(at: nil)
        defer { syncRecognition() }
        if sides.isEmpty {
            drag = .move(pointer, rect)
            NSCursor.closedHand.set()
            return
        }
        let origin = CGPoint(x: min(max(pointer.x, rect.minX), rect.maxX),
                             y: min(max(pointer.y, rect.minY), rect.maxY))
        drag = .resize(rect.insetBy(dx: -5, dy: -5).contains(pointer) ? pointer : origin, rect, sides)
    }

    func move(_ event: NSEvent) {
        pointer = location(event)
        if let ruler { return ruler.handle(event, at: pointer) }
        if selectingText, let selection {
            liveText?.extendSelection(to: textPoint(selection))
            refreshText()
            return
        }
        if editor?.isDrawing == true {
            annotate(event)
            return
        }
        switch drag {
        case .sample:
            updateMagnifier()
            return
        case .select(let origin):
            guard selection != nil || hypot(pointer.x - origin.x, pointer.y - origin.y) > 3 else {
                updateMagnifier()
                return
            }
            selection = aligned(CGRect(x: origin.x, y: origin.y, width: pointer.x - origin.x,
                                       height: pointer.y - origin.y).standardized)
        case .move(let origin, let rect):
            selection = aligned(rect.offsetBy(dx: pointer.x - origin.x, dy: pointer.y - origin.y))
        case .resize(let origin, let rect, let sides):
            let dx = pointer.x - origin.x
            let dy = pointer.y - origin.y
            let left = rect.minX + (sides.contains(.left) ? dx : 0)
            let right = rect.maxX + (sides.contains(.right) ? dx : 0)
            let top = rect.minY + (sides.contains(.top) ? dy : 0)
            let bottom = rect.maxY + (sides.contains(.bottom) ? dy : 0)
            let resized = CGRect(x: left, y: top, width: right - left, height: bottom - top).standardized
            selection = aligned(resized.intersection(desktop))
            edges(at: pointer, of: selection!).cursor.set()
        case nil:
            if warpedPosition != nil { return }
            if selection != nil {
                if AnnotationConfig.shared.quickMark { snapSession?.follow(pointer) }
                updateCursor(event.modifierFlags)
                updateMagnifier()
                return
            }
            NSCursor.crosshair.set()
        }
        render()
    }

    func up(_ event: NSEvent) {
        if case .sample = drag {
            pointer = location(event)
            let screen = display(at: pointer)
            let x = floor((pointer.x - screen.quartzFrame.minX) * screen.scale)
            let y = floor((pointer.y - screen.quartzFrame.minY) * screen.scale)
            let pixel = screen.cgImage.cropping(to: CGRect(x: x, y: y, width: 1, height: 1))
            let color = pixel.flatMap { MicaSurface.copyToOwnedImg($0) }
            finishSampling(color.map { $0.img.raw.px[0] & 0xffffff })
            return
        }
        if let ruler {
            pointer = location(event)
            return ruler.handle(event, at: pointer)
        }
        if selectingText {
            move(event)
            selectingText = false
            syncRecognition()
            updateCursor(event.modifierFlags)
            updateMagnifier()
            return
        }
        if editor?.isDrawing == true {
            pointer = location(event)
            annotate(event)
            syncRecognition()
            updateCursor(event.modifierFlags)
            updateMagnifier()
            return
        }
        guard drag != nil else { return }
        let newSelection = selecting
        move(event)
        if selection == nil { selection = highlight }
        drag = nil
        if newSelection && mode == .copyOnSelect {
            copyImage()
            return
        }
        render()
    }

    func rightClick() {
        if cancelTextSelection() { return }
        if isSampling {
            finishSampling()
            return
        }
        if selection == nil && drag == nil {
            teardown()
            return
        }
        selection = nil
        drag = nil
        warpedPosition = nil
        snapSession?.resetChoice()
        render()
    }

    func scroll(_ event: NSEvent) {
        if editor != nil && !isSampling && !modal {
            pointer = location(event)
            if editor?.isDrawing == false { annotate(event) }
            return
        }
        guard ruler == nil, mode != .colorPicker, selection == nil, drag == nil, event.scrollingDeltaY != 0 else { return }
        guard snapSession?.scroll(event.scrollingDeltaY, precise: event.hasPreciseScrollingDeltas,
                                  momentum: !event.momentumPhase.isEmpty) == true else { return }
        render()
    }

    func keyDown(_ event: NSEvent) -> Bool {
        if let ruler {
            if event.type == .keyDown && event.keyCode == kVK_Escape {
                escape()
                return true
            }
            ruler.handle(event, at: pointer)
            return event.type == .keyDown
        }
        if editor?.ocrPanel?.hasFocus == true || translationCard?.hasFocus == true { return false }
        if let editor, editor.isEditingText && !isSampling {
            if event.type == .flagsChanged { shiftDown = event.modifierFlags.contains(.shift) }
            return event.type == .keyDown && editor.keyDown(event)
        }
        if event.type == .flagsChanged {
            let pressed = event.modifierFlags.contains(.shift)
            defer { shiftDown = pressed }
            if editor?.isDrawing == true {
                annotate(event)
                return false
            }
            if !modal {
                updateCursor(event.modifierFlags)
                if !snapshots.isEmpty { updateMagnifier() }
            }
            if pressed && !shiftDown && !modal && !snapshots.isEmpty && sampledColor != nil {
                AppConfig.shared.colorHex.toggle()
                updateMagnifier()
            }
            return false
        }
        guard !modal, event.type == .keyDown else { return false }
        let code = Int(event.keyCode)
        if mode == .selection && editor?.isEditingText != true && editor?.ocrPanel?.hasFocus != true &&
            event.modifierFlags.intersection([.command, .control, .option, .shift]).isEmpty {
            if code == kVK_ANSI_Comma && !historyIDs.isEmpty { switchHistory(older: true); return true }
            if code == kVK_ANSI_Period && historyLive != nil { switchHistory(older: false); return true }
        }
        if code == kVK_Escape {
            escape()
            return true
        }
        guard !snapshots.isEmpty else { return false }
        if isSampling || editor?.isDrawing == true { return true }
        let control = event.modifierFlags.contains(.control)
        let shift = event.modifierFlags.contains(.shift)
        let enter = code == kVK_Return || code == kVK_ANSI_KeypadEnter
        let plainC = code == kVK_ANSI_C && event.modifierFlags.intersection([.command, .control, .option]).isEmpty
        if plainC || (mode == .colorPicker && enter) {
            copyColor()
            return true
        }
        guard drag == nil else { return false }
        if code == kVK_ANSI_R, selection == nil, mode == .selection || mode == .copyOnSelect,
           event.modifierFlags.intersection([.command, .option, .control, .shift, .function]).isEmpty,
           let lastSelection {
            let area = lastSelection.intersection(desktop)
            guard snapshots.contains(where: { $0.quartzFrame.intersects(area) }) else { return false }
            selection = aligned(area)
            render()
            return true
        }
        if selection == nil, mode != .colorPicker, let item = toolbar.match(event) {
            if event.isARepeat { return true }
            switch item {
            case .rec, .gif:
                record(item == .rec ? .mp4 : .gif)
                return true
            case .long:
                longCapture()
                return true
            case .pin:
                pinImage()
                return true
            default:
                selection = highlight
                render()
            }
        }
        if !shift, !event.modifierFlags.contains(.option), control || event.modifierFlags.contains(.command),
           let liveText, liveText.hasSelection, let selection {
            if code == kVK_ANSI_C {
                let message = liveText.copySelection(to: pasteboard ?? .general)
                showToast?(message, geometry.toAppKit(selection))
                return true
            }
            if code == kVK_ANSI_A {
                selectingText = false
                liveText.selectAll()
                refreshText()
                return true
            }
        }
        if editor?.keyDown(event) == true { return true }
        if control || event.modifierFlags.contains(.command) {
            if mode == .colorPicker { return true }
            if !shift && !event.modifierFlags.contains(.option) {
                switch code {
                case kVK_ANSI_A:
                    selection = display(at: pointer).quartzFrame
                    render()
                    return true
                case kVK_ANSI_R:
                    preciseSize()
                    return true
                case kVK_ANSI_C:
                    copyImage()
                    return true
                default: break
                }
            }
            if event.modifierFlags.contains(.command) { return false }
        }
        if enter {
            copyImage()
            return true
        }
        let delta: CGPoint
        switch code {
        case kVK_LeftArrow, kVK_ANSI_A: delta = CGPoint(x: -1, y: 0)
        case kVK_RightArrow, kVK_ANSI_D: delta = CGPoint(x: 1, y: 0)
        case kVK_UpArrow, kVK_ANSI_W: delta = CGPoint(x: 0, y: -1)
        case kVK_DownArrow, kVK_ANSI_S: delta = CGPoint(x: 0, y: 1)
        default: return false
        }
        guard let rect = selection else {
            stepCursor(delta, fast: shift)
            return true
        }
        let pixel = 1 / (editor?.scale ?? DisplayGeometry.scale(for: rect, in: snapshots))
        if control {
            let amount = shift ? -pixel : pixel
            let x = rect.minX + (delta.x * amount < 0 ? pixel * delta.x : 0)
            let y = rect.minY + (delta.y * amount < 0 ? pixel * delta.y : 0)
            let width = rect.width + abs(delta.x) * amount
            let height = rect.height + abs(delta.y) * amount
            let expanded = CGRect(x: x, y: y, width: width, height: height)
            if width > 0 && height > 0 && desktop.contains(expanded) { selection = aligned(expanded) }
            render()
            return true
        }
        let stride = shift ? 10 * pixel : pixel
        selection = aligned(rect.offsetBy(dx: delta.x * stride, dy: delta.y * stride))
        render()
        return true
    }

    private func beginDialog(hide: Bool = false) {
        modal = true
        translationCard?.setDialogHidden(true)
        syncRecognition()
        editor?.ocrPanel?.close()
        suspendEscapeHotKey()
        NSCursor.arrow.set()
        for screen in snapshots {
            guard let panel = panels[screen.displayID] else { continue }
            panel.level = .floating
            if hide { panel.orderOut(nil) }
        }
        CATransaction.flush()
        NSApp.activate()
    }

    private func endDialog(finish: Bool) {
        modal = false
        for panel in panels.values { panel.level = OverlayPanel.overlayLevel }
        guard monitor != nil else { return }
        if finish {
            teardown()
            return
        }
        resumeEscapeHotKey()
        translationCard?.setDialogHidden(false)
        render()
        focus()
    }

    func escape() {
        guard !modal, isSampling || editor?.isEditingText != true else { return }
        if cancelTextSelection() { return }
        if editor?.isDrawing == true {
            editor?.cancelStroke()
            syncRecognition()
            return
        }
        if isSampling {
            finishSampling()
            return
        }
        if let panel = editor?.ocrPanel {
            panel.close()
            return
        }
        if let translationCard {
            translationCard.close()
            syncRecognition()
            return
        }
        guard selection != nil && !selecting && AppConfig.shared.defaults.bool(forKey: "exit_ask")
        else {
            teardown()
            return
        }
        beginDialog()
        endDialog(finish: OverlayDialogs.confirmExit())
    }

    func preciseSize() {
        let rect = selection ?? highlight
        beginDialog()
        let scale = editor?.scale ?? DisplayGeometry.scale(for: rect, in: snapshots)
        let dialog = OverlayDialogs()
        if let value = dialog.precision(rect, scale: scale) { selection = aligned(value) }
        endDialog(finish: false)
    }

    private func naming(for rect: CGRect) -> FileNaming {
        let center = CGPoint(x: rect.midX, y: rect.midY)
        return FileNaming(defaults: AppConfig.shared.defaults, window: windows.first { $0.quartzBounds.contains(center) })
    }

    private func output(_ selection: CGRect) throws -> (image: CGImage, pointSize: CGSize) {
        func scaled(_ image: CGImage?, at scale: CGFloat) throws -> (CGImage, CGSize) {
            guard let image else { throw CocoaError(.fileReadUnknown) }
            return (image, CGSize(width: CGFloat(image.width) / scale, height: CGFloat(image.height) / scale))
        }
        if let editor, let translatedImage { return try scaled(translatedImage, at: editor.scale) }
        if snapshots.contains(where: { $0.isHDR && $0.quartzFrame.intersects(selection) }) {
            let scale = editor?.scale ?? DisplayGeometry.scale(for: selection, in: snapshots)
            guard let crop = MicaSurface.cropSelection(selection, from: snapshots, at: scale) else {
                throw CocoaError(.fileReadUnknown)
            }
            if MicaSurface.hasHighlights(crop.image) {
                if let editor { return try scaled(editor.compositeHDR(crop: crop.image), at: scale) }
                guard AnnotationConfig.shared.beautifyEnabled else { return crop }
                return try scaled(MicaSurface.beautifyHDR(crop.image, prefs: AnnotationConfig.shared.beautifyPrefs,
                                                           space: CGColorSpace(name: CGColorSpace.displayP3)!), at: scale)
            }
        }
        if let editor { return try scaled(editor.exportImage(), at: editor.scale) }
        guard let crop = MicaSurface.cropSelection(selection, from: snapshots) else { throw CocoaError(.fileReadUnknown) }
        guard AnnotationConfig.shared.beautifyEnabled else {
            guard let sdr = MicaSurface.sdrImage(crop.image) else { throw CocoaError(.fileReadUnknown) }
            return (sdr, crop.pointSize)
        }
        guard let base = MicaSurface.copyToOwnedImg(crop.image) else { throw CocoaError(.fileReadUnknown) }
        let image = MicaSurface.applyBeautify(to: base.img, prefs: AnnotationConfig.shared.beautifyPrefs,
                                             colorSpace: base.colorSpace)
        return try scaled(image, at: DisplayGeometry.scale(for: selection, in: snapshots))
    }

    func save() {
        guard let selection, let onSave else { return }
        beginDialog(hide: true)
        do {
            let crop = try output(selection)
            let image = try MicaSurface.exportImage(crop.image, hdr: AppConfig.shared.hdrOutput)
            let saved = try onSave(image, naming(for: selection))
            if saved {
                recordCaptureHistory(selection)
                lastSelection = selection
                onShelfOutput?(image)
            }
            endDialog(finish: saved)
        } catch {
            NSApp.presentError(error)
            endDialog(finish: false)
        }
    }

    func copyImage() {
        guard let selection else { return }
        do {
            let crop = try output(selection)
            if let onSelectionOutput {
                lastSelection = selection
                onSelectionOutput(crop.image, nil, selection.origin)
                return teardown()
            }
            let image = try MicaSurface.exportImage(crop.image, hdr: AppConfig.shared.hdrOutput)
            try MicaSurface.copyToPasteboard(image, pointSize: crop.pointSize, to: pasteboard ?? .general)
            recordCaptureHistory(selection)
            lastSelection = selection
            onShelfOutput?(image)
            if AppConfig.shared.defaults.bool(forKey: "also_save") { onAutoSave?(image, naming(for: selection)) }
            teardown()
        } catch {
            beginDialog()
            NSApp.presentError(error)
            endDialog(finish: false)
        }
    }

    func pinActiveSelection() {
        guard !modal, !snapshots.isEmpty, ruler == nil, mode != .colorPicker,
              !isSampling, drag == nil, editor?.isDrawing != true, editor?.isEditingText != true else { return }
        pinImage()
    }

    func pinImage() {
        guard !snapshots.isEmpty, ruler == nil, mode != .colorPicker, let onPin else { return }
        let rect = selection ?? highlight
        do {
            let scale = editor?.scale ?? DisplayGeometry.scale(for: rect, in: snapshots)
            let crop = try output(rect)
            if AppConfig.shared.defaults.bool(forKey: "also_save") {
                let image = try MicaSurface.exportImage(crop.image, hdr: AppConfig.shared.hdrOutput)
                onAutoSave?(image, naming(for: rect))
            }
            let pinCG: CGImage
            if crop.image.alphaInfo == .first {
                guard let flat = MicaSurface.flattenStraightAlphaToWhite(crop.image) else {
                    throw CocoaError(.fileReadUnknown)
                }
                pinCG = flat
            } else {
                pinCG = crop.image
            }
            guard let owned = MicaSurface.copyToOwnedImg(pinCG) else {
                throw CocoaError(.fileReadUnknown)
            }
            let baseFrame = geometry.toAppKit(rect)
            let targetFrame: CGRect
            if abs(crop.pointSize.width - baseFrame.width) < 0.01 &&
               abs(crop.pointSize.height - baseFrame.height) < 0.01 {
                targetFrame = CGRect(x: baseFrame.minX.rounded(), y: baseFrame.minY.rounded(),
                                     width: max(1, baseFrame.width.rounded()),
                                     height: max(1, baseFrame.height.rounded()))
            } else {
                let ptW = max(1, crop.pointSize.width.rounded())
                let ptH = max(1, crop.pointSize.height.rounded())
                let screens = NSScreen.screens
                let center = CGPoint(x: baseFrame.midX, y: baseFrame.midY)
                let screen = DisplayGeometry.screenUnderPoint(center, in: screens)
                var x = (baseFrame.midX - ptW / 2).rounded()
                var y = (baseFrame.midY - ptH / 2).rounded()
                if let vis = screen?.visibleFrame {
                    x = ptW <= vis.width ? min(max(x, vis.minX), vis.maxX - ptW) : vis.minX
                    y = ptH <= vis.height ? min(max(y, vis.minY), vis.maxY - ptH) : vis.maxY - ptH
                }
                targetFrame = CGRect(x: x.rounded(), y: y.rounded(), width: ptW, height: ptH)
            }
            let canTransfer = translatedImage == nil && editor?.hasMarks == false && editor?.isBeautifyEnabled == false && rect == liveArea
            liveText?.clearSelection()
            let text = canTransfer ? liveText?.text : nil
            let transferredCodes = canTransfer ? codes : nil
            if onPin(owned.img, owned.colorSpace, scale, targetFrame, text, transferredCodes) {
                recordCaptureHistory(rect)
                lastSelection = rect
            }
            teardown()
        } catch {
            beginDialog()
            NSApp.presentError(error)
            endDialog(finish: false)
        }
    }
}
