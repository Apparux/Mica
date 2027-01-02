import AppKit
import MicaCore

extension NSScreen {
    var supportsHDR: Bool {
        guard #available(macOS 15, *) else { return false }
        return maximumExtendedDynamicRangeColorComponentValue > 1 ||
            maximumPotentialExtendedDynamicRangeColorComponentValue > 1
    }

    func shouldCaptureHDR(preference: Bool) -> Bool {
        guard #available(macOS 15, *) else { return false }
        return Self.shouldCaptureHDR(current: maximumExtendedDynamicRangeColorComponentValue,
                                     potential: maximumPotentialExtendedDynamicRangeColorComponentValue,
                                     preference: preference)
    }

    static func shouldCaptureHDR(current: CGFloat, potential: CGFloat, preference: Bool) -> Bool {
        current > 1 || (preference && potential > 1)
    }

    var displayID: CGDirectDisplayID {
        (deviceDescription[NSDeviceDescriptionKey("NSScreenNumber")] as! NSNumber).uint32Value
    }
}

struct AppKitPt {
    let point: CGPoint
}

struct QuartzPt {
    let point: CGPoint
}

struct DisplayPx {
    let clip: RECT

    var rect: CGRect {
        CGRect(x: Int(clip.left), y: Int(clip.top), width: Int(clip.right - clip.left),
               height: Int(clip.bottom - clip.top))
    }
}

struct DisplayGeometry {
    let primaryHeight: CGFloat

    init(primaryHeight: CGFloat) {
        self.primaryHeight = primaryHeight
    }

    init(screens: [NSScreen]) {
        primaryHeight = (screens.first { $0.frame.origin == .zero } ?? screens[0]).frame.height
    }

    func toQuartz(_ value: AppKitPt) -> QuartzPt {
        QuartzPt(point: CGPoint(x: value.point.x, y: primaryHeight - value.point.y))
    }

    func toAppKit(_ value: QuartzPt) -> AppKitPt {
        AppKitPt(point: CGPoint(x: value.point.x, y: primaryHeight - value.point.y))
    }

    func toQuartz(_ rect: CGRect) -> CGRect {
        CGRect(x: rect.minX, y: primaryHeight - rect.maxY, width: rect.width, height: rect.height)
    }

    func toAppKit(_ rect: CGRect) -> CGRect { toQuartz(rect) }

    static func screenUnderPoint(_ point: CGPoint, in screens: [NSScreen]) -> NSScreen? {
        if let screen = screens.first(where: { $0.frame.contains(point) }) { return screen }
        return screens.min { distanceSquared(point, $0.frame) < distanceSquared(point, $1.frame) }
    }

    static func distanceSquared(_ point: CGPoint, _ rect: CGRect) -> CGFloat {
        let dx = max(0, rect.minX - point.x, point.x - rect.maxX)
        let dy = max(0, rect.minY - point.y, point.y - rect.maxY)
        return dx * dx + dy * dy
    }

    static func scale(for selection: CGRect, in snapshots: [DisplaySnapshot]) -> CGFloat {
        snapshots.filter { !$0.quartzFrame.intersection(selection).isEmpty }.map(\.scale).max() ?? 1
    }
}

struct DisplaySnapshot {
    let displayID: CGDirectDisplayID
    let appKitFrame: CGRect
    let quartzFrame: CGRect
    let safeTopInset: CGFloat
    let scale: CGFloat
    let colorSpace: NSColorSpace?
    let cgImage: CGImage
    var isHDR = false

    func pixels(_ selection: CGRect) -> DisplayPx {
        let local = selection.offsetBy(dx: -quartzFrame.minX, dy: -quartzFrame.minY)
        return DisplayPx(clip: MicaSurface.pixelRect(local, scale: scale))
    }
}

struct WindowCandidate {
    let windowID: CGWindowID
    let ownerPID: pid_t
    let ownerName: String
    let title: String
    let quartzBounds: CGRect
}
