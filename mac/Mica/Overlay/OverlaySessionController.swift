import AppKit
import Carbon

enum OverlayMode { case selection, copyOnSelect, colorPicker }

@MainActor final class OverlaySessionController: NSObject {
    private struct Edges: OptionSet {
        let rawValue: Int
        static let top = Edges(rawValue: 1)
        static let left = Edges(rawValue: 2)
        static let bottom = Edges(rawValue: 4)
        static let right = Edges(rawValue: 8)

        var cursor: NSCursor {
            if isEmpty { return .openHand }
            if #available(macOS 15.0, *), let position = NSCursor.FrameResizePosition(rawValue: UInt(rawValue)) {
                return .frameResize(position: position, directions: .all)
            }
            if intersection([.left, .right]).isEmpty { return .resizeUpDown }
            if intersection([.top, .bottom]).isEmpty { return .resizeLeftRight }
            let symbol = self == [.top, .left] || self == [.bottom, .right] ? "arrow.up.left.and.arrow.down.right" :
                "arrow.up.right.and.arrow.down.left"
            let image = NSImage(systemSymbolName: symbol, accessibilityDescription: nil)!
            return NSCursor(image: image, hotSpot: CGPoint(x: image.size.width / 2, y: image.size.height / 2))
        }
    }

    private enum Drag {
        case select(CGPoint)
        case move(CGPoint, CGRect)
        case resize(CGPoint, CGRect, Edges)
    }

    private var panels = [CGDirectDisplayID: OverlayPanel]()
    private var snapshots = [DisplaySnapshot]()
    private var windows = [WindowCandidate]()
    private var geometry: DisplayGeometry!
    private var desktop = CGRect.null
    private var selection: CGRect?
    private var drag: Drag?
    private var pointer = CGPoint.zero
    private var warpedPosition: CGPoint?
    private var wholeScreen = false
    private var mode = OverlayMode.selection
    private var shiftDown = false
    private var modal = false
    private var escapeHotKeyRef: EventHotKeyRef?
    private var handler: EventHandlerRef?
    private var monitor: Any?
    var hasActiveEscapeHotKey: Bool { escapeHotKeyRef != nil }
    var makeEditor: ((OwnedImg, CGColorSpace, CGFloat) -> AnnotationSessionControlling?)?
    private(set) var editor: AnnotationSessionControlling?
    private(set) var isSampling = false
    private var editorRect: CGRect?
    var onEnd: (() -> Void)?
    var pasteboard: NSPasteboard?
    var onSave: ((CGImage, FileNaming) throws -> Bool)?
    var onAutoSave: ((CGImage, FileNaming) -> Void)?

    func prepare(screens: [NSScreen]) {
        panels = Dictionary(uniqueKeysWithValues: screens.map { screen in
            let panel = panels[screen.displayID] ?? OverlayPanel()
            if !panel.isVisible { panel.canvas.prepareDimensions(screen) }
            return (screen.displayID, panel)
        })
    }

    func begin(geometry: DisplayGeometry, desktop: CGRect, mode: OverlayMode) {
        if handler != nil || monitor != nil || escapeHotKeyRef != nil || !snapshots.isEmpty {
            resetSession()
        }
        self.geometry = geometry
        self.desktop = desktop
        self.mode = mode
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
        monitor = NSEvent.addLocalMonitorForEvents(matching: [.keyDown, .flagsChanged]) { [weak self] event in
            self?.keyDown(event) == true ? nil : event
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
        guard handler != nil, escapeHotKeyRef == nil else { return }
        let id = EventHotKeyID(signature: 0x4D455343, id: 1)
        let result = RegisterEventHotKey(UInt32(kVK_Escape), 0, id, GetApplicationEventTarget(),
                                         OptionBits(kEventHotKeyExclusive), &escapeHotKeyRef)
        if result != noErr { NSLog("Escape registration failed (%d)", result) }
    }

    private func resetSession() {
        suspendEscapeHotKey()
        if modal { NSApp.abortModal() }
        modal = false
        if let handler { RemoveEventHandler(handler) }
        handler = nil
        if let monitor { NSEvent.removeMonitor(monitor) }
        monitor = nil
        NSWorkspace.shared.notificationCenter.removeObserver(self)
        let hadEditor = editor != nil
        if hadEditor { discardEditor() }
        for panel in panels.values { panel.park() }
        if hadEditor { CATransaction.flush() }
        snapshots.removeAll()
        windows.removeAll()
        selection = nil
        drag = nil
        warpedPosition = nil
        wholeScreen = false
        NSCursor.arrow.set()
    }

    func teardown() {
        resetSession()
        onEnd?()
    }

    func present(_ snapshot: DisplaySnapshot) {
        if snapshots.isEmpty { pointer = geometry.toQuartz(AppKitPt(point: NSEvent.mouseLocation)).point }
        snapshots.removeAll { $0.displayID == snapshot.displayID }
        snapshots.append(snapshot)
        if let editorRect, snapshot.quartzFrame.intersects(editorRect), editor?.hasMarks == false {
            discardEditor()
        }
        let panel = panels[snapshot.displayID] ?? {
            let created = OverlayPanel()
            panels[snapshot.displayID] = created
            return created
        }()
        panel.mount(snapshot, session: self)
        render()
        focus()
    }

    func updateWindows(_ candidates: [WindowCandidate]) {
        windows = candidates
        if mode != .colorPicker && selection == nil && !snapshots.isEmpty { render() }
    }

    @objc func focus() {
        guard !modal, !snapshots.isEmpty else { return }
        for screen in snapshots { panels[screen.displayID]?.orderFrontRegardless() }
        let point = geometry.toQuartz(AppKitPt(point: NSEvent.mouseLocation)).point
        panels[display(at: point).displayID]?.makeKey()
    }

    private func display(at point: CGPoint) -> DisplaySnapshot {
        if let hit = snapshots.first(where: { $0.quartzFrame.contains(point) }) { return hit }
        return snapshots.min {
            DisplayGeometry.distanceSquared(point, $0.quartzFrame) < DisplayGeometry.distanceSquared(point, $1.quartzFrame)
        }!
    }

    private var highlight: CGRect {
        if !wholeScreen, let hit = windows.first(where: { $0.quartzBounds.contains(pointer) }) {
            return aligned(hit.quartzBounds.intersection(desktop))
        }
        return display(at: pointer).quartzFrame
    }

    private func aligned(_ rect: CGRect) -> CGRect {
        let scale = rect.isEmpty ? display(at: rect.origin).scale : DisplayGeometry.scale(for: rect, in: snapshots)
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

    private func discardEditor() {
        editor?.teardown()
        editor = nil
        editorRect = nil
        isSampling = false
        for panel in panels.values { panel.canvas.unmount() }
    }

    private func edit(_ rect: CGRect, scale: CGFloat) {
        guard let crop = MicaSurface.cropSelection(rect, from: snapshots),
              let base = MicaSurface.copyToOwnedImg(crop.image),
              let editor = makeEditor?(base.img, base.colorSpace, scale) else {
            teardown()
            NSApp.presentError(CocoaError(.fileReadUnknown))
            return
        }
        self.editor = editor
        editorRect = rect
        editor.onAction = { [weak self] action in
            guard let self else { return }
            switch action {
            case .save: save()
            case .exit: escape()
            case .copy: copyImage()
            case .sample:
                isSampling = true
                render()
            case .toolChanged: render()
            }
        }
    }

    private func finishSampling(_ color: UInt32? = nil) {
        isSampling = false
        editor?.sampled(color)
        render()
    }

    private func annotate(_ event: NSEvent) {
        let rect = editorRect!
        editor?.handle(event, at: CGPoint(x: pointer.x - rect.minX, y: pointer.y - rect.minY))
    }

    private func render() {
        defer { if !snapshots.isEmpty { updateMagnifier() } }
        if mode == .colorPicker { return }
        let rect = selection ?? highlight
        let scale = DisplayGeometry.scale(for: rect, in: snapshots)
        let dimensions = "\(Int((rect.width * scale).rounded())) × \(Int((rect.height * scale).rounded()))"
        let visible = snapshots.filter { !$0.quartzFrame.intersection(rect).isEmpty }
        let start = visible.min {
            DisplayGeometry.distanceSquared(rect.origin, $0.quartzFrame) < DisplayGeometry.distanceSquared(rect.origin, $1.quartzFrame)
        }
        let corner = CGPoint(x: rect.maxX, y: rect.maxY)
        let end = visible.min {
            DisplayGeometry.distanceSquared(corner, $0.quartzFrame) < DisplayGeometry.distanceSquared(corner, $1.quartzFrame)
        }
        let editing = selection != nil && !selecting
        if editor != nil && (editorRect != selection || drag != nil) { discardEditor() }
        if editing && drag == nil && editor == nil {
            edit(rect, scale: scale)
            if editor == nil { return }
        }
        for screen in snapshots {
            let local = rect.offsetBy(dx: -screen.quartzFrame.minX, dy: -screen.quartzFrame.minY)
            let canvas = panels[screen.displayID]!.canvas
            canvas.render(rect: local, editing: editing && editor?.hasTool != true && editor?.hasMarks != true,
                          dimensions: screen.displayID == start?.displayID ? dimensions : nil,
                          safeTop: screen.safeTopInset)
            if let editor, screen.quartzFrame.intersects(rect) {
                canvas.mount(editor, rect: local, controls: screen.displayID == end?.displayID,
                             safeTop: screen.safeTopInset)
                canvas.annotationLayer?.isHidden = isSampling
            }
        }
    }

    private func updateMagnifier() {
        let current = display(at: pointer)
        let free = selection.map { drag == nil && edges(at: pointer, of: $0).isEmpty } ?? true
        let visible = isSampling || selecting || (editor?.hasTool != true && free)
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
        let point = event.window!.convertPoint(toScreen: event.locationInWindow)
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
        if point.x <= min(rect.minX + radius, rect.midX) { result.insert(.left) }
        if point.x >= max(rect.maxX - radius, rect.midX) && !result.contains(.left) { result.insert(.right) }
        if point.y <= min(rect.minY + radius, rect.midY) { result.insert(.top) }
        if point.y >= max(rect.maxY - radius, rect.midY) && !result.contains(.top) { result.insert(.bottom) }
        return result
    }

    func down(_ event: NSEvent) {
        pointer = location(event)
        warpedPosition = nil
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
            let screen = display(at: pointer)
            let x = floor((pointer.x - screen.quartzFrame.minX) * screen.scale)
            let y = floor((pointer.y - screen.quartzFrame.minY) * screen.scale)
            if let pixel = screen.cgImage.cropping(to: CGRect(x: x, y: y, width: 1, height: 1)),
               let color = MicaSurface.copyToOwnedImg(pixel) {
                finishSampling(color.img.raw.px[0] & 0xffffff)
            }
            return
        }
        if editor?.hasTool == true {
            if rect.contains(pointer) { annotate(event) }
            return
        }
        if rect.contains(pointer) && event.clickCount == 2 {
            copyImage()
            return
        }
        if editor?.hasMarks == true { return }
        let sides = edges(at: pointer, of: rect)
        panels[display(at: pointer).displayID]?.canvas.updateMagnifier(at: nil)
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
        let previous = pointer
        pointer = location(event)
        if editor?.isDrawing == true {
            annotate(event)
            return
        }
        if editor?.hasTool == true || editor?.hasMarks == true {
            NSCursor.crosshair.set()
            updateMagnifier()
            return
        }
        switch drag {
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
            if let selection {
                edges(at: pointer, of: selection).cursor.set()
                updateMagnifier()
                return
            }
            NSCursor.crosshair.set()
            if display(at: previous).displayID != display(at: pointer).displayID { wholeScreen = false }
        }
        render()
    }

    func up(_ event: NSEvent) {
        if editor?.isDrawing == true {
            pointer = location(event)
            annotate(event)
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
        wholeScreen = false
        render()
    }

    func scroll(_ event: NSEvent) {
        if editor?.hasTool == true && !isSampling {
            annotate(event)
            return
        }
        guard mode != .colorPicker, selection == nil, drag == nil, event.scrollingDeltaY != 0 else { return }
        wholeScreen = event.scrollingDeltaY > 0
        render()
    }

    func keyDown(_ event: NSEvent) -> Bool {
        if event.type == .flagsChanged {
            let pressed = event.modifierFlags.contains(.shift)
            defer { shiftDown = pressed }
            if editor?.isDrawing == true {
                annotate(event)
                return false
            }
            if pressed && !shiftDown && !modal && !snapshots.isEmpty && sampledColor != nil {
                AppConfig.shared.colorHex.toggle()
                updateMagnifier()
            }
            return false
        }
        guard !modal, event.type == .keyDown else { return false }
        let code = Int(event.keyCode)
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
        if control || event.modifierFlags.contains(.command) {
            if mode == .colorPicker { return true }
            switch code {
            case kVK_ANSI_A:
                if editor?.hasMarks == true { return true }
                selection = display(at: pointer).quartzFrame
                render()
                return true
            case kVK_ANSI_R:
                preciseSize()
                return true
            case kVK_ANSI_C:
                copyImage()
                return true
            case kVK_ANSI_S:
                save()
                return true
            default: break
            }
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
        if editor?.hasMarks == true { return true }
        let pixel = 1 / DisplayGeometry.scale(for: rect, in: snapshots)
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
        render()
        focus()
    }

    func escape() {
        guard !modal else { return }
        if editor?.isDrawing == true {
            editor?.cancelStroke()
            return
        }
        if isSampling {
            finishSampling()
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
        if editor?.hasMarks == true { return }
        let rect = selection ?? highlight
        beginDialog()
        let scale = DisplayGeometry.scale(for: rect, in: snapshots)
        let dialog = OverlayDialogs()
        if let value = dialog.precision(rect, scale: scale) { selection = aligned(value) }
        endDialog(finish: false)
    }

    private func naming(for rect: CGRect) -> FileNaming {
        let center = CGPoint(x: rect.midX, y: rect.midY)
        return FileNaming(defaults: AppConfig.shared.defaults, window: windows.first { $0.quartzBounds.contains(center) })
    }

    private func output(_ selection: CGRect) throws -> (image: CGImage, pointSize: CGSize) {
        if let editor {
            guard let image = editor.exportImage() else { throw CocoaError(.fileReadUnknown) }
            return (image, selection.size)
        }
        guard let crop = MicaSurface.cropSelection(selection, from: snapshots) else { throw CocoaError(.fileReadUnknown) }
        return crop
    }

    func save() {
        guard let selection, let onSave else { return }
        beginDialog(hide: true)
        do {
            let crop = try output(selection)
            let saved = try onSave(crop.image, naming(for: selection))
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
            try MicaSurface.copyToPasteboard(crop.image, pointSize: crop.pointSize, to: pasteboard ?? .general)
            if AppConfig.shared.defaults.bool(forKey: "also_save") { onAutoSave?(crop.image, naming(for: selection)) }
            teardown()
        } catch {
            beginDialog()
            NSApp.presentError(error)
            endDialog(finish: false)
        }
    }
}
