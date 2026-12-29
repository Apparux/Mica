import AppKit
import Carbon
import MicaCore

struct AnnotationEdges: OptionSet {
    let rawValue: Int32
    static let top = AnnotationEdges(rawValue: 1)
    static let left = AnnotationEdges(rawValue: 2)
    static let bottom = AnnotationEdges(rawValue: 4)
    static let right = AnnotationEdges(rawValue: 8)

    var cursor: NSCursor {
        if isEmpty { return .openHand }
        if #available(macOS 15.0, *), let position = NSCursor.FrameResizePosition(rawValue: UInt(rawValue)) {
            return .frameResize(position: position, directions: .all)
        }
        if intersection([.left, .right]).isEmpty { return .resizeUpDown }
        if intersection([.top, .bottom]).isEmpty { return .resizeLeftRight }
        let symbol = self == [.top, .left] || self == [.bottom, .right] ? "arrow.up.left.and.arrow.down.right" :
            "arrow.up.right.and.arrow.down.left"
        let image = NSImage(systemSymbolName: symbol, accessibilityDescription: nil)!
        return NSCursor(image: image, hotSpot: CGPoint(x: image.size.width / 2, y: image.size.height / 2))
    }
}

enum AnnotationAction {
    case save, exit, copy, pin, sample, toolChanged, canvasFailed, cursorChanged
    case ocrPanel, ocrCopy, privacy
    enum Selection {
        case set(CGRect), longCapture, record(RecordFormat)
    }

    case selection(Selection)
    static func selection(_ rect: CGRect) -> Self { .selection(.set(rect)) }
    static let longCapture = Self.selection(.longCapture)
}

extension RecordFormat {
    static func shortcut(_ event: NSEvent) -> Self? {
        let flags = event.modifierFlags.intersection([.command, .control, .shift, .option])
        guard flags == [.shift, .command] || flags == [.shift, .control] else { return nil }
        switch Int(event.keyCode) {
        case kVK_ANSI_R: return .mp4
        case kVK_ANSI_G: return .gif
        default: return nil
        }
    }
}

struct AnnotationDesktop {
    let initial: CGRect
    let bounds: CGRect
    let frozen: (CGRect) -> OwnedImg?
    let windowAt: (CGPoint) -> CGRect?
}

@MainActor protocol AnnotationSessionControlling: AnyObject {
    var onAction: ((AnnotationAction) -> Void)? { get set }
    var onTextEditingChanged: ((Bool) -> Void)? { get set }
    var pictureCanvas: NSView? { get set }
    var onControlsLayout: ((CGRect) -> Void)? { get set }
    var makeOcrPanel: (() -> OcrPanelControlling)? { get }
    var ocrPanel: OcrPanelControlling? { get set }
    var isBeautifyEnabled: Bool { get }
    var usesSmartMarker: Bool { get }
    var markerText: MarkerTextSnapping? { get set }
    var liveTextSource: (OwnedImg, CGColorSpace)? { get }
    var isEditingText: Bool { get }
    var scale: CGFloat { get }
    var hasSelection: Bool { get }
    var hasTool: Bool { get }
    var hasMarks: Bool { get }
    var isDrawing: Bool { get }
    var controlsFrame: CGRect { get }
    func mount(layer: CALayer, controlsIn host: NSView?, selection: CGRect, label: CGRect, safeTop: CGFloat)
    func attach(_ desktop: AnnotationDesktop)
    func setSelection(_ rect: CGRect, final: Bool)
    func commitTextEdit() -> Bool
    func addPrivacyMasks(_ masks: [PrivacyMask]) -> Bool
    func updateFrozenImage()
    func keyDown(_ event: NSEvent) -> Bool
    func chooseTool(at index: Int)
    func toggleBeautify()
    func cursor(at point: CGPoint, flags: NSEvent.ModifierFlags, edges: AnnotationEdges) -> NSCursor
    @discardableResult
    func handle(_ event: NSEvent, at point: CGPoint, edges: AnnotationEdges) -> Bool
    func cancelStroke()
    func prepareToHide()
    func sampled(_ rgb: UInt32?)
    func exportOwnedImage() -> OwnedImg?
    func exportEditsOnClose() -> OwnedImg?
    func exportImage() -> CGImage?
    func teardown()
}
