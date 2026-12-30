import AppKit
import MicaCore

final class ScrollEditWindowController: NSWindowController, ScrollEditControlling, NSWindowDelegate {
    let canvas: ScrollEditCanvasView
    private let request: ScrollCaptureRequest
    private let callbacks: ScrollSessionCallbacks
    private let dimensions = NSTextField(labelWithString: "")
    private let zoom = NSButton()
    private let apply = NSButton()
    private var tools = [NSButton]()
    private var styles = [NSButton]()
    private var colors = [NSButton]()
    private let palette: [UInt32]
    private var undoButton: NSButton!
    private var redoButton: NSButton!
    private var cropButton: NSButton!
    private var closing = false

    init(request: ScrollCaptureRequest, picture: MmapImageBuffer, callbacks: ScrollSessionCallbacks) {
        self.request = request
        self.callbacks = callbacks
        canvas = ScrollEditCanvasView(picture: picture, request: request)
        let common = AnnotationConfig.shared.commonPalette
        palette = AnnotationConfig.defaultCommonPalette.enumerated().map { common.indices.contains($0) ? common[$0] : $1 }
        canvas.color = palette[0]
        let screen = NSScreen.screens.first { $0.displayID == request.displayID } ?? NSScreen.main!
        let usable = screen.visibleFrame
        let width = min(usable.width, max(760, min(1180, CGFloat(picture.width) / request.scale + 64)))
        let height = min(usable.height - 52, max(460, min(920, CGFloat(picture.height) / request.scale + 130)))
        let rect = CGRect(x: 0, y: 0, width: width, height: height)
        let window = NSWindow(contentRect: rect, styleMask: [.titled, .closable, .miniaturizable, .resizable],
                              backing: .buffered, defer: true, screen: screen)
        super.init(window: window)
        window.delegate = self
        window.title = L10n.tr("LONG_EDIT_TITLE")
        window.isReleasedWhenClosed = false
        window.contentMinSize = NSSize(width: 684, height: 288)
        window.setFrameOrigin(NSPoint(x: (usable.midX - window.frame.width / 2).rounded(),
                                      y: (usable.midY - window.frame.height / 2).rounded()))
        window.initialFirstResponder = canvas
        let content = window.contentView!
        canvas.frame = CGRect(x: 0, y: 0, width: width, height: height - 84)
        canvas.autoresizingMask = [.width, .height]
        content.addSubview(canvas)
        let toolbar = NSView(frame: CGRect(x: 0, y: height - 84, width: width, height: 84))
        toolbar.autoresizingMask = [.width, .minYMargin]
        content.addSubview(toolbar)
        buildToolbar(toolbar)
        canvas.onUpdate = { [weak self] in self?.updateToolbar() }
        canvas.onAction = { [weak self] in self?.perform($0) }
        updateToolbar()
    }

    required init?(coder: NSCoder) { nil }

    private func buildToolbar(_ row: NSView) {
        row.setAccessibilityElement(true)
        row.setAccessibilityRole(.toolbar)
        row.setAccessibilityLabel(L10n.tr("LONG_EDIT_TITLE"))
        AccessibilityStyle.applyChromeContrast(to: row, cornerRadius: 0)
        let width = row.bounds.width
        func button(_ icon: NSImage, _ label: String, _ key: String, x: CGFloat, tag: Int = 0,
                    action: Selector) -> NSButton {
            let title = L10n.tr(label).components(separatedBy: "  ").first!
            let button = NSButton(image: icon, target: self, action: action)
            button.isBordered = false
            button.tag = tag
            button.toolTip = key.isEmpty ? title : title + "  " + key
            button.setAccessibilityLabel(title)
            button.frame = CGRect(x: x, y: 45, width: 32, height: 30)
            button.wantsLayer = true
            button.layer?.cornerRadius = 9
            row.addSubview(button)
            return button
        }
        func icon(_ id: Int) -> NSImage { MicaIcons.template(id, scale: request.scale) }
        let icons = [IC_RECT, IC_ELLIPSE, IC_LINE, IC_ARROW, IC_PEN, IC_MARKER, IC_MOSAIC, IC_TEXT, IC_NUMBER]
        for item in ScrollEditTool.allCases {
            let i = item.rawValue
            let brush = item == .mosaicBrush
            let image = brush ? NSImage(systemSymbolName: "paintbrush.pointed", accessibilityDescription: nil)! : icon(icons[i])
            tools.append(button(image, brush ? "MOSAIC_BRUSH_LABEL" : "TIP_TOOL\(i + 1)", brush ? "" : "\(i + 1)",
                                x: 12 + CGFloat(i * 34), tag: i, action: #selector(chooseTool)))
        }
        cropButton = button(NSImage(systemSymbolName: "crop", accessibilityDescription: nil)!, "MAC_CROP", "",
                            x: 358, action: #selector(crop))
        undoButton = button(icon(IC_UNDO), "SC_UNDO", "⌘Z", x: 404, action: #selector(undoEdit))
        redoButton = button(icon(IC_REDO), "TIP_REDO", "⇧⌘Z", x: 438, action: #selector(redoEdit))
        let actions: [(ScrollAction, Int, String, String)] = [
            (.pin, IC_PIN, "SC_PIN", "⌘T"), (.save, IC_SAVE, "SC_SAVE", "⌘S"),
            (.close, IC_CLOSE, "SC_CANCEL", "Esc"), (.copy, IC_OK, "SC_COPY", "⌘C / ↩")
        ]
        var right = width - 8
        for entry in actions.reversed() {
            let item = button(icon(entry.1), entry.2, entry.3, x: 0,
                              tag: entry.0.rawValue, action: #selector(output))
            item.autoresizingMask = .minXMargin
            if entry.0 == .copy {
                item.title = L10n.tr("SC_COPY")
                item.imagePosition = .imageLeading
                item.contentTintColor = .white
                item.frame.size.width = max(74, item.fittingSize.width + 14)
                item.layer?.cornerRadius = 15
                item.layer?.backgroundColor = NSColor(srgbRed: 0.08, green: 0.53, blue: 0.31, alpha: 1).cgColor
            }
            right -= item.frame.width
            item.frame.origin.x = right
            right -= 2
        }
        window?.contentMinSize.width = max(684, redoButton.frame.maxX + 8 + width - right)
        for index in 0..<3 {
            let size = [5, 9, 14][index]
            let dot = NSImage(size: NSSize(width: size, height: size), flipped: false) { rect in
                NSColor.black.setFill()
                NSBezierPath(ovalIn: rect).fill()
                return true
            }
            dot.isTemplate = true
            let style = button(dot, "MAC_STROKE", "", x: 14 + CGFloat(index * 32), tag: index, action: #selector(chooseSize))
            style.toolTip = L10n.tr("MAC_STROKE") + " \(index + 1)/3"
            style.setAccessibilityLabel(style.toolTip)
            style.frame.size = NSSize(width: 28, height: 28)
            style.frame.origin.y = 9
            styles.append(style)
        }
        for (i, rgb) in palette.enumerated() {
            let color = NSColor(srgbRed: CGFloat(rgb >> 16) / 255, green: CGFloat(rgb >> 8 & 255) / 255,
                                blue: CGFloat(rgb & 255) / 255, alpha: 1)
            let dot = NSImage(size: NSSize(width: 18, height: 18), flipped: false) { rect in
                color.setFill()
                let path = NSBezierPath(ovalIn: rect.insetBy(dx: 0.5, dy: 0.5))
                path.fill()
                NSColor.black.withAlphaComponent(0.16).setStroke()
                path.stroke()
                return true
            }
            let swatch = NSButton(image: dot, target: self, action: #selector(chooseColor))
            swatch.tag = i
            swatch.toolTip = String(format: "#%06X", rgb)
            swatch.setAccessibilityLabel(swatch.toolTip!)
            swatch.frame = CGRect(x: 128 + i * 29, y: 11, width: 24, height: 24)
            swatch.wantsLayer = true
            swatch.layer?.cornerRadius = 12
            swatch.isBordered = false
            row.addSubview(swatch)
            colors.append(swatch)
        }
        apply.title = L10n.tr("MAC_APPLY_CROP") + "  ↩"
        apply.target = self
        apply.action = #selector(crop)
        apply.bezelStyle = .rounded
        apply.sizeToFit()
        apply.frame.origin = CGPoint(x: 12, y: 9)
        row.addSubview(apply)
        dimensions.frame = CGRect(x: width - 270, y: 14, width: 166, height: 17)
        dimensions.alignment = .right
        dimensions.font = .monospacedDigitSystemFont(ofSize: 12, weight: .regular)
        dimensions.textColor = .secondaryLabelColor
        dimensions.autoresizingMask = .minXMargin
        dimensions.setAccessibilityLabel(L10n.tr("SC_SIZE"))
        row.addSubview(dimensions)
        zoom.frame = CGRect(x: width - 90, y: 10, width: 76, height: 26)
        zoom.font = .monospacedDigitSystemFont(ofSize: 12, weight: .medium)
        zoom.bezelStyle = .roundRect
        zoom.target = self
        zoom.action = #selector(resetZoom)
        zoom.autoresizingMask = .minXMargin
        zoom.toolTip = "100%  ⌘0"
        zoom.setAccessibilityLabel(L10n.tr("SC_ZOOM"))
        row.addSubview(zoom)
    }

    private func updateToolbar() {
        func highlight(_ button: NSButton, _ selected: Bool) {
            button.setAccessibilitySelected(selected)
            button.contentTintColor = selected ? .controlAccentColor : .labelColor
            button.layer?.backgroundColor = selected ? NSColor.controlAccentColor.withAlphaComponent(0.16).cgColor : nil
        }
        let cropping = canvas.draft != nil
        apply.isHidden = !cropping
        highlight(cropButton, cropping)
        for tool in tools { highlight(tool, !cropping && tool.tag == canvas.tool.rawValue) }
        undoButton.isEnabled = canvas.canUndo
        redoButton.isEnabled = canvas.canRedo
        for style in styles {
            style.isHidden = cropping
            highlight(style, style.tag == canvas.sizeIndex)
        }
        for color in colors {
            color.isHidden = cropping || canvas.tool == .mosaic || canvas.tool == .mosaicBrush
            color.setAccessibilitySelected(palette[color.tag] == canvas.color)
            color.layer?.borderWidth = palette[color.tag] == canvas.color ? 2 : 0
            color.layer?.borderColor = NSColor.controlAccentColor.cgColor
        }
        let region = canvas.draft ?? canvas.crop
        dimensions.stringValue = "\(Int(region.width)) × \(Int(region.height)) px"
        zoom.title = "\(Int((canvas.zoom * 100).rounded()))%"
        zoom.setAccessibilityValue(zoom.title)
    }

    @objc private func chooseTool(_ sender: NSButton) { canvas.select(ScrollEditTool(rawValue: sender.tag)!) }
    @objc private func crop() { canvas.draft == nil ? canvas.startCrop() : canvas.applyCrop() }
    @objc private func undoEdit() { if canvas.finishText(commit: true) { canvas.changeHistory(redo: false) } }
    @objc private func redoEdit() { if canvas.finishText(commit: true) { canvas.changeHistory(redo: true) } }
    @objc private func resetZoom() { canvas.resetZoom() }
    @objc private func output(_ sender: NSButton) { perform(ScrollAction(rawValue: sender.tag)!) }

    @objc private func chooseSize(_ sender: NSButton) {
        guard canvas.finishText(commit: true) else { return }
        canvas.sizeIndex = sender.tag
        updateToolbar()
    }

    @objc private func chooseColor(_ sender: NSButton) {
        guard canvas.finishText(commit: true) else { return }
        canvas.color = palette[sender.tag]
        updateToolbar()
    }

    func show() {
        NSApp.activate()
        showWindow(nil)
        window?.makeFirstResponder(canvas)
    }

    func perform(_ action: ScrollAction) {
        if action == .close {
            window?.performClose(nil)
            return
        }
        guard canvas.finishText(commit: true) else { return }
        canvas.applyCrop()
        do {
            guard let result = canvas.render(canvas.crop) else { throw CocoaError(.fileReadTooLarge) }
            if try callbacks.output(action, picture: result, request: request) { close() }
        } catch {
            callbacks.showToast(action == .save ? "OV_SAVE_FAILED" : "COPY_FAILED", window!.frame)
        }
    }

    func windowShouldClose(_ sender: NSWindow) -> Bool {
        !canvas.hasChanges || !AppConfig.shared.defaults.bool(forKey: "exit_ask") || callbacks.onConfirmExit()
    }

    func windowWillClose(_ notification: Notification) {
        guard !closing else { return }
        closing = true
        canvas.release()
        window?.contentView = nil
        DrawQueue.sync { DrawQueue.releaseScratch() }
        MemoryReclaim.flushDeferred()
        callbacks.onEnd()
    }
}
