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
    private static let actions = ["SC_UNDO", "TIP_REDO", "SC_SAVE", "SC_CANCEL", "SC_COPY"]
    let main = AnnotationBar()
    private(set) var properties: AnnotationPropertyBarView?
    private(set) var popup: AnnotationBar?
    private(set) var tool = T_NONE
    weak var session: AnnotationSession?
    private var selection = CGRect.zero
    private var label = CGRect.null
    private var safeTop: CGFloat = 0
    override var isFlipped: Bool { true }

    init(renderer: AnnotationRenderer) {
        super.init(frame: .zero)
        for id in Self.tools {
            let button = main.button("", image: renderer.icon(Int(id - 1)), action: #selector(choose),
                                     tag: Int(id))
            button.target = self
        }
        for (index, icon) in [IC_UNDO, IC_REDO, IC_SAVE, IC_CLOSE, IC_COPY].enumerated() {
            if index == 0 || index == 2 { main.separate() }
            let button = main.button("", image: renderer.icon(icon), action: #selector(performAction),
                                     tag: -index - 1, selected: icon == IC_COPY)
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
        let shortcuts = [-1: "  ⌘Z", -2: "  ⇧⌘Z", -3: "  ⌘S", -4: "  Esc", -5: "  ↩"]
        for (index, button) in main.buttons.enumerated() {
            let key = button.tag > 0 ? "TIP_TOOL\(button.tag)" : Self.actions[-button.tag - 1]
            let title = L10n.tr(key).components(separatedBy: "  ").first!
            let shortcut = index < 9 ? "  ⌘\(index + 1)" : shortcuts[button.tag] ?? ""
            button.toolTip = title + shortcut
            button.setAccessibilityLabel(title)
        }
        reloadProperties()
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
        default: break
        }
    }

    @objc private func choose(_ button: NSButton) {
        session?.selectTool(tool == button.tag ? T_NONE : Int32(button.tag))
    }

    func activate(_ id: Int32) {
        tool = id
        for item in main.buttons where item.tag > 0 { main.mark(item, item.tag == tool) }
        reloadProperties()
    }

    func reloadForRemoval() {
        tool = T_NONE
        reloadProperties()
    }

    func reloadProperties() {
        showPopup(nil)
        properties?.closeColors()
        properties?.removeFromSuperview()
        properties = nil
        if tool != T_NONE || session?.hasSelection == true {
            let bar = AnnotationPropertyBarView(toolbar: self, session: session!)
            addSubview(bar)
            properties = bar
        }
        placeBars()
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
        let bars = [main, properties, popup].compactMap { $0 }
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
            return
        }
    }

    override func hitTest(_ point: NSPoint) -> NSView? {
        let hit = super.hitTest(point)
        return hit === self ? nil : hit
    }
}
