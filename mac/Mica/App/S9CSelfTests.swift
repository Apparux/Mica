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
@MainActor func checkS9C2() async throws {
    guard #available(macOS 15, *) else { throw CocoaError(.featureUnsupported) }
    let image = try s9cFixture()
    let board = NSPasteboard.withUniqueName()
    defer { board.releaseGlobally() }
    try MicaSurface.copyToPasteboard(image, pointSize: CGSize(width: 128, height: 65), to: board)
    let item = board.pasteboardItems!.first!
    func decode(_ type: NSPasteboard.PasteboardType) -> CGImage {
        let source = CGImageSourceCreateWithData(item.data(forType: type)! as CFData, nil)!
        return CGImageSourceCreateImageAtIndex(source, 0, nil)!
    }
    let pq = decode(.png), sdr = decode(.tiff)
    try requireAnnotation(board.pasteboardItems?.count == 1 && pq.bitsPerComponent == 16 &&
                          CGColorSpaceUsesITUR_2100TF(pq.colorSpace!) && sdr.bitsPerComponent == 8 &&
                          MicaSurface.calculateHeadroom(pq) > 3.9, "PQ PNG and SDR TIFF")
    try requireAnnotation((try? MicaSurface.encodeHDRPNG(sdr)) == nil, "reject fake HDR")
    let cli = try CliCommand(["capture", "--hdr", "--full"])
    try requireAnnotation(cli.has("hdr"), "capture override")
    let delegate = AppDelegate()
    let manager = delegate.ensurePinManager()
    let store = PinRecallStore.shared
    OcrConfig.shared.qrDetect = false
    OcrConfig.shared.pinLiveText = false
    store.clear()
    await store.drain()
    defer {
        manager.closeAll(preservingEdits: false)
        store.finish()
    }
    guard let pin = manager.pinFromPasteboard(board, makeKey: false) else { throw AnnotationFailure(check: "HDR pin") }
    await store.drain()
    try requireAnnotation(store.diskByteUsage == 8 + 128 * 65 * 8 && store.memoryByteUsage == 0, "linear bytes")
    let restored: PinRecallImage? = await withCheckedContinuation { continuation in
        store.adjacent(to: nil, older: true) { continuation.resume(returning: $0) }
    }
    try requireAnnotation(restored?.image.hdrCGImage.map(MicaSurface.hasHighlights) == true, "HDR recall")
    let layer = pin.contentView.imageLayer
    try requireAnnotation(layer.toneMapMode == .never, "pin EDR enabled")
    for transform in PinWindowController.Transform.allCases {
        pin.applyTransform(transform)
        try requireAnnotation(pin.hdrCGImage?.width == Int(pin.img.raw.w) &&
                              pin.hdrCGImage.map(MicaSurface.calculateHeadroom) ?? 0 > 2.5, "transform highlights")
    }
    pin.beginEditing()
    guard let editor = pin.editorController else { throw AnnotationFailure(check: "pin editor") }
    try requireAnnotation(editor.editor.addPrivacyMasks([PrivacyMask(rect: RECT(left: 4, top: 4, right: 24, bottom: 24),
                                                                   block: 8)]), "mosaic")
    editor.commitAndWriteBack()
    try requireAnnotation(pin.hdrCGImage.map(MicaSurface.hasHighlights) == true, "editor highlights")
    let other = manager.addImage(sdr)!
    let merged = manager.mergePins(layout: PIN_MERGE_GRID, makeKey: false)!
    try requireAnnotation(other.hdrCGImage == nil && merged.hdrCGImage.map(MicaSurface.hasHighlights) == true,
                          "linear merge")
    manager.closeAll(preservingEdits: false)
    await store.drain()
    let fds = await store.descriptors()
    store.clear()
    await store.drain()
    try requireAnnotation(layer.toneMapMode == .automatic && layer.contents == nil &&
                          !fds.isEmpty && fds.allSatisfy { fcntl($0, F_GETFD) == -1 } &&
                          store.openTemporaryFiles == 0 && store.diskByteUsage == 0, "EDR and recall cleanup")
    print("S9C2 PNG=\(pq.bitsPerComponent) PQ peak=\(MicaSurface.calculateHeadroom(pq)) TIFF=\(sdr.bitsPerComponent) transforms=4 editor=1 merge=1 fd=0")
}
#endif
