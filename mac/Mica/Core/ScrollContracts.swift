import AppKit
import MicaCore

enum CaptureDetectMode: String, CaseIterable {
    case elements, windows

    @MainActor static var current: Self {
        get { Self(rawValue: AppConfig.shared.defaults.string(forKey: "detect") ?? "") ?? .elements }
        set { AppConfig.shared.defaults.set(newValue.rawValue, forKey: "detect") }
    }
}

struct ScrollCaptureRequest {
    let displayID: CGDirectDisplayID
    let display: CGRect
    let scale: CGFloat
    let colorSpace: CGColorSpace
    let geometry: DisplayGeometry
    let hand: CGPoint
    let window: WindowCandidate?
    var selection: CGRect

    init?(selection: CGRect, screens: [DisplaySnapshot], windows: [WindowCandidate],
          geometry: DisplayGeometry, hand: CGPoint) {
        func area(_ screen: DisplaySnapshot) -> CGFloat {
            let part = selection.intersection(screen.quartzFrame)
            return part.width * part.height
        }
        guard let screen = screens.max(by: { area($0) < area($1) }) else { return nil }
        let part = selection.intersection(screen.quartzFrame)
        guard part.width * screen.scale >= 32, part.height * screen.scale >= 32 else { return nil }
        displayID = screen.displayID
        display = screen.quartzFrame
        scale = screen.scale
        colorSpace = screen.cgImage.colorSpace ?? CGColorSpace(name: CGColorSpace.sRGB)!
        self.geometry = geometry
        self.hand = hand
        self.selection = part
        let center = CGPoint(x: part.midX, y: part.midY)
        window = windows.first { $0.quartzBounds.contains(center) }
    }

    var pixels: RECT {
        MicaSurface.pixelRect(selection.offsetBy(dx: -display.minX, dy: -display.minY), scale: scale)
    }

    func quartz(_ rect: RECT) -> CGRect {
        CGRect(x: display.minX + CGFloat(rect.left) / scale, y: display.minY + CGFloat(rect.top) / scale,
               width: CGFloat(rect.right - rect.left) / scale, height: CGFloat(rect.bottom - rect.top) / scale)
    }
}

struct ScrollSessionCallbacks {
    let pasteboard: NSPasteboard
    let makeOcrPanel: () -> OcrPanelControlling
    let onPin: CapturePinHandler
    let onSave: (CGImage, FileNaming) throws -> Bool
    let onAutoSave: (CGImage, FileNaming) -> Void
    let onShelfOutput: (CGImage) -> Void
    let onConfirmExit: () -> Bool
    let showToast: (String, CGRect) -> Void
    let onEnd: () -> Void
    var onOpenEditor: ((ScrollCaptureRequest, MmapImageBuffer, ScrollSessionCallbacks) -> Void)?
}

@MainActor protocol ScrollSessionControlling: AnyObject {
    func start()
    func close()
}

@MainActor protocol ScrollEditControlling: AnyObject {
    func show()
    func close()
}

final class MmapImageBuffer {
    let pixels: UnsafeMutablePointer<UInt32>
    let width: Int
    let height: Int
    private let reservedBytes: Int

    init(taking pixels: UnsafeMutablePointer<UInt32>, width: Int, height: Int, reservedBytes: Int) {
        self.pixels = pixels
        self.width = width
        self.height = height
        self.reservedBytes = reservedBytes
    }

    convenience init?(width: Int, height: Int) {
        let bytes = width * height * 4
        guard let address = mem_reserve(bytes) else { return nil }
        guard mem_commit(address, bytes) else {
            mem_release(address, bytes)
            return nil
        }
        self.init(taking: address.bindMemory(to: UInt32.self, capacity: width * height),
                  width: width, height: height, reservedBytes: bytes)
    }

    deinit { mem_release(pixels, reservedBytes) }

    func image(space: CGColorSpace) -> CGImage? {
        let owner = Unmanaged.passRetained(self)
        guard let provider = CGDataProvider(dataInfo: owner.toOpaque(), data: pixels, size: width * height * 4,
                                            releaseData: { info, _, _ in
            Unmanaged<MmapImageBuffer>.fromOpaque(info!).release()
        }) else {
            owner.release()
            return nil
        }
        return CGImage(width: width, height: height, bitsPerComponent: 8, bitsPerPixel: 32, bytesPerRow: width * 4,
                       space: space, bitmapInfo: [.byteOrder32Little, CGBitmapInfo(rawValue: CGImageAlphaInfo.noneSkipFirst.rawValue)],
                       provider: provider, decode: nil, shouldInterpolate: false, intent: .defaultIntent)
    }
}
