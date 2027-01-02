#if MICA_SELF_TEST
import AppKit
import MicaCore

@available(macOS 15, *)
func s9cFixture() throws -> CGImage {
    guard let canvas = MicaSurface.linearCanvas(128, 65) else { throw CocoaError(.fileReadUnknown) }
    let pixels = canvas.data!.assumingMemoryBound(to: SIMD4<Float16>.self)
    for i in 0..<(128 * 65) {
        let value: Float16 = i % 128 < 64 ? 1 : 4
        pixels[i] = SIMD4(value, value, value, 1)
    }
    return CGImageCreateCopyWithContentHeadroom(4, canvas.makeImage()!)!
}

@MainActor func checkS9C1() throws {
    guard #available(macOS 15, *) else { throw CocoaError(.featureUnsupported) }
    let image = try s9cFixture()
    let white = image.cropping(to: CGRect(x: 0, y: 0, width: 64, height: 65))!
    let peak = MicaSurface.calculateHeadroom(image)
    let local = MicaSurface.calculateHeadroom(white)
    let mapped = MicaSurface.copyToOwnedImg(image)!
    let sdr = MicaSurface.copyToOwnedImg(white)!
    let gray = mapped.img.raw.px[0] & 255
    let bright = mapped.img.raw.px[90] & 255
    let neutral = sdr.img.raw.px[0] & 255
    print("S9C1 peak=\(peak) white=\(local) mapped=\(gray),\(bright) reference=\(neutral)")
    try requireAnnotation(peak > 3.9 && local <= 1.005 && MicaSurface.scanHeadroom(image) > 3.9 &&
                          MicaSurface.scanHeadroom(white) <= 1.005 && neutral >= 254 && gray < bright,
                          "local headroom, tone-map and reference white")
    let item = OwnedAnno()
    item.raw.tool = T_RECT
    item.raw.fill = SHAPE_SOLID
    item.raw.color = 0xffffff
    try requireAnnotation(item.setPoints([POINT(x: 70, y: 10), POINT(x: 90, y: 30)]), "HDR mark")
    let editor = AnnotationSession(baseImg: mapped.img, colorSpace: mapped.colorSpace, scale: 1,
                                   annotations: [item], isPictureMode: true)!
    defer { editor.teardown() }
    let marked = editor.compositeHDR(crop: image)!
    let mark = marked.cropping(to: CGRect(x: 75, y: 15, width: 8, height: 8))!
    guard let decorated = MicaSurface.beautifyHDR(marked, prefs: AnnotationConfig.shared.beautifyPrefs,
                                                  space: mapped.colorSpace) else { throw AnnotationFailure(check: "HDR frame") }
    try requireAnnotation(MicaSurface.calculateHeadroom(marked) > 2.5 &&
                          MicaSurface.calculateHeadroom(mark) <= 1.005 &&
                          MicaSurface.calculateHeadroom(decorated) > 2.5, "HDR mark and frame")
    let panel = OverlayPanel()
    panel.canvas.show(DisplaySnapshot(displayID: 1, appKitFrame: .zero, quartzFrame: .zero,
                                      safeTopInset: 0, scale: 1, colorSpace: .displayP3, cgImage: image, isHDR: true))
    let layer = panel.canvas.background
    try requireAnnotation(layer.toneMapMode == .never, "EDR on")
    panel.park()
    try requireAnnotation(layer.toneMapMode == .automatic && layer.contents == nil, "EDR park")
    if #available(macOS 26, *) {
        try requireAnnotation(layer.preferredDynamicRange == .standard, "standard range")
    }
    print("S9C1 composite=\(MicaSurface.calculateHeadroom(decorated)) EDR=parked")
}
#endif
