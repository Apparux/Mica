import AppKit
import Carbon
import MicaCore

final class BeautifySettingsView: SettingsPage {
    static let frameKeys = [
        "C_BEAUTIFY_FRAME_NONE", "C_BEAUTIFY_FRAME_GLASS", "C_BEAUTIFY_FRAME_MACOS",
        "C_BEAUTIFY_FRAME_BROWSER", "C_BEAUTIFY_FRAME_STACK", "C_BEAUTIFY_FRAME_MBP_BLACK",
        "C_BEAUTIFY_FRAME_MBP_SILVER"
    ]
    static let presetFullKeys = [
        "C_BEAUTIFY_BG_TRANSPARENT", "C_BEAUTIFY_BG_WHITE", "C_BEAUTIFY_BG_SLATE",
        "C_BEAUTIFY_BG_OCEAN", "C_BEAUTIFY_BG_EMERALD", "C_BEAUTIFY_BG_SUNSET",
        "C_BEAUTIFY_BG_VIOLET", "C_BEAUTIFY_BG_DAWN", "C_BEAUTIFY_BG_AURORA",
        "C_BEAUTIFY_BG_MIST"
    ]
    static let presetShortKeys = [
        "C_BEAUTIFY_SHORT_TRANSPARENT", "C_BEAUTIFY_SHORT_WHITE", "C_BEAUTIFY_SHORT_SLATE",
        "C_BEAUTIFY_SHORT_OCEAN", "C_BEAUTIFY_SHORT_EMERALD", "C_BEAUTIFY_SHORT_SUNSET",
        "C_BEAUTIFY_SHORT_VIOLET", "C_BEAUTIFY_SHORT_DAWN", "C_BEAUTIFY_SHORT_AURORA",
        "C_BEAUTIFY_SHORT_MIST"
    ]
    static let paddingKeys = [
        "C_BEAUTIFY_PAD_COMPACT", "C_BEAUTIFY_PAD_STANDARD", "C_BEAUTIFY_PAD_WIDE"
    ]

    private let anno = AnnotationConfig.shared
    let previewCard = PreviewCardView()
    let swatchGrid = SwatchGridView()
    private let presetNameLabel = NSTextField(labelWithString: "")

    private lazy var enableCheck = option(title("C_BEAUTIFY_ENABLE"), action: #selector(updateControls))
    private lazy var framePopup = popup(Self.frameKeys.map(L10n.tr), selected: 0, action: #selector(updateControls))
    private lazy var paddingPopup = popup(Self.paddingKeys.map(L10n.tr), selected: 0, action: #selector(updateControls))
    private lazy var shadowCheck = option(title("C_BEAUTIFY_SHADOW"), action: #selector(updateControls))
    private lazy var roundCheck = option(title("C_BEAUTIFY_ROUND"), action: #selector(updateControls))

    override init() {
        super.init()
        spacing = 12

        previewCard.setAccessibilityElement(true)
        previewCard.setAccessibilityRole(.image)
        previewCard.setAccessibilityLabel(L10n.tr("P_TOOL_PREVIEW"))
        previewCard.translatesAutoresizingMaskIntoConstraints = false
        previewCard.widthAnchor.constraint(equalToConstant: rowWidth).isActive = true
        previewCard.heightAnchor.constraint(equalToConstant: 168).isActive = true
        addArrangedSubview(previewCard)

        addArrangedSubview(enableCheck)
        row(NSTextField(labelWithString: title("C_BEAUTIFY_FRAME")), framePopup)
        separator()

        presetNameLabel.textColor = .secondaryLabelColor
        presetNameLabel.alignment = .right
        row(NSTextField(labelWithString: title("C_BEAUTIFY_PRESET")), presetNameLabel)

        swatchGrid.translatesAutoresizingMaskIntoConstraints = false
        swatchGrid.widthAnchor.constraint(equalToConstant: rowWidth).isActive = true
        swatchGrid.heightAnchor.constraint(equalToConstant: 122).isActive = true
        swatchGrid.onSelect = { [weak self] preset in
            self?.selectPreset(preset)
        }
        setCustomSpacing(8, after: arrangedSubviews.last!)
        addArrangedSubview(swatchGrid)
        separator()

        row(NSTextField(labelWithString: title("C_BEAUTIFY_PAD")), paddingPopup)
        addArrangedSubview(shadowCheck)
        addArrangedSubview(roundCheck)

        refresh()
    }

    required init?(coder: NSCoder) { fatalError() }

    func refresh() {
        let prefs = anno.beautifyPrefs
        enableCheck.state = prefs.enabled ? .on : .off
        framePopup.selectItem(at: Int(prefs.frame))
        paddingPopup.selectItem(at: Int(prefs.padding))
        shadowCheck.state = prefs.shadow ? .on : .off
        roundCheck.state = prefs.round ? .on : .off
        presetNameLabel.stringValue = L10n.tr(Self.presetFullKeys[Int(prefs.preset)])
        swatchGrid.selectedPreset = Int(prefs.preset)
        previewCard.prefs = prefs
    }

    func selectPreset(_ preset: Int) {
        let clamped = min(max(preset, 0), Self.presetFullKeys.count - 1)
        anno.beautifyPreset = Int32(clamped)
        presetNameLabel.stringValue = L10n.tr(Self.presetFullKeys[clamped])
        swatchGrid.selectedPreset = clamped
        previewCard.prefs = anno.beautifyPrefs
    }

    @objc private func updateControls() {
        anno.beautifyEnabled = enableCheck.state == .on
        anno.beautifyFrame = Int32(max(0, framePopup.indexOfSelectedItem))
        anno.beautifyPadding = Int32(max(0, paddingPopup.indexOfSelectedItem))
        anno.beautifyShadow = shadowCheck.state == .on
        anno.beautifyRound = roundCheck.state == .on
        previewCard.prefs = anno.beautifyPrefs
    }

    override func resetPage() {
        anno.resetBeautifyDefaults()
        refresh()
    }

    final class PreviewCardView: NSView {
        var prefs = BeautifyPrefs() {
            didSet { renderIfNeeded(force: true) }
        }
        private var cachedKey = ""

        override init(frame: NSRect) {
            super.init(frame: frame)
            wantsLayer = true
            layer?.cornerRadius = 10
            layer?.masksToBounds = true
            layer?.borderWidth = 1
            layer?.contentsGravity = .resize
            AccessibilityStyle.observe(self, #selector(refreshBorder))
        }

        deinit { NSWorkspace.shared.notificationCenter.removeObserver(self) }

        @objc private func refreshBorder() {
            effectiveAppearance.performAsCurrentDrawingAppearance {
                layer?.borderWidth = AccessibilityStyle.increaseContrast ? 2 : 1
                layer?.borderColor = (AccessibilityStyle.increaseContrast ? NSColor.labelColor : .separatorColor).cgColor
            }
        }

        required init?(coder: NSCoder) { fatalError() }

        private var isDarkAppearance: Bool {
            effectiveAppearance.bestMatch(from: [.darkAqua, .aqua]) == .darkAqua
        }

        override func viewDidChangeEffectiveAppearance() {
            super.viewDidChangeEffectiveAppearance()
            renderIfNeeded(force: true)
        }

        override func viewDidMoveToWindow() {
            super.viewDidMoveToWindow()
            if window == nil {
                layer?.contents = nil
                cachedKey = ""
                return
            }
            renderIfNeeded(force: true)
        }

        override func layout() {
            super.layout()
            renderIfNeeded(force: false)
        }

        func renderIfNeeded(force: Bool) {
            guard window != nil, bounds.width >= 16, bounds.height >= 16 else { return }
            refreshBorder()
            let scale = window?.backingScaleFactor ?? NSScreen.main?.backingScaleFactor ?? 2
            let pw = max(32, Int((bounds.width * scale).rounded()))
            let ph = max(32, Int((bounds.height * scale).rounded()))
            let dark = isDarkAppearance
            let key = "\(prefs.preset)-\(prefs.padding)-\(prefs.frame)-\(prefs.shadow)-\(prefs.round)-\(dark)-\(pw)x\(ph)"
            guard force || key != cachedKey || layer?.contents == nil else { return }
            cachedKey = key
            layer?.contentsScale = scale
            layer?.contents = MicaSurface.renderBeautifyPreview(width: pw, height: ph, prefs: prefs, dark: dark)
        }
    }

    final class SwatchGridView: SwatchView {

        var selectedPreset = Int(BEAUTIFY_BG_OCEAN) {
            didSet { updateSelectionStates() }
        }
        var onSelect: ((Int) -> Void)?

        private struct CellViews {
            let card: NSView
            let label: NSTextField
            let item: Item
        }

        private let badge = NSTextField(labelWithString: "✓")
        private var cells = [CellViews]()
        private var renderedKey = ""

        override init(frame: NSRect) {
            super.init(frame: frame)
            wantsLayer = true
            for index in 0..<Int(BEAUTIFY_BG_COUNT) {
                let card = NSView()
                card.wantsLayer = true
                card.layer?.cornerRadius = 7
                card.layer?.masksToBounds = true
                card.layer?.contentsGravity = .resize

                let caption = NSTextField(labelWithString: L10n.tr(BeautifySettingsView.presetShortKeys[index]))
                caption.alignment = .center
                caption.font = .systemFont(ofSize: 11)
                caption.lineBreakMode = .byTruncatingTail
                caption.usesSingleLineMode = true

                addSubview(card)
                addSubview(caption)
                let item = Item(parent: self, label: L10n.tr(BeautifySettingsView.presetFullKeys[index])) { [weak self] in
                    self?.onSelect?(index)
                }
                item.setAccessibilityRole(.radioButton)
                cells.append(CellViews(card: card, label: caption, item: item))
            }
            setAccessibilityLabel(L10n.tr("C_BEAUTIFY_PRESET"))
            setAccessibilityChildren(cells.map(\.item))
            AccessibilityStyle.observe(self, #selector(updateSelectionStates))
            badge.wantsLayer = true
            badge.layer?.cornerRadius = 7
            badge.alignment = .center
            badge.font = .systemFont(ofSize: 10, weight: .bold)
            badge.textColor = .white
            addSubview(badge)
        }

        required init?(coder: NSCoder) { fatalError() }

        private var isDarkAppearance: Bool {
            effectiveAppearance.bestMatch(from: [.darkAqua, .aqua]) == .darkAqua
        }

        override func viewDidChangeEffectiveAppearance() {
            super.viewDidChangeEffectiveAppearance()
            renderedKey = ""
            renderSwatchesIfNeeded()
            updateSelectionStates()
        }

        override func viewDidMoveToWindow() {
            super.viewDidMoveToWindow()
            if window == nil {
                for cell in cells { cell.card.layer?.contents = nil }
                renderedKey = ""
                return
            }
            renderedKey = ""
            needsLayout = true
        }

        func cellRect(for index: Int) -> CGRect {
            let cols = 5
            let gapX: CGFloat = 10
            let gapY: CGFloat = 8
            let cellW = (bounds.width - CGFloat(cols - 1) * gapX) / CGFloat(cols)
            let cellH = (bounds.height - gapY) / 2
            let row = index / cols, col = index % cols
            return CGRect(x: CGFloat(col) * (cellW + gapX),
                          y: CGFloat(row) * (cellH + gapY),
                          width: cellW, height: cellH)
        }

        override func layout() {
            super.layout()
            guard bounds.width > 40, bounds.height > 40 else { return }
            for (index, item) in cells.enumerated() {
                let cell = cellRect(for: index)
                let cardRect = CGRect(x: cell.minX, y: cell.minY, width: cell.width, height: cell.height - 18)
                item.item.rect = cell
                item.card.frame = cardRect
                item.label.frame = CGRect(x: cell.minX - 2, y: cardRect.maxY + 2, width: cell.width + 4, height: 16)
            }
            renderSwatchesIfNeeded()
            updateSelectionStates()
        }

        private func renderSwatchesIfNeeded() {
            guard window != nil, bounds.width > 40, bounds.height > 40 else { return }
            let scale = window?.backingScaleFactor ?? NSScreen.main?.backingScaleFactor ?? 2
            let dark = isDarkAppearance
            let sample = cells[0].card.bounds
            let pw = max(24, Int((sample.width * scale).rounded()))
            let ph = max(20, Int((sample.height * scale).rounded()))
            let key = "\(dark)-\(pw)x\(ph)"
            guard key != renderedKey else { return }
            renderedKey = key
            for (index, item) in cells.enumerated() {
                item.card.layer?.contentsScale = scale
                item.card.layer?.contents = MicaSurface.renderBeautifySwatch(width: pw, height: ph,
                                                                             preset: Int32(index), dark: dark)
            }
        }

        @objc private func updateSelectionStates() {
            effectiveAppearance.performAsCurrentDrawingAppearance {
                let accent = NSColor.controlAccentColor.cgColor
                let border = (AccessibilityStyle.increaseContrast ? NSColor.labelColor : .separatorColor).cgColor
                badge.layer?.backgroundColor = accent
                for (index, item) in cells.enumerated() {
                    let selected = index == selectedPreset
                    item.item.setAccessibilitySelected(selected)
                    item.item.setAccessibilityValue(selected ? 1 : 0)
                    item.card.layer?.borderWidth = selected ? 2.5 : (AccessibilityStyle.increaseContrast ? 1.5 : 1)
                    item.card.layer?.borderColor = selected ? accent : border
                    if selected {
                        let frame = item.card.frame
                        let width = max(14, ceil(badge.fittingSize.width))
                        badge.frame = CGRect(x: frame.maxX - width - 4, y: frame.minY + 4, width: width, height: 14)
                    }
                    item.label.textColor = selected ? .controlAccentColor : .secondaryLabelColor
                }
            }
        }

        override func mouseDown(with event: NSEvent) {
            window?.makeFirstResponder(self)
            let p = convert(event.locationInWindow, from: nil)
            for index in 0..<Int(BEAUTIFY_BG_COUNT) where cellRect(for: index).contains(p) {
                onSelect?(index)
                return
            }
        }

        override func keyDown(with event: NSEvent) {
            let count = Int(BEAUTIFY_BG_COUNT)
            let next: Int
            switch Int(event.keyCode) {
            case kVK_Space, kVK_Return, kVK_ANSI_KeypadEnter:
                onSelect?(selectedPreset)
                return
            case kVK_LeftArrow: next = max(0, selectedPreset - 1)
            case kVK_RightArrow: next = min(count - 1, selectedPreset + 1)
            case kVK_UpArrow: next = selectedPreset >= 5 ? selectedPreset - 5 : selectedPreset
            case kVK_DownArrow: next = selectedPreset + 5 < count ? selectedPreset + 5 : selectedPreset
            default:
                super.keyDown(with: event)
                return
            }
            if next != selectedPreset {
                onSelect?(next)
            }
        }
    }
}
