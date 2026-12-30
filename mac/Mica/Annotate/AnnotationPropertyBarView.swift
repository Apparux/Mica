import AppKit
import MicaCore

final class AnnotationPropertyBarView: AnnotationBar {
    private weak var toolbar: AnnotationToolbarView?
    private let config = AnnotationConfig.shared
    private let renderer: AnnotationRenderer
    private let tool: Int32
    private var selected: OvAnno? { toolbar?.session?.selected?.raw }
    private var size: Int { toolbar!.session!.propertySize }
    private var rgb: UInt32 { selected?.color ?? config[color: tool] }
    private var numberTextColor: UInt32? {
        if let item = toolbar?.session?.selected { return item.numberTextColor }
        return config.numberTextColor
    }
    private var stroke: Int32 { selected?.stroke ?? config.stroke }
    private let space: NSColorSpace
    private var sizeButton: NSButton?
    private weak var slider: NSSlider?
    private var swatches = [NSButton]()
    private var custom: NSButton?
    private var colors: NSColorPanel?
    private var choosingTextColor = false
    private var textColorButton: NSButton?
    private var autoColorButton: NSButton?
    private(set) weak var fontList: NSScrollView?
    private var wheelDelta: CGFloat = 0

    init(toolbar: AnnotationToolbarView, session: AnnotationSession) {
        self.toolbar = toolbar
        renderer = session.renderer
        tool = session.propertyTool
        space = NSColorSpace(cgColorSpace: session.colorSpace)!
        super.init(frame: .zero)
        let fill = selected?.fill ?? config.fill
        let marker = selected?.fill ?? config.marker
        let hasSize = tool != T_SPOT && tool != T_HIGHLIGHT &&
            !(tool == T_MARKER && (marker == MARKER_AREA || marker == MARKER_TEXT)) &&
            !([T_RECT, T_ELLIPSE].contains(tool) && fill == SHAPE_SOLID)
        if hasSize {
            let tips = [T_LENS: "TIP_ZOOM2", T_TEXT: "TIP_TEXT_OPT", T_NUMBER: "TIP_NUMBER_OPT"]
            sizeButton = button(L10n.tr(tips[tool] ?? "TIP_SIZE0"), image: nil,
                                action: #selector(showSize), width: 40)
            refreshSize()
            separate()
        }
        switch tool {
        case T_TEXT, T_NUMBER:
            if tool == T_NUMBER {
                modes(["NUM_STYLE_PLAIN", "NUM_STYLE_OUTLINE", "NUM_STYLE_CARD"],
                      ["1.circle", "rectangle", "rectangle.fill"], session.selected?.numberStyle ?? config.numberStyle)
                separate()
                button(L10n.tr("MAC_NUM_DOWN"), image: symbol("minus"), action: #selector(step), tag: -1, width: 24)
                let value = NSTextField(labelWithString: String(session.displayedNumber))
                value.font = .monospacedDigitSystemFont(ofSize: 13, weight: .medium)
                value.alignment = .center
                value.setAccessibilityLabel(L10n.tr("NUM_VALUE_LABEL"))
                append(value, width: 32, height: 23)
                button(L10n.tr("MAC_NUM_UP"), image: symbol("plus"), action: #selector(step), tag: 1, width: 24)
                separate()
            }
            let style = session.selected?.textStyle ?? config.textStyle
            for (key, image, bit) in [("B", "bold", OwnedAnno.bold), ("I", "italic", OwnedAnno.italic),
                                      ("U", "underline", OwnedAnno.underline)] {
                button("⌘" + key, image: symbol(image), action: #selector(toggleText), tag: Int(bit),
                       selected: style & bit != 0).setAccessibilityLabel(L10n.tr("MAC_" + image.uppercased()))
            }
            button(L10n.tr("ANNO_FONT"), image: symbol("textformat"), action: #selector(showFonts))
            if tool == T_NUMBER {
                textColorButton = button(L10n.tr("COLOR_CUSTOM"), image: symbol("character.square.fill"),
                                         action: #selector(showTextColors))
                let title = L10n.tr("NUM_TEXT_AUTO")
                autoColorButton = button(title, image: nil, action: #selector(resetTextColor),
                                         width: max(48, CGFloat(title.count * 9 + 12)))
                autoColorButton?.title = title
            }
        case T_RECT, T_ELLIPSE:
            let shape = tool == T_RECT ? "square" : "circle"
            modes(["SHAPE_OUTLINE", "SHAPE_FILL", "SHAPE_GRADIENT_OUTLINE"],
                  [shape, shape + ".fill", "rainbow"], fill)
        case T_ARROW, T_LINE:
            if tool == T_ARROW {
                let head = stroke >> STROKE_HEAD_SHIFT
                button(L10n.tr("ARROW_STYLE"), image: renderer.icon(IC_ARROW, head: head),
                       action: #selector(showHeads))
                option("ARROW_DASHED", "line.horizontal.3", STROKE_DASHED)
            }
            option("GRADIENT_STROKE", "rainbow", STROKE_GRADIENT)
        case T_MARKER:
            modes(["MARKER_MODE_SMART", "MARKER_MODE_LINE", "AREA_HIGHLIGHTER"],
                  ["scribble", "line.diagonal", "rectangle.fill"], marker == MARKER_TEXT ? MARKER_SMART : marker)
        case T_MOSAIC:
            modes(["MOSAIC_PIXELATE", "MOSAIC_GAUSSIAN", "MOSAIC_BRUSH_LABEL"],
                  ["square.grid.3x3.fill", "drop.fill", "paintbrush.fill"], selected?.fill ?? config.mosaic)
        case T_SPOT, T_HIGHLIGHT:
            modes(["TIP_TOOL10", "AREA_HIGHLIGHTER"], ["flashlight.on.fill", "highlighter"], tool == T_HIGHLIGHT ? 1 : 0)
        default: break
        }
        let gradient = ([T_RECT, T_ELLIPSE].contains(tool) && fill == SHAPE_GRADIENT) ||
            ([T_LINE, T_ARROW].contains(tool) && stroke & STROKE_GRADIENT != 0)
        if tool != T_MOSAIC && tool != T_SPOT && !gradient {
            if tool != T_PEN && tool != T_LENS { separate() }
            for rgb in config.palette(for: tool) {
                let swatch = button(String(format: "#%06X", rgb), image: nil, action: #selector(chooseColor),
                                    tag: Int(rgb), width: 25)
                let dot = CALayer()
                dot.frame = CGRect(x: 3, y: 5, width: 19, height: 19)
                dot.backgroundColor = color(rgb).cgColor
                dot.cornerRadius = 9.5
                dot.borderWidth = 1
                swatch.layer?.addSublayer(dot)
                swatches.append(swatch)
            }
            custom = button(L10n.tr("COLOR_CUSTOM"), image: symbol("plus.circle"), action: #selector(showColors))
            if !session.isPictureMode {
                button(L10n.tr("COLOR_SAMPLE"), image: renderer.icon(IC_EYEDROPPER), action: #selector(sample))
            }
            refreshColors()
        }
        finish()
    }

    required init?(coder: NSCoder) { fatalError() }

    private func symbol(_ name: String) -> NSImage? {
        NSImage(systemSymbolName: name, accessibilityDescription: nil)
    }

    private func modes(_ tips: [String], _ symbols: [String], _ active: Int32) {
        for (index, tip) in tips.enumerated() {
            button(L10n.tr(tip).replacingOccurrences(of: "Alt", with: "⌥"), image: symbol(symbols[index]), action: #selector(setAnnotationMode),
                   tag: index, selected: index == active)
        }
    }

    @objc private func setAnnotationMode(_ sender: NSButton) {
        let mode = Int32(sender.tag)
        switch tool {
        case T_NUMBER:
            toolbar?.session?.setNumberStyle(mode)
            toolbar?.reloadProperties()
            return
        case T_MARKER: config.marker = mode
        case T_MOSAIC: config.mosaic = mode
        case T_SPOT, T_HIGHLIGHT: config.highlight = mode == 1
        default: config.fill = mode
        }
        toolbar?.session?.changeMode(mode)
        toolbar?.reloadProperties()
    }

    @objc private func step(_ sender: NSButton) {
        toolbar?.session?.stepNumber(Int32(sender.tag))
    }

    @objc private func toggleText(_ sender: NSButton) {
        toolbar?.session?.toggleTextStyle(Int32(sender.tag))
    }

    @objc private func showFonts() {
        if fontList != nil {
            toolbar?.showPopup(nil)
            return
        }
        closeColors()
        let selected = toolbar!.session!.selected?.fontName ?? config.fontName
        let families = NSFontManager.shared.availableFontFamilies.sorted { $0.localizedStandardCompare($1) == .orderedAscending }
        let recommended = ["PingFang SC", "PingFang TC", "Songti SC", "Hiragino Sans", "Apple SD Gothic Neo",
                           "Helvetica Neue", "Arial", "Georgia", "Menlo"].filter(families.contains)
        let list = NSStackView()
        list.orientation = .vertical
        list.spacing = 2
        list.alignment = .leading
        let system = NSFont.systemFont(ofSize: 14).displayName!
        func addFont(_ name: String) {
            let title = name.isEmpty ? L10n.format("ANNO_FONT_DEFAULT", system) : name
            let row = NSButton(title: title, target: self, action: #selector(chooseFont))
            row.identifier = NSUserInterfaceItemIdentifier(name)
            row.refusesFirstResponder = true
            row.isBordered = false
            row.alignment = .left
            row.lineBreakMode = .byTruncatingTail
            row.toolTip = title
            row.setAccessibilityLabel(title)
            row.wantsLayer = true
            row.layer?.cornerRadius = 6
            mark(row, name == selected)
            row.widthAnchor.constraint(equalToConstant: 240).isActive = true
            row.heightAnchor.constraint(equalToConstant: 24).isActive = true
            list.addArrangedSubview(row)
        }
        addFont("")
        for (title, names) in [("ANNO_FONT_REC", recommended), ("ANNO_FONT_ALL", families)] {
            let header = NSTextField(labelWithString: L10n.tr(title))
            header.textColor = .secondaryLabelColor
            header.font = .systemFont(ofSize: 11, weight: .semibold)
            list.addArrangedSubview(header)
            names.forEach(addFont)
        }
        list.setFrameSize(list.fittingSize)
        let scroll = NSScrollView()
        scroll.hasVerticalScroller = true
        scroll.drawsBackground = false
        scroll.documentView = list
        let bar = AnnotationBar()
        bar.append(scroll, width: 258, height: 294)
        bar.finish(height: 304)
        toolbar?.showPopup(bar)
        list.scroll(.init(x: 0, y: list.isFlipped ? 0 : list.bounds.height - scroll.contentSize.height))
        fontList = scroll
    }

    @objc private func chooseFont(_ sender: NSButton) {
        toolbar?.session?.setFont(sender.identifier!.rawValue)
    }

    private func option(_ tip: String, _ name: String, _ flag: Int32) {
        button(L10n.tr(tip), image: symbol(name), action: #selector(toggle), tag: Int(flag),
               selected: stroke & flag != 0)
    }

    @objc private func toggle(_ sender: NSButton) {
        let mask = Int32(sender.tag)
        let value = stroke ^ mask
        config.stroke = (config.stroke & ~mask) | (value & mask)
        toolbar?.session?.changeStyle { $0.stroke = value }
        toolbar?.reloadProperties()
    }

    @objc private func showHeads() {
        if toolbar?.popup != nil && slider == nil {
            toolbar?.showPopup(nil)
            return
        }
        let bar = AnnotationBar()
        for head in ARROW_HEAD_TRIANGLE...ARROW_HEAD_DOT {
            let button = bar.button(L10n.tr("ARROW_HEAD_\(head)"), image: renderer.icon(IC_ARROW, head: head),
                                    action: #selector(changeHead), tag: Int(head),
                                    selected: head == stroke >> STROKE_HEAD_SHIFT)
            button.target = self
        }
        bar.finish()
        toolbar?.showPopup(bar)
    }

    @objc private func changeHead(_ sender: NSButton) {
        config.stroke = (stroke & ~STROKE_HEAD_MASK) | (Int32(sender.tag) << STROKE_HEAD_SHIFT)
        toolbar?.session?.changeStyle { $0.stroke = config.stroke }
        toolbar?.reloadProperties()
    }

    @objc private func showSize() {
        if slider != nil {
            toolbar?.showPopup(nil)
            return
        }
        let bar = AnnotationBar()
        let spec = AnnotationConfig.spec(tool)
        let control = NSSlider(value: Double(size), minValue: Double(spec.range.lowerBound),
                               maxValue: Double(spec.range.upperBound), target: self, action: #selector(slide))
        control.isContinuous = true
        control.refusesFirstResponder = true
        control.setAccessibilityLabel(sizeButton?.toolTip)
        bar.append(control, width: 138)
        slider = control
        for value in spec.presets {
            let button = bar.button(String(value), image: nil, action: #selector(preset), tag: value)
            button.title = String(value)
            button.setAccessibilityValue(button.title)
            button.setAccessibilitySelected(value == size)
            button.target = self
        }
        bar.finish()
        toolbar?.showPopup(bar)
    }

    @objc private func slide(_ sender: NSSlider) {
        toolbar?.session?.setSize(Int(sender.doubleValue.rounded()))
        refreshSize()
    }

    @objc private func preset(_ sender: NSButton) {
        toolbar?.session?.setSize(sender.tag)
        refreshSize()
    }

    override func scrollWheel(with event: NSEvent) {
        guard sizeButton != nil, event.momentumPhase.isEmpty else { return }
        let delta = event.scrollingDeltaY
        wheelDelta += event.hasPreciseScrollingDeltas ? delta / 10 : delta
        let steps = Int(wheelDelta)
        guard steps != 0 else { return }
        wheelDelta -= CGFloat(steps)
        toolbar?.session?.setSize(size + steps * AnnotationConfig.spec(tool).step)
        refreshSize()
    }

    private func refreshSize() {
        let value = size
        sizeButton?.title = String(value) + (tool == T_LENS ? "×" : "")
        sizeButton?.setAccessibilityValue(sizeButton?.title)
        slider?.integerValue = value
        if slider != nil {
            for preset in toolbar?.popup?.buttons ?? [] { preset.setAccessibilitySelected(preset.tag == value) }
        }
    }

    private func color(_ rgb: UInt32) -> NSColor {
        let channels = [16, 8, 0].map { CGFloat((rgb >> $0) & 255) / 255 }
        return NSColor(colorSpace: space, components: channels + [1], count: 4)
    }

    func refreshColors() {
        if let autoColorButton, let textColorButton {
            textColorButton.contentTintColor = color(numberTextColor ?? rgb)
            mark(autoColorButton, numberTextColor == nil)
        }
        for button in swatches {
            let selected = button.tag == rgb
            button.setAccessibilitySelected(selected)
            button.setAccessibilityValue(button.toolTip)
            let dot = button.layer?.sublayers?.first
            dot?.borderColor = selected ? NSColor.labelColor.cgColor : NSColor.separatorColor.cgColor
            dot?.borderWidth = selected ? 2.5 : 1
        }
        custom?.contentTintColor = config.palette(for: tool).contains(rgb) ? .labelColor : color(rgb)
    }

    @objc private func chooseColor(_ sender: NSButton) {
        closeColors()
        toolbar?.session?.setColor(UInt32(sender.tag))
        refreshColors()
    }

    @objc private func showColors() {
        openColors(rgb, forText: false)
    }

    @objc private func showTextColors() {
        openColors(numberTextColor ?? rgb, forText: true)
    }

    @objc private func resetTextColor() {
        closeColors()
        toolbar?.session?.setNumberTextColor(nil)
        refreshColors()
    }

    private func openColors(_ initial: UInt32, forText: Bool) {
        toolbar?.showPopup(nil)
        closeColors()
        choosingTextColor = forText
        let panel = NSColorPanel.shared
        panel.showsAlpha = false
        panel.color = color(initial)
        panel.setTarget(self)
        panel.setAction(#selector(colorChanged))
        panel.level = NSWindow.Level(rawValue: window!.level.rawValue + 1)
        panel.hidesOnDeactivate = false
        panel.orderFrontRegardless()
        colors = panel
    }

    @objc private func colorChanged(_ panel: NSColorPanel) {
        guard let rgb = panel.color.usingColorSpace(space) else { return }
        let components = [rgb.redComponent, rgb.greenComponent, rgb.blueComponent]
        let value = components.reduce(UInt32(0)) { ($0 << 8) | UInt32((min(1, max(0, $1)) * 255).rounded()) }
        if choosingTextColor { toolbar?.session?.setNumberTextColor(value) }
        if !choosingTextColor { toolbar?.session?.setColor(value) }
        refreshColors()
    }

    func closeColors() {
        guard let colors else { return }
        colors.setTarget(nil)
        colors.setAction(nil)
        colors.orderOut(nil)
        colors.level = .floating
        colors.hidesOnDeactivate = true
        self.colors = nil
    }

    @objc private func sample() {
        if toolbar?.session?.textEditor?.hasMarkedText() == true { return }
        toolbar?.session?.textEditor?.isHidden = true
        closeColors()
        toolbar?.showPopup(nil)
        toolbar?.isHidden = true
        toolbar?.session?.onAction?(.sample)
    }
}
