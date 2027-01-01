import AppKit
import MicaCore

final class RulerPanel: NSPanel {
    override var canBecomeKey: Bool { false }
    override var canBecomeMain: Bool { false }
    override func constrainFrameRect(_ frameRect: NSRect, to screen: NSScreen?) -> NSRect { frameRect }

    init(_ frame: CGRect, color: NSColor = .clear) {
        super.init(contentRect: frame, styleMask: [.borderless, .nonactivatingPanel],
                   backing: .buffered, defer: false)
        hidesOnDeactivate = false
        isOpaque = false
        hasShadow = false
        animationBehavior = .none
        backgroundColor = color
        ignoresMouseEvents = true
        level = NSWindow.Level(rawValue: Int(CGWindowLevelForKey(.screenSaverWindow)))
        collectionBehavior = [.canJoinAllSpaces, .fullScreenAuxiliary, .stationary, .ignoresCycle]
    }
}

@MainActor final class EdgeRulerController: NSObject {
    private(set) var panels = [RulerPanel]()

    override init() {
        super.init()
        NotificationCenter.default.addObserver(self, selector: #selector(rebuild),
                                               name: NSApplication.didChangeScreenParametersNotification, object: nil)
        rebuild()
    }

    deinit { NotificationCenter.default.removeObserver(self) }

    @objc private func rebuild() {
        for panel in panels { panel.orderOut(nil) }
        panels.removeAll()
        for screen in NSScreen.screens {
            let frame = screen.frame
            let top = min(frame.maxY - screen.safeAreaInsets.top, screen.visibleFrame.maxY)
            let thickness: CGFloat = 24
            let horizontal = CGRect(x: frame.minX, y: top - thickness, width: frame.width, height: thickness)
            let vertical = CGRect(x: frame.minX, y: frame.minY, width: thickness, height: horizontal.minY - frame.minY)
            for area in [horizontal, vertical] {
                let panel = RulerPanel(area)
                panel.contentView = EdgeTickView(size: area.size, scale: screen.backingScaleFactor,
                                                 offset: area == horizontal ? 0 : frame.maxY - area.maxY)
                panel.orderFrontRegardless()
                panels.append(panel)
            }
        }
    }

    func close() {
        NotificationCenter.default.removeObserver(self)
        for panel in panels {
            panel.orderOut(nil)
            panel.contentView = nil
            panel.close()
        }
        panels.removeAll()
        DrawQueue.sync { DrawQueue.releaseScratch() }
        DispatchQueue.main.async { MemoryReclaim.flushDeferred() }
    }
}

final class EdgeTickView: NSView {
    let scale: CGFloat
    let offset: CGFloat
    let step: Int
    override var isFlipped: Bool { true }

    init(size: CGSize, scale: CGFloat, offset: CGFloat) {
        self.scale = scale
        self.offset = offset
        step = Int(ruler_tick_step(1000, Int32(90 * scale)))
        super.init(frame: CGRect(origin: .zero, size: size))
        AccessibilityStyle.redrawOnChange(self)
    }

    deinit { NSWorkspace.shared.notificationCenter.removeObserver(self) }

    required init?(coder: NSCoder) { fatalError() }

    override func viewDidChangeEffectiveAppearance() {
        super.viewDidChangeEffectiveAppearance()
        needsDisplay = true
    }

    override func draw(_ dirtyRect: NSRect) {
        let high = AccessibilityStyle.increaseContrast
        NSColor.windowBackgroundColor.withAlphaComponent(high ? 1 : 0.88).setFill()
        bounds.fill()
        let vertical = offset > 0
        let length = vertical ? bounds.height : bounds.width
        let start = Int((offset * scale).rounded()), stop = Int((offset + length) * scale)
        let minor = step / 10
        let attributes: [NSAttributedString.Key: Any] = [
            .font: NSFont.monospacedDigitSystemFont(ofSize: 10, weight: high ? .bold : .medium),
            .foregroundColor: NSColor.labelColor
        ]
        for pixel in stride(from: (start + minor - 1) / minor * minor, through: stop, by: minor) {
            let major = pixel.isMultiple(of: step)
            let size: CGFloat = major ? 12 : (pixel.isMultiple(of: step / 2) ? 8 : 4)
            let pos = CGFloat(pixel - start) / scale
            let width = high ? 2 / scale : 1 / scale
            let tick = vertical ? CGRect(x: 0, y: pos, width: size, height: width) :
                                  CGRect(x: pos, y: 0, width: width, height: size)
            (major || high ? NSColor.labelColor : NSColor.secondaryLabelColor).setFill()
            tick.fill()
            guard major else { continue }
            let number = String(pixel) as NSString
            if pos + 4 + number.size(withAttributes: attributes).width > length { continue }
            if vertical {
                NSGraphicsContext.saveGraphicsState()
                let context = NSGraphicsContext.current!.cgContext
                context.translateBy(x: 21, y: pos + 4)
                context.rotate(by: .pi / 2)
                number.draw(at: .zero, withAttributes: attributes)
                NSGraphicsContext.restoreGraphicsState()
                continue
            }
            number.draw(at: CGPoint(x: pos + 4, y: 9), withAttributes: attributes)
        }
    }
}
