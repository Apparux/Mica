import AppKit

@MainActor enum AccessibilityStyle {
    static var testOptions: (motion: Bool, contrast: Bool)? {
        didSet {
            NSWorkspace.shared.notificationCenter.post(name: NSWorkspace.accessibilityDisplayOptionsDidChangeNotification,
                                                       object: NSWorkspace.shared)
        }
    }

    static var reduceMotion: Bool {
        testOptions?.motion ?? NSWorkspace.shared.accessibilityDisplayShouldReduceMotion
    }
    static var increaseContrast: Bool {
        testOptions?.contrast ?? NSWorkspace.shared.accessibilityDisplayShouldIncreaseContrast
    }
    static var focusRingColor: NSColor { increaseContrast ? .labelColor : .keyboardFocusIndicatorColor }

    static func selectionBorderWidth(scale: CGFloat) -> CGFloat {
        increaseContrast ? max(2, 3 / scale) : 2 / scale
    }

    static func observe(_ observer: NSObject, _ selector: Selector) {
        NSWorkspace.shared.notificationCenter.addObserver(observer, selector: selector,
            name: NSWorkspace.accessibilityDisplayOptionsDidChangeNotification, object: nil)
    }

    static func redrawOnChange(_ view: NSView) {
        observe(view, #selector(NSView.micaRedraw))
    }

    private final class Chrome {
        let background: CGColor?
        let border: CGColor?
        let width: CGFloat
        let dark: Bool

        init(_ layer: CALayer, dark: Bool) {
            background = layer.backgroundColor
            border = layer.borderColor
            width = layer.borderWidth
            self.dark = dark
        }
    }

    private static let chrome = NSMapTable<NSView, Chrome>.weakToStrongObjects()

    static func applyChromeContrast(to view: NSView, cornerRadius: CGFloat, dark: Bool = false) {
        view.wantsLayer = true
        let layer = view.layer!
        layer.cornerRadius = cornerRadius
        chrome.setObject(Chrome(layer, dark: dark), forKey: view)
        observe(view, #selector(NSView.micaUpdateContrast))
        view.micaUpdateContrast()
    }

    fileprivate static func refresh(_ view: NSView) {
        guard let layer = view.layer, let style = chrome.object(forKey: view) else { return }
        let high = increaseContrast
        view.effectiveAppearance.performAsCurrentDrawingAppearance {
            layer.borderWidth = high ? 1.5 : style.width
            layer.borderColor = high ? (style.dark ? NSColor.white : .labelColor).cgColor : style.border
            layer.backgroundColor = high ? (style.dark ? NSColor.black : .windowBackgroundColor).cgColor : style.background
        }
    }
}

private extension NSView {
    @objc func micaUpdateContrast() { AccessibilityStyle.refresh(self) }
    @objc func micaRedraw() { needsDisplay = true }
}
