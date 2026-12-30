import AppKit

final class QrCapsuleView: NSVisualEffectView {
    private let items: [QrDecodedItem]
    private let pasteboard: NSPasteboard
    private let finish: (URL?) -> Void
    private var index = 0
    private var flash: Task<Void, Never>?
    private let icon = NSImageView()
    let badge = NSButton()
    let preview = NSTextField(labelWithString: "")
    let copyButton = NSButton()
    let openButton = NSButton()
    let closeButton = NSButton()

    init(items: [QrDecodedItem], pasteboard: NSPasteboard, image: NSImage, finish: @escaping (URL?) -> Void) {
        self.items = items
        self.pasteboard = pasteboard
        self.finish = finish
        super.init(frame: .zero)
        material = .hudWindow
        blendingMode = .withinWindow
        state = .active
        wantsLayer = true
        AccessibilityStyle.applyChromeContrast(to: self, cornerRadius: 16)
        layer?.masksToBounds = true
        icon.image = image
        icon.setAccessibilityElement(false)
        badge.setAccessibilityLabel(L10n.tr("MAC_QR_NEXT"))
        icon.frame = CGRect(x: 10, y: 8, width: 16, height: 16)
        addSubview(icon)
        preview.font = .systemFont(ofSize: 12, weight: .medium)
        preview.maximumNumberOfLines = 1
        preview.lineBreakMode = .byTruncatingTail
        addSubview(preview)
        for (button, title, action) in [
            (badge, "1/\(items.count)", #selector(cycle)),
            (copyButton, L10n.tr("QR_COPY"), #selector(copyCode)),
            (openButton, L10n.tr("QR_OPEN"), #selector(openCode)),
            (closeButton, "×", #selector(dismiss))
        ] {
            button.title = title
            button.target = self
            button.action = action
            button.refusesFirstResponder = true
            button.isBordered = false
            button.font = button === closeButton ? .systemFont(ofSize: 17) : .systemFont(ofSize: 12, weight: .semibold)
            button.contentTintColor = button === closeButton ? .secondaryLabelColor : .controlAccentColor
            button.sizeToFit()
            button.setFrameSize(CGSize(width: max(24, ceil(button.frame.width) + 10), height: 24))
            addSubview(button)
        }
        closeButton.setAccessibilityLabel(L10n.tr("SC_CANCEL"))
        badge.isHidden = items.count == 1
        badge.wantsLayer = true
        badge.layer?.backgroundColor = NSColor.controlAccentColor.withAlphaComponent(0.14).cgColor
        badge.layer?.cornerRadius = 12
        let strings = items.flatMap { [$0.preview, L10n.tr($0.copiedKey)] }
        let textWidth = strings.map { ($0 as NSString).size(withAttributes: [.font: preview.font!]).width }.max()!
        let actions = copyButton.frame.width + closeButton.frame.width +
            (items.contains { $0.openURL != nil } ? openButton.frame.width : 0)
        let width = 44 + (badge.isHidden ? 0 : badge.frame.width + 6) + min(190, max(60, ceil(textWidth))) + actions
        setFrameSize(CGSize(width: min(width, 380), height: 32))
        displayItem()
    }

    required init?(coder: NSCoder) { fatalError() }

    private func displayItem() {
        let item = items[index]
        badge.title = "\(index + 1)/\(items.count)"
        badge.setAccessibilityValue(badge.title)
        badge.setFrameOrigin(CGPoint(x: 32, y: 4))
        preview.stringValue = item.preview
        preview.textColor = .labelColor
        openButton.isHidden = item.openURL == nil
        var right = bounds.maxX - 5
        for button in [closeButton, openButton, copyButton] where !button.isHidden {
            right -= button.frame.width
            button.setFrameOrigin(CGPoint(x: right, y: 4))
        }
        let left = badge.isHidden ? 32 : badge.frame.maxX + 6
        preview.frame = CGRect(x: left, y: 8, width: right - left - 4, height: 16)
    }

    @objc private func cycle() {
        flash?.cancel()
        index = (index + 1) % items.count
        displayItem()
    }

    @objc private func copyCode() {
        flash?.cancel()
        let key = items[index].copy(to: pasteboard)
        preview.stringValue = L10n.tr(key)
        preview.textColor = key == "COPY_FAILED" ? .systemRed : .systemGreen
        flash = Task { [weak self] in
            try? await Task.sleep(for: .milliseconds(850))
            if !Task.isCancelled { self?.displayItem() }
        }
    }

    @objc private func openCode() { finish(items[index].openURL) }
    @objc private func dismiss() { finish(nil) }
}
