import AppKit

final class PinSettingsView: SettingsPage {
    private let pins = PinConfig.shared
    private lazy var top = option(title("G_PIN_TOP"), action: #selector(toggleTop))
    private lazy var frameOption = option(title("G_PIN_FRAME"), action: #selector(toggleFrame))

    override init() {
        super.init()
        addArrangedSubview(top)
        addArrangedSubview(frameOption)
        NotificationCenter.default.addObserver(self, selector: #selector(refresh),
                                               name: .micaConfigDidChange, object: pins)
        refresh()
    }

    required init?(coder: NSCoder) { fatalError() }

    @objc private func refresh() {
        top.state = pins.pinTop ? .on : .off
        frameOption.state = pins.pinFrame ? .on : .off
    }

    @objc private func toggleTop() { pins.pinTop = top.state == .on }
    @objc private func toggleFrame() { pins.pinFrame = frameOption.state == .on }
    override func resetPage() { pins.resetDefaults() }
}
