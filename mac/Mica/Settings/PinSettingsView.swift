import AppKit

private final class SettingsSlider: NSSlider {
    override var canBecomeKeyView: Bool { isEnabled && !isHiddenOrHasHiddenAncestor }
}

final class PinSettingsView: SettingsPage {
    var onClearRecall: (() -> Void)?
    private let pins = PinConfig.shared
    private let shelf = ShelfConfig.shared
    private lazy var top = option(title("G_PIN_TOP"), action: #selector(toggleTop))
    private lazy var borderOption = option(title("G_PIN_BORDER"), action: #selector(toggleBorder))
    private lazy var shadowOption = option(title("G_PIN_SHADOW"), action: #selector(toggleShadow))
    private lazy var recallOption = option(title("P_RECALL"), action: #selector(toggleRecall))
    private lazy var clearRecall = actionButton(title("P_RECALL_CLEAR"), action: #selector(clearPinRecall))
    private lazy var shelfEnabled = option(title("G_SHELF_ENABLED"), action: #selector(updateShelf))
    private lazy var shelfAuto = option(title("G_SHELF_AUTO"), action: #selector(updateShelf))
    private let maximum = SettingsSlider(value: 24, minValue: 5, maxValue: 100, target: nil, action: nil)
    let maximumValue = NSTextField(labelWithString: "24")

    override init() {
        super.init()
        addArrangedSubview(top)
        addArrangedSubview(borderOption)
        addArrangedSubview(shadowOption)
        row(recallOption, clearRecall)
        separator()
        addArrangedSubview(NSTextField(labelWithString: title("P_SHELF_HEAD")))
        addArrangedSubview(shelfEnabled)
        addArrangedSubview(shelfAuto)
        maximum.numberOfTickMarks = 20
        maximum.allowsTickMarkValuesOnly = false
        maximum.target = self
        maximum.action = #selector(updateMaximum)
        maximum.setAccessibilityLabel(title("G_SHELF_MAX"))
        let maximumLabel = NSTextField(labelWithString: title("G_SHELF_MAX"))
        maximumValue.alignment = .right
        maximumValue.widthAnchor.constraint(greaterThanOrEqualToConstant: 34).isActive = true
        maximumValue.setAccessibilityTitleUIElement(maximumLabel)
        let maximumRow = NSStackView(views: [maximumLabel, NSView(), maximum, maximumValue])
        maximumRow.alignment = .centerY
        maximumRow.widthAnchor.constraint(equalToConstant: rowWidth - 4).isActive = true
        addArrangedSubview(maximumRow)
        NotificationCenter.default.addObserver(self, selector: #selector(refresh),
                                               name: .micaConfigDidChange, object: nil)
        refresh()
    }

    required init?(coder: NSCoder) { fatalError() }

    deinit { NotificationCenter.default.removeObserver(self) }

    @objc private func refresh() {
        top.state = pins.pinTop ? .on : .off
        borderOption.state = pins.pinBorder ? .on : .off
        shadowOption.state = pins.pinShadow ? .on : .off
        recallOption.state = pins.pinRecall ? .on : .off
        shelfEnabled.state = shelf.enabled ? .on : .off
        shelfAuto.state = shelf.autoCapture ? .on : .off
        maximum.integerValue = shelf.maximum
        maximumValue.stringValue = "\(shelf.maximum)"
    }

    @objc private func toggleTop() { pins.pinTop = top.state == .on }
    @objc private func toggleBorder() { pins.pinBorder = borderOption.state == .on }
    @objc private func toggleShadow() { pins.pinShadow = shadowOption.state == .on }
    @objc private func toggleRecall() { pins.pinRecall = recallOption.state == .on }
    @objc private func clearPinRecall() { onClearRecall?() }
    @objc private func updateShelf() {
        shelf.enabled = shelfEnabled.state == .on
        shelf.autoCapture = shelfAuto.state == .on
    }
    @objc private func updateMaximum() {
        shelf.maximum = maximum.integerValue
        maximumValue.stringValue = "\(shelf.maximum)"
    }
    override func resetPage() { pins.resetDefaults(); shelf.resetDefaults(); refresh() }
}
