import AppKit
import MicaCore

class AnnotationBar: NSView {
    private let row = NSView()
    private var x: CGFloat = 6
    var buttons: [NSButton] { row.subviews.compactMap { $0 as? NSButton } }

    func append(_ view: NSView, width: CGFloat = 30, height: CGFloat = 30) {
        view.frame = CGRect(x: x, y: 5, width: width, height: height)
        row.addSubview(view)
        x += width + 2
    }

    @discardableResult
    func button(_ tip: String, image: NSImage?, action: Selector, tag: Int = 0, width: CGFloat = 30,
                selected: Bool = false) -> NSButton {
        let button = NSButton(title: "", target: self, action: action)
        button.image = image
        button.imagePosition = image == nil ? .noImage : .imageOnly
        button.isBordered = false
        button.refusesFirstResponder = true
        button.bezelStyle = .inline
        if image == nil { button.font = .monospacedDigitSystemFont(ofSize: 13, weight: .medium) }
        button.tag = tag
        if !tip.isEmpty {
            button.toolTip = tip
            button.setAccessibilityLabel(tip)
        }
        button.wantsLayer = true
        button.layer?.cornerRadius = min(15, width / 2)
        mark(button, selected)
        append(button, width: width)
        return button
    }

    func mark(_ button: NSButton, _ selected: Bool) {
        button.contentTintColor = selected ? .white : .labelColor
        button.layer?.backgroundColor = selected ? NSColor.controlAccentColor.cgColor : nil
        button.setAccessibilitySelected(selected)
    }

    func separate() {
        let line = NSView(frame: CGRect(x: x + 4, y: 10, width: 1, height: 20))
        line.wantsLayer = true
        line.layer?.backgroundColor = NSColor.separatorColor.cgColor
        row.addSubview(line)
        x += 11
    }

    func finish(height: CGFloat = 40) {
        setFrameSize(CGSize(width: x + 4, height: height))
        row.frame = bounds
        row.setAccessibilityElement(true)
        row.setAccessibilityRole(.toolbar)
        row.setAccessibilityLabel(L10n.tr("P_TOOLBAR"))
        AccessibilityStyle.applyChromeContrast(to: row, cornerRadius: 20)
        if #available(macOS 26.0, *) {
            let glass = NSGlassEffectView(frame: bounds)
            glass.cornerRadius = 20
            glass.contentView = row
            addSubview(glass)
            return
        }
        let effect = NSVisualEffectView(frame: bounds)
        effect.material = .hudWindow
        effect.state = .active
        effect.blendingMode = .withinWindow
        effect.wantsLayer = true
        effect.layer?.cornerRadius = 20
        effect.layer?.masksToBounds = true
        effect.addSubview(row)
        addSubview(effect)
    }
}

final class AnnotationToolbarView: NSView {
    static let tools = [T_RECT, T_ELLIPSE, T_LINE, T_ARROW, T_PEN, T_MARKER, T_MOSAIC, T_TEXT, T_NUMBER, T_SPOT, T_LENS]
    static let beautifyTag = -6
    static let pinTag = -7
    static let ocrTag = -8
    static let ocrCopyTag = -9
    static let privacyTag = -10
    static let longTag = -11
    static let recordTag = -12
    static let gifTag = -13
    private static let actions = [-1: "SC_UNDO", -2: "TIP_REDO", -3: "SC_SAVE", -4: "SC_CANCEL", -5: "SC_COPY",
                                  -6: "SC_BEAUTIFY", -7: "SC_PIN", ocrTag: "TIP_OCR", ocrCopyTag: "TIP_OCRCOPY",
                                  privacyTag: "TIP_PRIVACY", longTag: "TIP_LONG", recordTag: "TIP_REC", gifTag: "TIP_GIF"]
    let main = AnnotationBar()
    let isPictureMode: Bool
    private(set) var beautifyButton: NSButton?
    private var propertyBar: AnnotationPropertyBarView?
    var properties: AnnotationPropertyBarView? {
        if propertyBar == nil, let session, tool != T_NONE || session.hasSelection {
            let bar = AnnotationPropertyBarView(toolbar: self, session: session)
            propertyBar = bar
            addSubview(bar)
            placeBars()
        }
        return propertyBar
    }
    private(set) var popup: AnnotationBar?
    private(set) var tool = T_NONE
    weak var session: AnnotationSession?
    var onLayout: ((CGRect) -> Void)?
    private var selection = CGRect.zero
    private var label = CGRect.null
    private var safeTop: CGFloat = 0
    override var isFlipped: Bool { true }

    init(renderer: AnnotationRenderer, isPictureMode: Bool = false, beautifyEnabled: Bool = false) {
        self.isPictureMode = isPictureMode
        super.init(frame: .zero)
        for id in Self.tools {
            let button = main.button("", image: renderer.icon(Int(id - 1)), action: #selector(choose),
                                     tag: Int(id))
            button.target = self
        }
        main.separate()
        for (tag, icon) in [(-1, IC_UNDO), (-2, IC_REDO)] {
            let button = main.button("", image: renderer.icon(icon), action: #selector(performAction), tag: tag)
            button.target = self
        }
        main.separate()
        if !isPictureMode {
            let button = main.button("", image: renderer.icon(IC_BEAUTIFY), action: #selector(performAction),
                                     tag: Self.beautifyTag, selected: beautifyEnabled)
            button.target = self
            beautifyButton = button
            let pin = main.button("", image: renderer.icon(IC_PIN), action: #selector(performAction),
                                  tag: Self.pinTag)
            pin.target = self
            main.button("", image: renderer.icon(IC_LONG), action: #selector(performAction),
                        tag: Self.longTag).target = self
            main.button("", image: renderer.icon(IC_REC), action: #selector(performAction),
                        tag: Self.recordTag).target = self
            main.button("", image: renderer.icon(IC_GIF), action: #selector(performAction),
                        tag: Self.gifTag).target = self
        }
        main.button("", image: renderer.icon(IC_OCR), action: #selector(performAction), tag: Self.ocrTag).target = self
        if !isPictureMode {
            main.button("", image: renderer.icon(IC_OCRCOPY), action: #selector(performAction),
                        tag: Self.ocrCopyTag).target = self
        }
        main.button("", image: renderer.icon(IC_PRIVACY), action: #selector(performAction),
                    tag: Self.privacyTag).target = self
        let confirmIcon = isPictureMode ? IC_OK : IC_COPY
        for (tag, icon) in [(-3, IC_SAVE), (-4, IC_CLOSE), (-5, confirmIcon)] {
            let button = main.button("", image: renderer.icon(icon), action: #selector(performAction),
                                     tag: tag, selected: tag == -5)
            button.target = self
        }
        main.finish()
        addSubview(main)
        localize()
        NotificationCenter.default.addObserver(self, selector: #selector(localize),
                                               name: .micaLanguageDidChange, object: nil)
    }

    required init?(coder: NSCoder) { fatalError() }

    @objc private func localize() {
        let shortcuts = [-1: "  ⌘Z", -2: "  ⇧⌘Z", -3: "  ⌘S", -4: "  Esc", -5: "  ↩", -6: "  ⇧⌘B", -7: "  ⌘T",
                         Self.ocrTag: "  ⌘O", Self.ocrCopyTag: "  ⇧⌘C", Self.privacyTag: "  ⇧⌘O",
                         Self.longTag: "  ⌘L", Self.recordTag: "  ⇧⌘R", Self.gifTag: "  ⇧⌘G"]
        for (index, button) in main.buttons.enumerated() {
            if isPictureMode && button.tag == -5 {
                let done = L10n.tr("PIN_EDIT_DONE")
                button.toolTip = done
                button.setAccessibilityLabel(done)
                continue
            }
            let key = button.tag > 0 ? "TIP_TOOL\(button.tag)" : Self.actions[button.tag]!
            let title = L10n.tr(key).components(separatedBy: "  ").first!
            let shortcut = index < 9 ? "  ⌘\(index + 1)" : shortcuts[button.tag] ?? ""
            button.toolTip = title + shortcut
            button.setAccessibilityLabel(title)
        }
        reloadProperties()
    }

    func setBeautifySelected(_ selected: Bool) {
        if let beautifyButton { main.mark(beautifyButton, selected) }
    }

    func refreshHistory(_ history: AnnotationHistory) {
        let buttons = main.buttons
        buttons[Self.tools.count].isEnabled = history.canUndo
        buttons[Self.tools.count + 1].isEnabled = history.canRedo
    }

    @objc private func performAction(_ button: NSButton) {
        guard session?.commitTextEdit() == true else { return }
        showPopup(nil)
        switch button.tag {
        case -1: session?.undo()
        case -2: session?.redo()
        case -3: session?.onAction?(.save)
        case -4: session?.onAction?(.exit)
        case -5: session?.onAction?(.copy)
        case Self.beautifyTag: session?.toggleBeautify()
        case Self.ocrTag: session?.onAction?(.ocrPanel)
        case Self.ocrCopyTag: session?.onAction?(.ocrCopy)
        case Self.privacyTag: session?.onAction?(.privacy)
        case Self.pinTag: session?.onAction?(.pin)
        case Self.longTag: session?.onAction?(.longCapture)
        case Self.recordTag, Self.gifTag:
            guard !isPictureMode else { return }
            session?.onAction?(.selection(.record(button.tag == Self.recordTag ? .mp4 : .gif)))
        default: break
        }
    }

    @objc private func choose(_ button: NSButton) {
        session?.selectTool(tool == button.tag ? T_NONE : Int32(button.tag))
    }

    func activate(_ id: Int32) {
        let previous = tool
        tool = id
        for item in main.buttons where item.tag == previous || item.tag == id {
            main.mark(item, item.tag == id)
        }
        reloadProperties()
    }

    func reloadForRemoval() {
        tool = T_NONE
        reloadProperties()
    }

    func closePopovers() {
        showPopup(nil)
        propertyBar?.closeColors()
    }

    func reloadProperties() {
        propertyBar?.closeColors()
        popup?.removeFromSuperview()
        popup = nil
        propertyBar?.removeFromSuperview()
        propertyBar = nil
        needsLayout = true
    }

    override func layout() {
        super.layout()
        // Tool, selection and text style changes can invalidate the same row in a single event.
        if properties == nil {
            placeBars()
        }
    }

    func showPopup(_ bar: AnnotationBar?) {
        popup?.removeFromSuperview()
        popup = bar
        if let bar { addSubview(bar) }
        placeBars()
    }

    func position(selection: CGRect, label: CGRect, safeTop: CGFloat) {
        self.selection = selection.intersection(bounds)
        self.label = label
        self.safeTop = safeTop
        placeBars()
    }

    private func placeBars() {
        let bars = [main, propertyBar, popup].compactMap { $0 }
        let safe = CGRect(x: 8, y: safeTop + 6, width: bounds.width - 16, height: bounds.height - safeTop - 12)
        let height = bars.reduce(CGFloat(-6)) { $0 + $1.frame.height + 6 }
        let above = selection.minY - height - 8
        let below = selection.maxY + 8
        let inside = selection.maxY - height - 8
        let candidates = [below, above, inside, label.maxY + 6, safe.maxY - height, safe.minY]
        for y in candidates where y >= safe.minY && y + height <= safe.maxY {
            let reverse = y == above
            let frames = bars.enumerated().map { index, bar in
                let x = min(max(safe.minX, selection.maxX - bar.frame.width), safe.maxX - bar.frame.width)
                let offset = reverse ? height - CGFloat(index) * 46 - bar.frame.height : CGFloat(index) * 46
                return CGRect(origin: CGPoint(x: x, y: y + offset), size: bar.frame.size)
            }
            if frames.contains(where: { $0.intersects(label) }) { continue }
            for (bar, frame) in zip(bars, frames) { bar.frame = frame }
            let unionFrame = bars.reduce(CGRect.null) { $0.union($1.frame) }
            onLayout?(unionFrame)
            return
        }
    }

    override func hitTest(_ point: NSPoint) -> NSView? {
        if needsLayout { layoutSubtreeIfNeeded() }
        let hit = super.hitTest(point)
        return hit === self ? nil : hit
    }
}
