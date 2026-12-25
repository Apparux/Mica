import AppKit

final class OverlayPanel: NSPanel {
    private static let parked = CGRect(x: 0, y: 0, width: 1, height: 1)
    static let overlayLevel = NSWindow.Level(rawValue: Int(CGWindowLevelForKey(.screenSaverWindow)) + 1)
    let canvas = OverlayCanvasView(frame: parked)
    override var canBecomeKey: Bool { true }
    override func constrainFrameRect(_ frameRect: NSRect, to screen: NSScreen?) -> NSRect { frameRect }

    init() {
        super.init(contentRect: Self.parked, styleMask: [.borderless, .nonactivatingPanel],
                   backing: .buffered, defer: false)
        isFloatingPanel = true
        hidesOnDeactivate = false
        acceptsMouseMovedEvents = true
        hasShadow = false
        animationBehavior = .none
        backgroundColor = .black
        level = Self.overlayLevel
        collectionBehavior = [.canJoinAllSpaces, .fullScreenAuxiliary, .stationary, .ignoresCycle]
        contentView = canvas
    }

    func mount(_ snapshot: DisplaySnapshot, session: OverlaySessionController) {
        colorSpace = snapshot.colorSpace
        setFrame(snapshot.appKitFrame, display: false)
        canvas.session = session
        canvas.show(snapshot)
    }

    func park() {
        canvas.clear()
        orderOut(nil)
        setFrame(Self.parked, display: false)
    }

    override func keyDown(with event: NSEvent) {
        if canvas.session?.keyDown(event) != true { super.keyDown(with: event) }
    }

    override func cancelOperation(_ sender: Any?) {
        canvas.session?.escape()
    }
}
