import AppKit

enum AnnotationAction {
    case save, exit, copy, sample, toolChanged
}

@MainActor protocol AnnotationSessionControlling: AnyObject {
    var onAction: ((AnnotationAction) -> Void)? { get set }
    var hasTool: Bool { get }
    var hasMarks: Bool { get }
    var isDrawing: Bool { get }
    var controlsFrame: CGRect { get }
    func mount(layer: CALayer, controlsIn host: NSView?, selection: CGRect, label: CGRect, safeTop: CGFloat)
    func handle(_ event: NSEvent, at point: CGPoint)
    func cancelStroke()
    func sampled(_ rgb: UInt32?)
    func exportImage() -> CGImage?
    func teardown()
}
