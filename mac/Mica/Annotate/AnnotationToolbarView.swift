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
    let snapshot: ToolbarSnapshot
    let moreMenu = NSMenu()
    let main = AnnotationBar()
    var isPictureMode: Bool { snapshot.picture }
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

    init(snapshot: ToolbarSnapshot, scale: CGFloat, beautifyEnabled: Bool) {
        self.snapshot = snapshot
        super.init(frame: .zero)
        for (index, item) in snapshot.main.enumerated() {
            if index > 0 {
                let previous = snapshot.main[index - 1]
                if item == .undo || (item != .redo && (previous == .undo || previous == .redo)) { main.separate() }
            }
            let selected = item == .copy || (item == .beautify && beautifyEnabled)
            let button = main.button("", image: item.image(scale: scale, picture: isPictureMode),
                                     action: #selector(pressButton), tag: item.tag, selected: selected)
            button.target = self
            if item == .beautify { beautifyButton = button }
        }
        moreMenu.autoenablesItems = false
        for item in snapshot.more {
            let entry = moreMenu.addItem(withTitle: "", action: #selector(pressMenu), keyEquivalent: "")
            entry.tag = item.tag
            entry.target = self
            entry.image = item.image(scale: scale)
        }
        setBeautifySelected(beautifyEnabled)
        main.finish()
        addSubview(main)
        localize()
        NotificationCenter.default.addObserver(self, selector: #selector(localize),
                                               name: .micaLanguageDidChange, object: nil)
    }

    required init?(coder: NSCoder) { fatalError() }

    deinit { NotificationCenter.default.removeObserver(self) }

    @objc private func localize() {
        for (item, button) in zip(snapshot.main, main.buttons) {
            button.toolTip = snapshot.tip(item)
            button.setAccessibilityLabel(isPictureMode && item == .copy ? L10n.tr("PIN_EDIT_DONE") : item.title)
        }
        for (item, entry) in zip(snapshot.more, moreMenu.items) { entry.title = snapshot.tip(item) }
        reloadProperties()
    }

    func setBeautifySelected(_ selected: Bool) {
        if let beautifyButton { main.mark(beautifyButton, selected) }
        moreMenu.item(withTag: ToolbarItem.beautify.tag)?.state = selected ? .on : .off
    }

    func refreshHistory(_ history: AnnotationHistory) {
        for button in main.buttons {
            if button.tag == ToolbarItem.undo.tag { button.isEnabled = history.canUndo }
            if button.tag == ToolbarItem.redo.tag { button.isEnabled = history.canRedo }
        }
        moreMenu.item(withTag: ToolbarItem.redo.tag)?.isEnabled = history.canRedo
    }

    @objc private func pressButton(_ button: NSButton) {
        if button.tag == ToolbarItem.more.tag {
            closePopovers()
            moreMenu.popUp(positioning: nil, at: CGPoint(x: 0, y: -4), in: button)
            return
        }
        perform(snapshot.main.first { $0.tag == button.tag }!)
    }

    @objc private func pressMenu(_ item: NSMenuItem) {
        perform(snapshot.more.first { $0.tag == item.tag }!)
    }

    func perform(_ item: ToolbarItem) {
        guard let session, session.commitTextEdit() else { return }
        showPopup(nil)
        switch item {
        case .undo: session.undo()
        case .redo: session.redo()
        case .save: session.onAction?(.save)
        case .close: session.onAction?(.exit)
        case .copy: session.onAction?(.copy)
        case .beautify: session.toggleBeautify()
        case .ocr: session.onAction?(.ocrPanel)
        case .ocrcopy: session.onAction?(.ocrCopy)
        case .translatePicture: session.onAction?(.translatePicture)
        case .privacy: session.onAction?(.privacy)
        case .pin: session.onAction?(.pin)
        case .long: session.onAction?(.longCapture)
        case .rec, .gif: session.onAction?(.selection(.record(item == .rec ? .mp4 : .gif)))
        case .more: break
        default: session.selectTool(tool == item.tag ? T_NONE : Int32(item.tag))
        }
    }

    func activate(_ id: Int32) {
        let previous = tool
        tool = id
        for item in moreMenu.items where item.tag > 0 { item.state = item.tag == id ? .on : .off }
        if let more = main.buttons.first(where: { $0.tag == ToolbarItem.more.tag }) {
            main.mark(more, moreMenu.items.contains { $0.tag == id })
        }
        for item in main.buttons where item.tag == previous || item.tag == id {
            main.mark(item, item.tag == id)
        }
        reloadProperties()
    }

    func reloadForRemoval() {
        activate(T_NONE)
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
