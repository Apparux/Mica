import AppKit

final class OcrToastPanel: NSPanel {
    private static var current: OcrToastPanel?

    static func show(_ key: String, near frame: CGRect) {
        current?.close()
        let point = CGPoint(x: frame.midX, y: frame.midY)
        guard let screen = DisplayGeometry.screenUnderPoint(point, in: NSScreen.screens) else { return }
        let label = NSTextField(labelWithString: L10n.tr(key).trimmingCharacters(in: .newlines))
        label.font = .systemFont(ofSize: 13, weight: .medium)
        label.sizeToFit()
        let area = screen.visibleFrame.insetBy(dx: 12, dy: 12)
        let width = label.frame.width + 32
        let x = min(max(area.minX, point.x - width / 2), area.maxX - width)
        let rect = CGRect(x: x, y: area.maxY - 56, width: width, height: 38)
        let toast = OcrToastPanel(contentRect: rect, styleMask: [.borderless, .nonactivatingPanel],
                                 backing: .buffered, defer: false)
        toast.level = NSWindow.Level(rawValue: Int(CGWindowLevelForKey(.screenSaverWindow)) + 3)
        toast.hidesOnDeactivate = false
        toast.collectionBehavior = [.canJoinAllSpaces, .fullScreenAuxiliary]
        toast.ignoresMouseEvents = true
        toast.isReleasedWhenClosed = false
        toast.isOpaque = false
        toast.backgroundColor = .clear
        toast.hasShadow = true
        let card = NSVisualEffectView(frame: CGRect(origin: .zero, size: rect.size))
        card.material = .hudWindow
        card.state = .active
        card.wantsLayer = true
        AccessibilityStyle.applyChromeContrast(to: card, cornerRadius: 19)
        card.layer?.masksToBounds = true
        label.setFrameOrigin(CGPoint(x: 16, y: floor((38 - label.frame.height) / 2)))
        card.addSubview(label)
        toast.contentView = card
        current = toast
        toast.orderFrontRegardless()
        DispatchQueue.main.asyncAfter(deadline: .now() + 1.5) { [weak toast] in
            if current === toast { dismiss() }
        }
    }

    static func dismiss() {
        current?.close()
        current = nil
    }
}
