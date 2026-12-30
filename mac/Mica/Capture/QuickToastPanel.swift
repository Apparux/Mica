import AppKit

final class QuickToastPanel: NSPanel {
    private static var current: QuickToastPanel?
    private var timeout: Timer?
    private let url: URL?

    static func dismiss() {
        current?.close()
    }

    static func show(on screen: NSScreen, saved url: URL?) {
        current?.close()
        let toast = QuickToastPanel(on: screen, saved: url)
        current = toast
        toast.orderFrontRegardless()
        toast.timeout = Timer.scheduledTimer(withTimeInterval: url == nil ? 4 : 2, repeats: false) { [weak toast] _ in
            MainActor.assumeIsolated { toast?.fade() }
        }
    }

    init(on screen: NSScreen, saved url: URL?) {
        self.url = url
        let title = NSTextField(wrappingLabelWithString: L10n.tr(url == nil ? "OV_SAVE_FAILED" : "QUICK_SAVED"))
        title.font = .systemFont(ofSize: 13, weight: .semibold)
        title.preferredMaxLayoutWidth = 300
        let detail = NSTextField(labelWithString: url?.lastPathComponent ?? "")
        detail.font = .systemFont(ofSize: 12)
        detail.textColor = .secondaryLabelColor
        detail.lineBreakMode = .byTruncatingMiddle
        let width = min(300, max(224, ceil(title.intrinsicContentSize.width), ceil(detail.intrinsicContentSize.width) + 8))
        let titleHeight = ceil(title.intrinsicContentSize.height)
        let height = titleHeight + (url == nil ? 0 : 20)
        let area = screen.visibleFrame
        let frame = CGRect(x: area.maxX - width - 48, y: area.minY + 16, width: width + 32, height: height + 24)
        super.init(contentRect: frame, styleMask: [.borderless, .nonactivatingPanel], backing: .buffered, defer: false)
        level = .statusBar
        collectionBehavior = [.canJoinAllSpaces, .fullScreenAuxiliary]
        hidesOnDeactivate = false
        animationBehavior = .none
        isOpaque = false
        backgroundColor = .clear
        hasShadow = true
        let card = NSView(frame: CGRect(origin: .zero, size: frame.size))
        title.frame = CGRect(x: 16, y: frame.height - titleHeight - 12, width: width, height: titleHeight)
        card.addSubview(title)
        AccessibilityStyle.applyChromeContrast(to: card, cornerRadius: 14)
        if url != nil {
            detail.frame = CGRect(x: 16, y: 12, width: width, height: 16)
            card.addSubview(detail)
        }
        if #available(macOS 26.0, *) {
            let glass = NSGlassEffectView(frame: card.bounds)
            glass.cornerRadius = 14
            glass.contentView = card
            contentView = glass
            return
        }
        let effect = NSVisualEffectView(frame: card.bounds)
        effect.state = .active
        effect.material = .popover
        effect.maskImage = NSImage(size: frame.size, flipped: false) { rect in
            NSColor.black.setFill()
            NSBezierPath(roundedRect: rect, xRadius: 14, yRadius: 14).fill()
            return true
        }
        effect.addSubview(card)
        contentView = effect
    }

    override func sendEvent(_ event: NSEvent) {
        if event.type == .leftMouseUp, let url {
            close()
            NSWorkspace.shared.activateFileViewerSelecting([url])
            return
        }
        super.sendEvent(event)
    }

    private func fade() {
        if AccessibilityStyle.reduceMotion {
            close()
            return
        }
        NSAnimationContext.runAnimationGroup { context in
            context.duration = 0.16
            animator().alphaValue = 0
        } completionHandler: { [weak self] in
            self?.close()
        }
    }

    override func close() {
        timeout?.invalidate()
        timeout = nil
        if Self.current === self { Self.current = nil }
        super.close()
    }
}
