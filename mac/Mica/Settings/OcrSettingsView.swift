import AppKit

final class OcrSettingsView: SettingsPage {
    private(set) lazy var captureOption = option(title("C_CAPTURE_LIVE_TEXT"), action: #selector(toggleCapture))
    private(set) lazy var pinOption = option(title("G_PIN_LIVE_TEXT"), action: #selector(togglePin))
    private(set) lazy var qrOption = option(title("MAC_QR_DETECT"), action: #selector(toggleQr))
    private(set) lazy var privacyRange = popup([L10n.tr("PRIVACY_KEYWORDS"), L10n.tr("PRIVACY_LINE")], selected: 0,
                                                action: #selector(setPrivacyRange))
    private let ocr = OcrConfig.shared

    override init() {
        super.init()
        let description = NSTextField(wrappingLabelWithString: L10n.tr("MAC_OCR_ENGINE_DESC"))
        description.font = .systemFont(ofSize: 12)
        description.textColor = .secondaryLabelColor
        description.widthAnchor.constraint(equalToConstant: rowWidth).isActive = true
        addArrangedSubview(description)

        addArrangedSubview(captureOption)
        let captureTip = NSTextField(wrappingLabelWithString: L10n.tr("MAC_CAPTURE_LIVE_TEXT_TIP"))
        captureTip.font = .systemFont(ofSize: 12)
        captureTip.textColor = .secondaryLabelColor
        captureTip.widthAnchor.constraint(equalToConstant: rowWidth - 20).isActive = true
        addArrangedSubview(captureTip)

        addArrangedSubview(pinOption)

        addArrangedSubview(qrOption)
        let qrTip = NSTextField(wrappingLabelWithString: L10n.tr("MAC_QR_DETECT_TIP"))
        qrTip.font = .systemFont(ofSize: 12)
        qrTip.textColor = .secondaryLabelColor
        qrTip.widthAnchor.constraint(equalToConstant: rowWidth - 20).isActive = true
        addArrangedSubview(qrTip)

        privacyRange.widthAnchor.constraint(equalToConstant: 190).isActive = true
        row(NSTextField(labelWithString: title("PRIVACY_BODY")), privacyRange)

        NotificationCenter.default.addObserver(self, selector: #selector(refresh),
                                               name: .micaConfigDidChange, object: ocr)
        refresh()
    }

    required init?(coder: NSCoder) { fatalError() }

    deinit { NotificationCenter.default.removeObserver(self) }

    @objc private func refresh() {
        captureOption.state = ocr.captureLiveText ? .on : .off
        pinOption.state = ocr.pinLiveText ? .on : .off
        qrOption.state = ocr.qrDetect ? .on : .off
        privacyRange.selectItem(at: ocr.privacyWholeLine ? 1 : 0)
    }

    @objc private func toggleCapture() { ocr.captureLiveText = captureOption.state == .on }
    @objc private func togglePin() { ocr.pinLiveText = pinOption.state == .on }
    @objc private func toggleQr() { ocr.qrDetect = qrOption.state == .on }
    @objc private func setPrivacyRange() { ocr.privacyWholeLine = privacyRange.indexOfSelectedItem == 1 }

    override func resetPage() {
        ocr.captureLiveText = true
        ocr.pinLiveText = true
        ocr.qrDetect = true
        ocr.privacyWholeLine = false
        refresh()
    }
}
