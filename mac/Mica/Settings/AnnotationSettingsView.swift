import AppKit
import Carbon

final class AnnotationSettingsView: SettingsPage {
    private let anno = AnnotationConfig.shared
    private let reeditModes: [AnnotationConfig.Reedit] = [.on, .off, .never, .textOnly]
    private let cursorModes: [AnnotationConfig.PenCursor] = [.crossDot, .cross, .dot]

    private lazy var sameColorCheck = option(title("P_ANNO_SAME_COLOR"), action: #selector(updateSettings))
    private lazy var editPaletteButton = SettingsButton(title: title("P_ANNO_EDIT_PALETTE") + "…",
                                                  target: self, action: #selector(openPaletteSheet))
    private lazy var reeditPopup = popup(
        ["P_ANNO_REEDIT_ON", "P_ANNO_REEDIT_OFF", "P_ANNO_REEDIT_NEVER", "P_ANNO_REEDIT_TEXT"].map(L10n.tr),
        selected: 0, action: #selector(updateSettings)
    )
    private lazy var quickMarkPopup = popup(
        ["P_ANNO_QUICK_ON", "P_ANNO_QUICK_OFF"].map(L10n.tr),
        selected: 0, action: #selector(updateSettings)
    )
    private lazy var penCursorPopup = popup(
        ["P_ANNO_CUR_CROSS_DOT", "P_ANNO_CUR_CROSS", "P_ANNO_CUR_DOT"].map(L10n.tr),
        selected: 0, action: #selector(updateSettings)
    )
    private lazy var rememberToolCheck = option(title("P_ANNO_CAP_REMEMBER"), action: #selector(updateSettings))
    private lazy var clipSelectionCheck = option(title("P_ANNO_CLIP_SEL"), action: #selector(updateSettings))
    private lazy var recognizePenShapesCheck = option(title("MAC_ANNO_SHAPE_RECOGNIZE"), action: #selector(updateSettings))

    override init() {
        super.init()
        sameColorCheck.toolTip = L10n.tr("P_ANNO_SAME_COLOR_TIP")
        editPaletteButton.isBordered = false
        editPaletteButton.contentTintColor = .linkColor
        reeditPopup.toolTip = L10n.tr("P_ANNO_REEDIT_TIP")
        quickMarkPopup.toolTip = L10n.tr("MAC_ANNO_QUICK_MARK_TIP")
        penCursorPopup.toolTip = L10n.tr("P_ANNO_PEN_CURSOR_TIP")
        rememberToolCheck.toolTip = L10n.tr("MAC_ANNO_CAP_REMEMBER_TIP")
        clipSelectionCheck.toolTip = L10n.tr("MAC_ANNO_CLIP_SEL_TIP")
        recognizePenShapesCheck.toolTip = L10n.tr("MAC_ANNO_SHAPE_RECOGNIZE_TIP")

        row(sameColorCheck, editPaletteButton)
        row(NSTextField(labelWithString: title("P_ANNO_REEDIT")), reeditPopup)
        row(NSTextField(labelWithString: title("P_ANNO_QUICK_MARK")), quickMarkPopup)
        row(NSTextField(labelWithString: title("P_ANNO_PEN_CURSOR")), penCursorPopup)
        separator()
        addArrangedSubview(rememberToolCheck)
        addArrangedSubview(clipSelectionCheck)
        addArrangedSubview(recognizePenShapesCheck)
        refresh()
    }

    required init?(coder: NSCoder) { fatalError() }

    func refresh() {
        sameColorCheck.state = anno.sameColor ? .on : .off
        reeditPopup.selectItem(at: reeditModes.firstIndex(of: anno.reedit) ?? 0)
        quickMarkPopup.selectItem(at: anno.quickMark ? 0 : 1)
        penCursorPopup.selectItem(at: cursorModes.firstIndex(of: anno.penCursor) ?? 0)
        rememberToolCheck.state = anno.rememberTool ? .on : .off
        clipSelectionCheck.state = anno.clipSelection ? .on : .off
        recognizePenShapesCheck.state = anno.recognizePenShapes ? .on : .off
    }

    @objc private func updateSettings() {
        anno.sameColor = sameColorCheck.state == .on
        anno.reedit = reeditModes[max(0, reeditPopup.indexOfSelectedItem)]
        anno.quickMark = quickMarkPopup.indexOfSelectedItem == 0
        anno.penCursor = cursorModes[max(0, penCursorPopup.indexOfSelectedItem)]
        anno.rememberTool = rememberToolCheck.state == .on
        anno.clipSelection = clipSelectionCheck.state == .on
        anno.recognizePenShapes = recognizePenShapesCheck.state == .on
    }

    override func resetPage() {
        anno.resetAnnotationPageDefaults()
        refresh()
    }

    @objc private func openPaletteSheet() {
        guard let hostWindow = window, hostWindow.attachedSheet == nil else { return }
        let editor = PaletteEditorView(common: anno.commonPalette, marker: anno.markerPalette) { [weak self] common, marker in
            self?.anno.commonPalette = common
            self?.anno.markerPalette = marker
        }
        let sheet = SettingsWindow(contentRect: CGRect(origin: .zero, size: editor.fittingSize),
                             styleMask: [.titled], backing: .buffered, defer: false)
        sheet.isReleasedWhenClosed = false
        sheet.autorecalculatesKeyViewLoop = true
        sheet.initialFirstResponder = editor.canvas
        sheet.contentView = editor
        sheet.setContentSize(editor.fittingSize)
        hostWindow.beginSheet(sheet)
        sheet.makeFirstResponder(editor.canvas)
    }

    // MARK: - Dual Palette Editor Sheet (Common 1..12 & Highlighter 1..12)

    final class PaletteEditorView: NSStackView {
        static let minColors = 1
        static let maxColors = 12

        private(set) var drafts: [[UInt32]]
        private(set) var selectedGroup = 0
        private(set) var selectedIndex = 0
        let canvas = SwatchCanvasView()
        private let onCommit: ([UInt32], [UInt32]) -> Void
        private var activeColorPanel: NSColorPanel?

        init(common: [UInt32], marker: [UInt32], onCommit: @escaping ([UInt32], [UInt32]) -> Void) {
            self.drafts = [
                Array(common.prefix(Self.maxColors)),
                Array(marker.prefix(Self.maxColors))
            ]
            self.onCommit = onCommit
            super.init(frame: .zero)
            orientation = .vertical
            alignment = .leading
            spacing = 12
            edgeInsets = NSEdgeInsets(top: 18, left: 20, bottom: 18, right: 20)

            let titleLabel = NSTextField(labelWithString: L10n.tr("P_ANNO_EDIT_PALETTE"))
            titleLabel.font = .boldSystemFont(ofSize: 14)
            addArrangedSubview(titleLabel)

            canvas.owner = self
            canvas.translatesAutoresizingMaskIntoConstraints = false
            canvas.widthAnchor.constraint(equalToConstant: 420).isActive = true
            canvas.heightAnchor.constraint(equalToConstant: 256).isActive = true
            addArrangedSubview(canvas)

            let hint = NSTextField(wrappingLabelWithString: L10n.tr("P_PAL_HINT"))
            hint.font = .systemFont(ofSize: 12)
            hint.textColor = .secondaryLabelColor
            hint.preferredMaxLayoutWidth = 420
            addArrangedSubview(hint)

            let resetButton = SettingsButton(title: L10n.tr("DEFAULTS"), target: self, action: #selector(handleReset))
            let cancelButton = SettingsButton(title: L10n.tr("TR_CANCEL"), target: self, action: #selector(handleCancel))
            cancelButton.keyEquivalent = "\u{1b}"
            let okButton = SettingsButton(title: L10n.tr("OK_BTN"), target: self, action: #selector(handleOK))
            okButton.keyEquivalent = "\r"
            okButton.bezelColor = .controlAccentColor

            let footer = NSStackView(views: [resetButton, NSView(), cancelButton, okButton])
            footer.alignment = .centerY
            footer.spacing = 8
            footer.widthAnchor.constraint(greaterThanOrEqualToConstant: 420).isActive = true
            addArrangedSubview(footer)
            canvas.syncLayers()
        }

        required init?(coder: NSCoder) { fatalError() }

        @discardableResult
        func addColor(group: Int, rgb: UInt32? = nil) -> Bool {
            guard (0...1).contains(group), drafts[group].count < Self.maxColors else { return false }
            let fallback: UInt32 = group == 0 ? 0x2563EB : 0xFFFF00
            let seed = rgb ?? drafts[group].last ?? fallback
            drafts[group].append(seed & 0xffffff)
            selectedGroup = group
            selectedIndex = drafts[group].count - 1
            canvas.syncLayers()
            return true
        }

        @discardableResult
        func removeColor(group: Int, index: Int? = nil) -> Bool {
            guard (0...1).contains(group), drafts[group].count > Self.minColors else { return false }
            let target = index ?? (selectedGroup == group ? selectedIndex : drafts[group].count - 1)
            guard drafts[group].indices.contains(target) else { return false }
            drafts[group].remove(at: target)
            clampSelection()
            canvas.syncLayers()
            return true
        }

        @discardableResult
        func setColor(group: Int, index: Int, rgb: UInt32) -> Bool {
            guard (0...1).contains(group), drafts[group].indices.contains(index) else { return false }
            drafts[group][index] = rgb & 0xffffff
            selectedGroup = group
            selectedIndex = index
            canvas.syncLayers()
            return true
        }

        @discardableResult
        func moveColor(group: Int, from: Int, to: Int) -> Bool {
            guard (0...1).contains(group),
                  drafts[group].indices.contains(from),
                  drafts[group].indices.contains(to),
                  from != to else { return false }
            let moved = drafts[group].remove(at: from)
            drafts[group].insert(moved, at: to)
            selectedGroup = group
            selectedIndex = to
            canvas.syncLayers()
            return true
        }

        func selectSwatch(group: Int, index: Int) {
            guard (0...1).contains(group), drafts[group].indices.contains(index) else { return }
            selectedGroup = group
            selectedIndex = index
            canvas.syncLayers()
        }

        func resetDraft() {
            drafts = [AnnotationConfig.defaultCommonPalette, AnnotationConfig.defaultMarkerPalette]
            clampSelection()
            canvas.syncLayers()
        }

        func apply() {
            onCommit(drafts[0], drafts[1])
        }

        private func clampSelection() {
            selectedGroup = min(max(selectedGroup, 0), 1)
            selectedIndex = min(max(selectedIndex, 0), drafts[selectedGroup].count - 1)
        }

        fileprivate func pickColorInteractive(group: Int, index: Int) {
            selectSwatch(group: group, index: index)
            let rgb = drafts[group][index]
            let panel = NSColorPanel.shared
            panel.showsAlpha = false
            panel.setTarget(self)
            panel.setAction(nil)
            panel.color = Self.nsColor(rgb)
            panel.setAction(#selector(colorPanelChanged(_:)))
            panel.orderFront(nil)
            activeColorPanel = panel
        }

        @objc private func colorPanelChanged(_ sender: NSColorPanel) {
            guard let srgb = sender.color.usingColorSpace(.sRGB) else { return }
            let comps = [srgb.redComponent, srgb.greenComponent, srgb.blueComponent]
            let rgb = comps.reduce(UInt32(0)) { ($0 << 8) | UInt32((min(1, max(0, $1)) * 255).rounded()) }
            _ = setColor(group: selectedGroup, index: selectedIndex, rgb: rgb)
        }

        func dismissColorPanel() {
            guard let panel = activeColorPanel else { return }
            panel.setTarget(nil)
            panel.setAction(nil)
            panel.orderOut(nil)
            activeColorPanel = nil
        }

        @objc private func handleReset() {
            dismissColorPanel()
            resetDraft()
        }

        @objc private func handleCancel() {
            dismissColorPanel()
            if let window { window.sheetParent?.endSheet(window, returnCode: .cancel) }
        }

        @objc private func handleOK() {
            dismissColorPanel()
            apply()
            if let window { window.sheetParent?.endSheet(window, returnCode: .OK) }
        }

        static func nsColor(_ rgb: UInt32) -> NSColor {
            NSColor(srgbRed: CGFloat((rgb >> 16) & 255) / 255,
                    green: CGFloat((rgb >> 8) & 255) / 255,
                    blue: CGFloat(rgb & 255) / 255,
                    alpha: 1)
        }
    }

    // Layer-backed palette editor canvas (zero override func draw(_:))
    final class SwatchCanvasView: SwatchView {
        weak var owner: PaletteEditorView?

        private enum Hit: Equatable {
            case none
            case swatch(group: Int, index: Int)
            case add(group: Int)
            case trash(group: Int)
        }

        private struct GroupViews {
            let card: NSView
            let header: NSTextField
            let divider: NSView
            let addBox: NSView
            let addIcon: NSImageView
            let trashBox: NSView
            let trashIcon: NSImageView
            let rings: [CALayer]
            let dots: [CALayer]
        }

        private var groups = [GroupViews]()
        private var elements = [[Item]]()
        private let ghostRing = CALayer()
        private let ghostDot = CALayer()

        private var downHit: Hit = .none
        private var pressPoint: CGPoint = .zero
        private var dragPoint: CGPoint = .zero
        private var isDragging = false
        private var dragDestination: Int?
        private var dragOverTrash = false

        private let cardHeight: CGFloat = 122
        private let cardGap: CGFloat = 12
        private let swatchSide: CGFloat = 30

        override init(frame: NSRect) {
            super.init(frame: frame)
            wantsLayer = true
            let symCfg = NSImage.SymbolConfiguration(pointSize: 12, weight: .medium)
            let plusImg = NSImage(systemSymbolName: "plus", accessibilityDescription: L10n.tr("MAC_PAL_ADD"))?
                .withSymbolConfiguration(symCfg)
            let trashImg = NSImage(systemSymbolName: "trash", accessibilityDescription: L10n.tr("MAC_PAL_REMOVE"))?
                .withSymbolConfiguration(symCfg)

            setAccessibilityLabel(L10n.tr("P_ANNO_EDIT_PALETTE"))
            AccessibilityStyle.observe(self, #selector(syncLayers))
            for group in 0...1 {
                var items = (0..<PaletteEditorView.maxColors).map { slot in
                    Item(parent: self, label: "") { [weak self] in
                        self?.owner?.pickColorInteractive(group: group, index: slot)
                    }
                }
                let name = L10n.tr(group == 0 ? "P_PAL_COMMON" : "P_PAL_MARKER")
                items.append(Item(parent: self, label: name + " " + L10n.tr("MAC_PAL_ADD")) { [weak self] in
                    self?.activate(.add(group: group))
                })
                items.append(Item(parent: self, label: name + " " + L10n.tr("MAC_PAL_REMOVE")) { [weak self] in
                    self?.activate(.trash(group: group))
                })
                elements.append(items)
                let card = NSView()
                card.wantsLayer = true
                card.layer?.cornerRadius = 10
                card.layer?.borderWidth = 1
                addSubview(card)

                let header = NSTextField(labelWithString: "")
                header.font = .systemFont(ofSize: 13, weight: .semibold)
                addSubview(header)

                let divider = NSView()
                divider.wantsLayer = true
                addSubview(divider)

                let addBox = NSView()
                addBox.wantsLayer = true
                addBox.layer?.cornerRadius = 6
                addBox.layer?.borderWidth = 1
                addBox.toolTip = L10n.tr("MAC_PAL_ADD")
                addSubview(addBox)

                let addIcon = NSImageView()
                addIcon.image = plusImg
                addSubview(addIcon)

                let trashBox = NSView()
                trashBox.wantsLayer = true
                trashBox.layer?.cornerRadius = 6
                trashBox.layer?.borderWidth = 1
                trashBox.toolTip = L10n.tr("MAC_PAL_REMOVE")
                addSubview(trashBox)

                let trashIcon = NSImageView()
                trashIcon.image = trashImg
                addSubview(trashIcon)

                var rings = [CALayer]()
                var dots = [CALayer]()
                for _ in 0..<PaletteEditorView.maxColors {
                    let ring = CALayer()
                    ring.cornerRadius = (swatchSide + 6) / 2
                    ring.borderWidth = 2
                    ring.isHidden = true
                    layer?.addSublayer(ring)
                    rings.append(ring)

                    let dot = CALayer()
                    dot.cornerRadius = swatchSide / 2
                    dot.borderWidth = 1
                    dot.isHidden = true
                    layer?.addSublayer(dot)
                    dots.append(dot)
                }
                groups.append(GroupViews(card: card, header: header, divider: divider,
                                         addBox: addBox, addIcon: addIcon,
                                         trashBox: trashBox, trashIcon: trashIcon,
                                         rings: rings, dots: dots))
            }

            ghostRing.cornerRadius = (swatchSide + 6) / 2
            ghostRing.borderWidth = 2
            ghostRing.isHidden = true
            layer?.addSublayer(ghostRing)

            ghostDot.cornerRadius = swatchSide / 2
            ghostDot.borderWidth = 1
            ghostDot.isHidden = true
            layer?.addSublayer(ghostDot)
        }

        required init?(coder: NSCoder) { fatalError() }

        private func cardRect(_ group: Int) -> CGRect {
            let w = bounds.width > 0 ? bounds.width : 420
            return CGRect(x: 0, y: CGFloat(group) * (cardHeight + cardGap), width: w, height: cardHeight)
        }

        private func trashRect(_ group: Int) -> CGRect {
            let card = cardRect(group)
            return CGRect(x: card.maxX - 14 - 26, y: card.minY + 10, width: 26, height: 24)
        }

        private func addRect(_ group: Int) -> CGRect {
            let trash = trashRect(group)
            return CGRect(x: trash.minX - 6 - 26, y: trash.minY, width: 26, height: 24)
        }

        func swatchRect(group: Int, slot: Int) -> CGRect {
            let card = cardRect(group)
            let cols = 6
            let gapX: CGFloat = 36
            let totalW = CGFloat(cols) * swatchSide + CGFloat(cols - 1) * gapX
            let startX = card.minX + (card.width - totalW) / 2
            let startY = card.minY + 44
            let row = slot / cols, col = slot % cols
            return CGRect(x: startX + CGFloat(col) * (swatchSide + gapX),
                          y: startY + CGFloat(row) * (swatchSide + 10),
                          width: swatchSide, height: swatchSide)
        }

        override func viewDidChangeEffectiveAppearance() {
            super.viewDidChangeEffectiveAppearance()
            syncLayers()
        }

        override func layout() {
            super.layout()
            syncLayers()
        }

        @objc func syncLayers() {
            guard let owner else { return }
            var children = [Item]()
            let titles = [L10n.tr("P_PAL_COMMON"), L10n.tr("P_PAL_MARKER")]
            CATransaction.begin()
            CATransaction.setDisableActions(true)
            effectiveAppearance.performAsCurrentDrawingAppearance {
                let cardBg = NSColor.controlBackgroundColor.cgColor
                let winBg = NSColor.windowBackgroundColor.cgColor
                let sep = (AccessibilityStyle.increaseContrast ? NSColor.labelColor : .separatorColor).cgColor
                let accent = NSColor.controlAccentColor.cgColor
                let dangerFill = NSColor.systemRed.withAlphaComponent(0.16).cgColor
                let dangerStroke = NSColor.systemRed.cgColor

                for g in 0...1 {
                    let gv = groups[g]
                    let card = cardRect(g)
                    gv.card.frame = card
                    gv.card.layer?.backgroundColor = cardBg
                    gv.card.layer?.borderColor = sep
                    gv.card.layer?.borderWidth = AccessibilityStyle.increaseContrast ? 1.5 : 1

                    let colors = owner.drafts[g]
                    gv.header.stringValue = "\(titles[g])  (\(colors.count)/\(PaletteEditorView.maxColors))"
                    gv.header.frame = CGRect(x: card.minX + 14, y: card.minY + 12, width: card.width - 96, height: 20)

                    gv.divider.frame = CGRect(x: card.minX + 14, y: card.minY + 38, width: card.width - 28, height: 1)
                    gv.divider.layer?.backgroundColor = sep

                    let addFrame = addRect(g)
                    let trashFrame = trashRect(g)
                    let canAdd = colors.count < PaletteEditorView.maxColors
                    let canDel = colors.count > PaletteEditorView.minColors
                    let add = elements[g][PaletteEditorView.maxColors], remove = elements[g].last!
                    add.rect = addFrame
                    remove.rect = trashFrame
                    add.setAccessibilityEnabled(canAdd)
                    remove.setAccessibilityEnabled(canDel)
                    let trashHot: Bool
                    if case .swatch(let dg, _) = downHit, isDragging, dg == g, dragOverTrash, canDel {
                        trashHot = true
                    } else {
                        trashHot = false
                    }

                    gv.addBox.frame = addFrame
                    gv.addBox.layer?.backgroundColor = winBg
                    gv.addBox.layer?.borderColor = sep
                    gv.addIcon.frame = addFrame.insetBy(dx: 5, dy: 4)
                    gv.addIcon.contentTintColor = canAdd ? .labelColor : .tertiaryLabelColor

                    gv.trashBox.frame = trashFrame
                    gv.trashBox.layer?.backgroundColor = trashHot ? dangerFill : winBg
                    gv.trashBox.layer?.borderColor = trashHot ? dangerStroke : sep
                    gv.trashIcon.frame = trashFrame.insetBy(dx: 5, dy: 4)
                    gv.trashIcon.contentTintColor = !canDel ? .tertiaryLabelColor : (trashHot ? .systemRed : .labelColor)

                    for slot in 0..<PaletteEditorView.maxColors {
                        guard slot < colors.count else {
                            gv.rings[slot].isHidden = true
                            gv.dots[slot].isHidden = true
                            continue
                        }
                        let rect = swatchRect(group: g, slot: slot)
                        let isSource: Bool
                        let isDest: Bool
                        if case .swatch(let dg, let di) = downHit, isDragging, dg == g {
                            isSource = di == slot
                            isDest = !dragOverTrash && dragDestination == slot && dragDestination != di
                        } else {
                            isSource = false
                            isDest = false
                        }
                        let isSelected = (owner.selectedGroup == g && owner.selectedIndex == slot) || isDest
                        let c = PaletteEditorView.nsColor(colors[slot])
                        let item = elements[g][slot]
                        item.rect = rect
                        item.setAccessibilityLabel("\(titles[g]) \(slot + 1)")
                        item.setAccessibilityValue(String(format: "#%06X", colors[slot]))
                        item.setAccessibilitySelected(isSelected)
                        children.append(item)

                        gv.dots[slot].isHidden = false
                        gv.dots[slot].frame = rect
                        gv.dots[slot].backgroundColor = (isSource ? c.withAlphaComponent(0.35) : c).cgColor
                        gv.dots[slot].borderColor = sep

                        gv.rings[slot].isHidden = !isSelected
                        gv.rings[slot].frame = rect.insetBy(dx: -3, dy: -3)
                        gv.rings[slot].borderColor = accent
                    }
                    children.append(contentsOf: [add, remove])
                }
                setAccessibilityChildren(children)

                if case .swatch(let dg, let di) = downHit, isDragging, owner.drafts[dg].indices.contains(di) {
                    let ghostRect = CGRect(x: dragPoint.x - swatchSide / 2, y: dragPoint.y - swatchSide / 2,
                                           width: swatchSide, height: swatchSide)
                    ghostDot.isHidden = false
                    ghostDot.frame = ghostRect
                    ghostDot.backgroundColor = PaletteEditorView.nsColor(owner.drafts[dg][di]).cgColor
                    ghostDot.borderColor = sep
                    ghostRing.isHidden = false
                    ghostRing.frame = ghostRect.insetBy(dx: -3, dy: -3)
                    ghostRing.borderColor = accent
                } else {
                    ghostDot.isHidden = true
                    ghostRing.isHidden = true
                }
            }
            CATransaction.commit()
        }

        private func hitTestPoint(_ p: CGPoint) -> Hit {
            guard let owner else { return .none }
            for g in 0...1 {
                if addRect(g).contains(p) { return .add(group: g) }
                if trashRect(g).contains(p) { return .trash(group: g) }
                for i in 0..<owner.drafts[g].count where swatchRect(group: g, slot: i).contains(p) {
                    return .swatch(group: g, index: i)
                }
            }
            return .none
        }

        private func nearestSlot(in group: Int, to point: CGPoint) -> Int? {
            guard let owner, !owner.drafts[group].isEmpty else { return nil }
            var best = 0
            var bestDist = CGFloat.greatestFiniteMagnitude
            for i in 0..<owner.drafts[group].count {
                let rect = swatchRect(group: group, slot: i)
                let dx = point.x - rect.midX, dy = point.y - rect.midY
                let d2 = dx * dx + dy * dy
                if d2 < bestDist {
                    bestDist = d2
                    best = i
                }
            }
            return best
        }

        override func mouseDown(with event: NSEvent) {
            window?.makeFirstResponder(self)
            let p = convert(event.locationInWindow, from: nil)
            downHit = hitTestPoint(p)
            pressPoint = p
            dragPoint = p
            isDragging = false
            dragDestination = nil
            dragOverTrash = false
            if case .swatch(let g, let i) = downHit {
                owner?.selectSwatch(group: g, index: i)
            }
            syncLayers()
        }

        override func mouseDragged(with event: NSEvent) {
            guard case .swatch(let g, let i) = downHit, let owner else { return }
            let p = convert(event.locationInWindow, from: nil)
            if !isDragging && (abs(p.x - pressPoint.x) >= 4 || abs(p.y - pressPoint.y) >= 4) {
                isDragging = true
                dragDestination = i
            }
            guard isDragging else { return }
            dragPoint = p
            dragOverTrash = owner.drafts[g].count > PaletteEditorView.minColors &&
                trashRect(g).insetBy(dx: -6, dy: -6).contains(p)
            dragDestination = dragOverTrash ? nil : nearestSlot(in: g, to: p)
            syncLayers()
        }

        override func mouseUp(with event: NSEvent) {
            guard let owner else { return }
            let p = convert(event.locationInWindow, from: nil)
            let initial = downHit
            let wasDragging = isDragging
            let overTrash = dragOverTrash
            let destination = dragDestination
            downHit = .none
            isDragging = false
            dragOverTrash = false
            dragDestination = nil

            if wasDragging, case .swatch(let g, let i) = initial {
                if overTrash {
                    _ = owner.removeColor(group: g, index: i)
                } else if let destination, destination != i {
                    _ = owner.moveColor(group: g, from: i, to: destination)
                } else {
                    syncLayers()
                }
                return
            }

            let upHit = hitTestPoint(p)
            guard initial != .none, initial == upHit else {
                syncLayers()
                return
            }
            activate(upHit)
        }

        private func activate(_ hit: Hit) {
            guard let owner else { return }
            switch hit {
            case .swatch(let g, let i):
                owner.pickColorInteractive(group: g, index: i)
            case .add(let g):
                if owner.addColor(group: g) {
                    owner.pickColorInteractive(group: g, index: owner.drafts[g].count - 1)
                }
            case .trash(let g):
                owner.removeColor(group: g, index: owner.drafts[g].count - 1)
            case .none:
                break
            }
        }

        override func keyDown(with event: NSEvent) {
            guard let owner else { return }
            let g = owner.selectedGroup
            let count = owner.drafts[g].count
            let idx = owner.selectedIndex
            let option = event.modifierFlags.contains(.option)
            switch Int(event.keyCode) {
            case kVK_LeftArrow:
                let next = max(0, idx - 1)
                if option && next != idx {
                    _ = owner.moveColor(group: g, from: idx, to: next)
                } else {
                    owner.selectSwatch(group: g, index: next)
                }
            case kVK_RightArrow:
                let next = min(count - 1, idx + 1)
                if option && next != idx {
                    _ = owner.moveColor(group: g, from: idx, to: next)
                } else {
                    owner.selectSwatch(group: g, index: next)
                }
            case kVK_UpArrow:
                if idx >= 6 {
                    owner.selectSwatch(group: g, index: idx - 6)
                } else if g == 1 {
                    owner.selectSwatch(group: 0, index: min(idx, owner.drafts[0].count - 1))
                }
            case kVK_DownArrow:
                if idx + 6 < count {
                    owner.selectSwatch(group: g, index: idx + 6)
                } else if g == 0 {
                    owner.selectSwatch(group: 1, index: min(idx, owner.drafts[1].count - 1))
                }
            case kVK_Delete, kVK_ForwardDelete:
                _ = owner.removeColor(group: g, index: idx)
            case kVK_ANSI_Equal, kVK_ANSI_KeypadPlus:
                activate(.add(group: g))
            case kVK_Space, kVK_Return, kVK_ANSI_KeypadEnter:
                owner.pickColorInteractive(group: g, index: idx)
            default:
                super.keyDown(with: event)
            }
        }
    }
}
