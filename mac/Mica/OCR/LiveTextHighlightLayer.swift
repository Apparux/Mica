import AppKit
import MicaCore

final class LiveTextHighlightLayer: CAShapeLayer {
    func project(_ quads: UnsafeBufferPointer<TextQuad>, pixels: CGSize, frame: CGRect, scale: CGFloat) {
        let transform = CGAffineTransform(scaleX: frame.width / pixels.width, y: frame.height / pixels.height)
        func point(_ p: POINT) -> CGPoint {
            CGPoint(x: Int(p.x), y: Int(p.y)).applying(transform)
        }
        let path = CGMutablePath()
        for quad in quads {
            path.move(to: point(quad.0))
            path.addLine(to: point(quad.1))
            path.addLine(to: point(quad.2))
            path.addLine(to: point(quad.3))
            path.closeSubpath()
        }
        CATransaction.begin()
        CATransaction.setDisableActions(true)
        self.frame = frame
        contentsScale = scale
        fillColor = NSColor.controlAccentColor.withAlphaComponent(0.34).cgColor
        self.path = path
        CATransaction.commit()
    }
}
