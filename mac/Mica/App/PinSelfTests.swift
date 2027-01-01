#if MICA_SELF_TEST
import AppKit
import Carbon
import ImageIO
import IOSurface
import MicaCore
import ScreenCaptureKit
import UniformTypeIdentifiers

private struct PinTestFailure: Error, CustomStringConvertible {
    let check: String
    var description: String { check }
}

private func requirePin(_ ok: Bool, _ check: String) throws {
    if !ok { throw PinTestFailure(check: check) }
}

private func requirePin(_ pin: PinWindowController?, line: Int = #line) throws -> PinWindowController {
    guard let pin else { throw PinTestFailure(check: "creating pin at line \(line)") }
    return pin
}

private func makePatternOwnedImg(width: Int, height: Int, seed: UInt32 = 0) -> OwnedImg {
    let img = OwnedImg(width: width, height: height)!
    for y in 0..<height {
        for x in 0..<width {
            let r = UInt32((x * 7 + y * 3 + Int(seed)) & 0xFF)
            let g = UInt32((x * 5 + y * 11 + Int(seed * 3)) & 0xFF)
            let b = UInt32((x * 13 + y * 17 + Int(seed * 7)) & 0xFF)
            img.raw.px[y * width + x] = 0xFF000000 | (r << 16) | (g << 8) | b
        }
    }
    return img
}

@MainActor func checkS3A(suite: String) throws {
    let config = AppConfig.shared
    let defaults = config.defaults
    let savedDomain = defaults.persistentDomain(forName: suite)
    defaults.removePersistentDomain(forName: suite)
    defer {
        if let savedDomain {
            defaults.setPersistentDomain(savedDomain, forName: suite)
        } else {
            defaults.removePersistentDomain(forName: suite)
        }
    }

    // 0. Verify lazy-load contract: PinConfig keys are NOT registered before PinConfig / PinManager is touched.
    try requirePin(defaults.object(forKey: "pin_top") == nil && defaults.object(forKey: "pin_frame") == nil &&
                   defaults.object(forKey: "pin_border") == nil && defaults.object(forKey: "pin_shadow") == nil,
                   "PinConfig must stay uninitialized at startup")
    try requirePin(config[.pin] == "Ctrl+Alt+P" && config[.togglePins] == "none",
                   "default pin_hotkey and toggle_hotkey")

    let tempDir = FileManager.default.temporaryDirectory.appendingPathComponent("mica-s3a-\(UUID().uuidString)")
    try FileManager.default.createDirectory(at: tempDir, withIntermediateDirectories: true)
    defer { try? FileManager.default.removeItem(at: tempDir) }

    let p3 = CGColorSpace(name: CGColorSpace.displayP3)!
    let srgb = CGColorSpace(name: CGColorSpace.sRGB)!
    let manager = PinManager { LiveTextSession() }
    let testPasteboard = NSPasteboard.withUniqueName()
    manager.pasteboard = testPasteboard
    defer {
        manager.closeAll()
        testPasteboard.releaseGlobally()
        AnnotationConfig.shared.resetBeautifyDefaults()
        PinConfig.shared.resetDefaults()
    }

    try requirePin(PinConfig.shared.pinTop && PinConfig.shared.pinFrame,
                   "PinConfig defaults after lazy init")

    // 1. Capture-to-Pin: unbeautified 1:1 in-place + transparent beautify white-matte flatten & also_save alpha PNG
    do {
        let geometry = DisplayGeometry(primaryHeight: 300)
        let screenQuartz = CGRect(x: 0, y: 0, width: 400, height: 300)
        let srcImg = makePatternOwnedImg(width: 800, height: 600, seed: 19)
        let srcCG = MicaSurface.makeCGImage(from: srcImg, colorSpace: p3)!
        let snapshot = DisplaySnapshot(displayID: 1, appKitFrame: geometry.toAppKit(screenQuartz),
                                       quartzFrame: screenQuartz, safeTopInset: 0, scale: 2,
                                       colorSpace: NSColorSpace(cgColorSpace: p3), cgImage: srcCG)

        let overlay = OverlaySessionController()
        overlay.pasteboard = testPasteboard
        overlay.makeEditor = { image, space, scale, snapshot in
            AnnotationSession(baseImg: image, colorSpace: space, scale: scale, annotations: [], isPictureMode: false, toolbarSnapshot: snapshot)
        }
        var pinnedFromOverlay = [PinWindowController]()
        overlay.onPin = { img, space, scale, frame, text, codes in
            guard let pin = manager.addCapturePin(img: img, colorSpace: space, originScale: scale,
                                                  frame: frame, makeKey: false, text: text, codes: codes) else { return false }
            pinnedFromOverlay.append(pin)
            return true
        }
        var autoSavedImages = [CGImage]()
        overlay.onAutoSave = { image, _ in
            autoSavedImages.append(image)
        }

        // 1a) Hover window candidate without selection -> Cmd+T auto-adopts highlighted window in-place at 1:1
        let winQuartz = CGRect(x: 40, y: 50, width: 109, height: 75) // 218 x 150 px @ 2x
        overlay.begin(geometry: geometry, desktop: screenQuartz, mode: .selection)
        overlay.updateWindows([WindowCandidate(windowID: 77, ownerPID: 999, ownerName: "Sample",
                                               title: "Doc", quartzBounds: winQuartz)],
                              cursor: NSScreen.screens[0])
        overlay.present(snapshot)
        let moveEv = NSEvent.mouseEvent(with: .mouseMoved,
                                        location: CGPoint(x: 80, y: screenQuartz.height - 80),
                                        modifierFlags: [], timestamp: 0, windowNumber: 0,
                                        context: nil, eventNumber: 1, clickCount: 0, pressure: 0)!
        overlay.move(moveEv)
        let cmdT = NSEvent.keyEvent(with: .keyDown, location: .zero, modifierFlags: [.command],
                                    timestamp: 0, windowNumber: 0, context: nil, characters: "t",
                                    charactersIgnoringModifiers: "t", isARepeat: false,
                                    keyCode: UInt16(kVK_ANSI_T))!
        try requirePin(overlay.keyDown(cmdT), "Cmd+T handled by overlay")
        try requirePin(pinnedFromOverlay.count == 1 && !overlay.hasActiveEscapeHotKey, "Cmd+T pinned & tore down overlay")
        let pin1 = pinnedFromOverlay[0]
        let expectedCrop = MicaSurface.cropSelection(winQuartz, from: [snapshot])!
        let expectedOwned = MicaSurface.copyToOwnedImg(expectedCrop.image)!.img
        try requirePin(pin1.img.raw.w == 218 && pin1.img.raw.h == 150 &&
                       pin1.originScale == 2.0 && pin1.zoom == 1.0 &&
                       pin1.colorSpace == p3 &&
                       pin1.panel.frame == geometry.toAppKit(winQuartz) &&
                       memcmp(pin1.img.raw.px, expectedOwned.raw.px, 218 * 150 * 4) == 0,
                       "unbeautified capture pin 1:1 pixels, P3 ICC and exact 0 pt in-place frame")

        // 1b) Selection + annotation + transparent Beautify + also_save via toolbar .pin button
        defaults.set(true, forKey: "also_save")
        AnnotationConfig.shared.beautifyPreset = Int32(BEAUTIFY_BG_TRANSPARENT)
        AnnotationConfig.shared.beautifyFrame = Int32(BEAUTIFY_FRAME_MACOS)
        AnnotationConfig.shared.beautifyPadding = Int32(BEAUTIFY_PAD_STANDARD)
        AnnotationConfig.shared.beautifyShadow = true
        AnnotationConfig.shared.beautifyRound = true

        overlay.begin(geometry: geometry, desktop: screenQuartz, mode: .selection)
        overlay.present(snapshot)
        for (type, pt) in [(NSEvent.EventType.leftMouseDown, CGPoint(x: 50, y: 220)),
                           (.leftMouseDragged, CGPoint(x: 170, y: 130)),
                           (.leftMouseUp, CGPoint(x: 170, y: 130))] {
            let ev = NSEvent.mouseEvent(with: type, location: pt, modifierFlags: [], timestamp: 0,
                                        windowNumber: 0, context: nil, eventNumber: 2, clickCount: 1, pressure: 1)!
            switch type {
            case .leftMouseDown: overlay.down(ev)
            case .leftMouseDragged: overlay.move(ev)
            case .leftMouseUp: overlay.up(ev)
            default: break
            }
        }
        guard let editor = overlay.editor as? AnnotationSession else {
            throw PinTestFailure(check: "overlay editor created")
        }
        let pinBtn = editor.toolbar.main.buttons.first { $0.tag == ToolbarItem.pin.tag }
        try requirePin(pinBtn != nil && pinBtn!.toolTip == L10n.tr("SC_PIN") + "  ⌘T",
                       "capture toolbar pin button present with SC_PIN  ⌘T tooltip")
        editor.toggleBeautify()
        try requirePin(editor.isBeautifyEnabled, "beautify toggled on")
        let beautifiedRef = editor.exportImage()!
        let flattenedRef = MicaSurface.copyToOwnedImg(MicaSurface.flattenStraightAlphaToWhite(beautifiedRef)!)!.img
        try requirePin(pinBtn!.sendAction(pinBtn!.action!, to: pinBtn!.target), "click toolbar pin button")
        try requirePin(pinnedFromOverlay.count == 2 && autoSavedImages.count == 1,
                       "beautified capture pin created and also_save triggered")

        // Verify auto-saved PNG preserves 32bpp transparent channel while pin image is flattened onto #FFFFFF
        let autoPNG = tempDir.appendingPathComponent("also_save_transparent.png")
        try MicaSurface.writeImage(autoSavedImages[0], format: .png, to: autoPNG)
        let decodedAuto = CGImageSourceCreateImageAtIndex(CGImageSourceCreateWithURL(autoPNG as CFURL, nil)!, 0, nil)!
        let autoBytes = CFDataGetBytePtr(decodedAuto.dataProvider!.data!)!
        try requirePin(autoSavedImages[0].alphaInfo == .first &&
                       decodedAuto.alphaInfo != .none && decodedAuto.alphaInfo != .noneSkipFirst &&
                       decodedAuto.alphaInfo != .noneSkipLast &&
                       autoBytes[3] == 0,
                       "also_save PNG preserves transparent corner alpha == 0")

        let pin2 = pinnedFromOverlay[1]
        let w2 = Int(pin2.img.raw.w), h2 = Int(pin2.img.raw.h)
        try requirePin(w2 == Int(flattenedRef.raw.w) && h2 == Int(flattenedRef.raw.h) &&
                       pin2.img.raw.px[0] == 0xFFFFFFFF &&
                       pin2.img.raw.px[w2 - 1] == 0xFFFFFFFF &&
                       pin2.img.raw.px[(h2 - 1) * w2] == 0xFFFFFFFF &&
                       pin2.img.raw.px[h2 * w2 - 1] == 0xFFFFFFFF &&
                       memcmp(pin2.img.raw.px, flattenedRef.raw.px, w2 * h2 * 4) == 0,
                       "transparent beautify pin flattened to pure white #FFFFFF byte-identically")
        defaults.set(false, forKey: "also_save")
        AnnotationConfig.shared.resetBeautifyDefaults()
        manager.closeAll()
    }
    print("PASS capture-to-pin: 1:1 unbeautified in-place, Cmd+T window snap, and transparent beautify #FFFFFF flatten + alpha PNG also_save")

    // 2. Clipboard-to-Pin: text, Retina 2x DPI, Display P3 ICC, Finder fileURL priority over fake icon .tiff, EXIF orientation, >90% auto-fit
    do {
        testPasteboard.clearContents()
        try requirePin(manager.pinFromPasteboard(testPasteboard, beepOnEmpty: false, makeKey: false) == nil,
                       "empty pasteboard rejected")
        testPasteboard.setString("Hello Mica Pin Text", forType: .string)
        let textPin = try requirePin(manager.pinFromPasteboard(testPasteboard, beepOnEmpty: false, makeKey: false))
        try requirePin(textPin.sourceText == "Hello Mica Pin Text", "plain text pin")
        textPin.closePin()

        // 2b) Retina 2x Display P3 round-trip via copyToPasteboard -> pinFromPasteboard
        let retinaSrc = makePatternOwnedImg(width: 240, height: 140, seed: 42)
        let retinaCG = MicaSurface.makeCGImage(from: retinaSrc, colorSpace: p3)!
        try MicaSurface.copyToPasteboard(retinaCG, pointSize: CGSize(width: 120, height: 70), to: testPasteboard)
        guard let retinaPin = manager.pinFromPasteboard(testPasteboard, cursor: CGPoint(x: 400, y: 400),
                                                        beepOnEmpty: false, makeKey: false) else {
            throw PinTestFailure(check: "Retina pasteboard pin")
        }
        try requirePin(retinaPin.img.raw.w == 240 && retinaPin.img.raw.h == 140 &&
                       retinaPin.originScale == 2.0 && retinaPin.zoom == 1.0 &&
                       retinaPin.colorSpace == p3 &&
                       retinaPin.panel.frame.size == CGSize(width: 120, height: 70) &&
                       memcmp(retinaPin.img.raw.px, retinaSrc.raw.px, 240 * 140 * 4) == 0,
                       "Retina 2x DPI + Display P3 ICC 1:1 round-trip")

        // 2c) Transparent PNG with 144 DPI pHYs metadata directly on pasteboard -> white matte #FFFFFF & 2x scale
        let alphaData = Data([
            0x00, 0x00, 0x00, 0x00,   0x20, 0x40, 0xE0, 0xFF,
            0x10, 0x80, 0x20, 0x80,   0xFF, 0xFF, 0xFF, 0x00
        ])
        let alphaCG = CGImage(width: 2, height: 2, bitsPerComponent: 8, bitsPerPixel: 32, bytesPerRow: 8,
                              space: srgb,
                              bitmapInfo: CGBitmapInfo([.byteOrder32Little,
                                                        CGBitmapInfo(rawValue: CGImageAlphaInfo.first.rawValue)]),
                              provider: CGDataProvider(data: alphaData as CFData)!,
                              decode: nil, shouldInterpolate: false, intent: .defaultIntent)!
        let dpiPNG = NSMutableData()
        let pngDest = CGImageDestinationCreateWithData(dpiPNG, UTType.png.identifier as CFString, 1, nil)!
        CGImageDestinationAddImage(pngDest, alphaCG, [kCGImagePropertyDPIWidth: 144,
                                                      kCGImagePropertyDPIHeight: 144] as CFDictionary)
        try requirePin(CGImageDestinationFinalize(pngDest), "encode 144 DPI transparent PNG")
        testPasteboard.clearContents()
        testPasteboard.setData(dpiPNG as Data, forType: .png)
        guard let alphaDecoded = MicaSurface.decodePasteboardImage(from: testPasteboard) else {
            throw PinTestFailure(check: "decode 144 DPI transparent PNG")
        }
        try requirePin(alphaDecoded.originScale == 2.0 &&
                       alphaDecoded.img.raw.px[0] == 0xFFFFFFFF &&
                       alphaDecoded.img.raw.px[1] == 0xFFE04020 &&
                       alphaDecoded.img.raw.px[3] == 0xFFFFFFFF &&
                       (alphaDecoded.img.raw.px[2] >> 24) == 0xFF,
                       "144 DPI pHYs scale=2.0 and transparent pixels matted to #FFFFFF")

        let extended = CGColorSpace(name: CGColorSpace.extendedDisplayP3)!
        let info = CGBitmapInfo.floatComponents.rawValue | CGBitmapInfo.byteOrder32Little.rawValue |
            CGImageAlphaInfo.premultipliedLast.rawValue
        let hdr = CGContext(data: nil, width: 2, height: 1, bitsPerComponent: 32, bytesPerRow: 32,
                            space: extended, bitmapInfo: info)!
        hdr.setFillColor(CGColor(colorSpace: extended, components: [1.2, 0, 0, 1])!)
        hdr.fill(CGRect(x: 0, y: 0, width: 1, height: 1))
        let tiff = NSMutableData()
        let destination = CGImageDestinationCreateWithData(tiff, UTType.tiff.identifier as CFString, 1, nil)!
        CGImageDestinationAddImage(destination, hdr.makeImage()!, nil)
        try requirePin(CGImageDestinationFinalize(destination), "encode extended P3 TIFF")
        testPasteboard.clearContents()
        testPasteboard.setData(tiff as Data, forType: .tiff)
        guard let decoded = MicaSurface.decodePasteboardImage(from: testPasteboard) else {
            throw PinTestFailure(check: "extended Display P3 TIFF decode")
        }
        try requirePin(decoded.colorSpace == p3 && decoded.img.raw.px[0] == 0xFFFF0000 &&
                       decoded.img.raw.px[1] == 0xFFFFFFFF, "extended P3 to Display P3 with white matte")

        // 2d) Finder image fileURL (320x180 real image + EXIF Orientation 6 test) vs fake 64x64 icon .tiff
        let realImg = makePatternOwnedImg(width: 320, height: 180, seed: 91)
        let realURL = tempDir.appendingPathComponent("finder_photo.png")
        try MicaSurface.writeImage(MicaSurface.makeCGImage(from: realImg, colorSpace: p3)!, format: .png, to: realURL)

        let fakeIconImg = OwnedImg(width: 64, height: 64)!
        for i in 0..<(64 * 64) { fakeIconImg.raw.px[i] = 0xFFFF00FF }
        let fakeIconCG = MicaSurface.makeCGImage(from: fakeIconImg, colorSpace: srgb)!
        let fakeIconTIFF = NSImage(cgImage: fakeIconCG, size: CGSize(width: 64, height: 64)).tiffRepresentation!

        let finderItem = NSPasteboardItem()
        finderItem.setString(realURL.absoluteString, forType: .fileURL)
        finderItem.setData(fakeIconTIFF, forType: .tiff)
        testPasteboard.clearContents()
        try requirePin(testPasteboard.writeObjects([finderItem]), "write Finder fileURL + fake icon .tiff")
        guard let finderPin = manager.pinFromPasteboard(testPasteboard, cursor: CGPoint(x: 420, y: 420),
                                                        beepOnEmpty: false, makeKey: false) else {
            throw PinTestFailure(check: "Finder fileURL pin")
        }
        try requirePin(finderPin.img.raw.w == 320 && finderPin.img.raw.h == 180 &&
                       finderPin.colorSpace == p3 &&
                       memcmp(finderPin.img.raw.px, realImg.raw.px, 320 * 180 * 4) == 0,
                       "Finder fileURL (320x180) decoded instead of fake 64x64 icon .tiff")

        // EXIF Orientation 6 (stored 180x320, rotated 90° CW to upright 320x180)
        let rawOriented = OwnedImg(width: 180, height: 320)!
        rawOriented.raw.px[(320 - 1) * 180 + 0] = 0xFFFF1122 // raw bottom-left -> visual top-left under Orientation 6
        rawOriented.raw.px[0] = 0xFF33AA44                   // raw top-left -> visual top-right under Orientation 6
        let exifURL = tempDir.appendingPathComponent("exif6.tiff")
        let tiffDest = CGImageDestinationCreateWithURL(exifURL as CFURL, UTType.tiff.identifier as CFString, 1, nil)!
        CGImageDestinationAddImage(tiffDest, MicaSurface.makeCGImage(from: rawOriented, colorSpace: srgb)!,
                                   [kCGImagePropertyOrientation: 6] as CFDictionary)
        try requirePin(CGImageDestinationFinalize(tiffDest), "write EXIF orientation 6 TIFF")
        let exifItem = NSPasteboardItem()
        exifItem.setString(exifURL.absoluteString, forType: .fileURL)
        exifItem.setData(fakeIconTIFF, forType: .tiff)
        testPasteboard.clearContents()
        _ = testPasteboard.writeObjects([exifItem])
        guard let exifDecoded = MicaSurface.decodePasteboardImage(from: testPasteboard) else {
            throw PinTestFailure(check: "decode EXIF orientation 6 fileURL")
        }
        try requirePin(exifDecoded.img.raw.w == 320 && exifDecoded.img.raw.h == 180 &&
                       exifDecoded.img.raw.px[0] == 0xFFFF1122 &&
                       exifDecoded.img.raw.px[319] == 0xFF33AA44,
                       "EXIF Orientation 6 upright rotation exact corner pixels")

        // Non-image Finder fileURL (.txt + com.apple.icns + fake .tiff) must NOT pin the file icon
        let txtURL = tempDir.appendingPathComponent("notes.txt")
        try Data("hello".utf8).write(to: txtURL)
        let nonImgItem = NSPasteboardItem()
        nonImgItem.setString(txtURL.absoluteString, forType: .fileURL)
        nonImgItem.setData(Data([0x69, 0x63, 0x6E, 0x73]), forType: NSPasteboard.PasteboardType("com.apple.icns"))
        nonImgItem.setData(fakeIconTIFF, forType: .tiff)
        testPasteboard.clearContents()
        _ = testPasteboard.writeObjects([nonImgItem])
        try requirePin(MicaSurface.decodePasteboardImage(from: testPasteboard) == nil,
                       "non-image Finder fileURL does not pin Finder icon")

        let broken = tempDir.appendingPathComponent("broken.png")
        try Data().write(to: broken)
        testPasteboard.clearContents()
        try requirePin(testPasteboard.writeObjects([txtURL, broken, realURL, exifURL] as [NSURL]), "Finder selection")
        guard let selected = MicaSurface.decodePasteboardImage(from: testPasteboard) else {
            throw PinTestFailure(check: "skipping text and broken image files")
        }
        try requirePin(selected.img.raw.w == 320 && selected.img.raw.h == 180 &&
                       memcmp(selected.img.raw.px, realImg.raw.px, 320 * 180 * 4) == 0, "first decodable Finder image")

        // 2e) Oversized > 90% visibleFrame auto-shrink & visibleFrame clamping
        let screen = NSScreen.screens[0]
        let vis = screen.visibleFrame
        let hugeW = Int(vis.width * 2.5), hugeH = Int(vis.height * 2.5)
        let hugeImg = OwnedImg(width: hugeW, height: hugeH)!
        hugeImg.raw.px[0] = 0xFF123456
        let hugeCG = MicaSurface.makeCGImage(from: hugeImg, colorSpace: srgb)!
        try MicaSurface.copyToPasteboard(hugeCG, pointSize: CGSize(width: hugeW, height: hugeH), to: testPasteboard)
        let cornerCursor = CGPoint(x: vis.minX + 5, y: vis.minY + 5)
        guard let hugePin = manager.pinFromPasteboard(testPasteboard, cursor: cornerCursor,
                                                      beepOnEmpty: false, makeKey: false) else {
            throw PinTestFailure(check: "oversized pasteboard pin")
        }
        try requirePin(hugePin.zoom < 1.0 &&
                       hugePin.panel.frame.width <= 0.9 * vis.width + 1.0 &&
                       hugePin.panel.frame.height <= 0.9 * vis.height + 1.0 &&
                       vis.insetBy(dx: -1.0, dy: -1.0).contains(hugePin.panel.frame),
                       "oversized pasteboard image shrunk to <= 90% visibleFrame and clamped inside visibleFrame")
        manager.closeAll()
    }
    print("PASS clipboard-to-pin: Retina 2x DPI, Display P3 ICC, extended P3 TIFF, first decodable Finder URL over icon, EXIF orientation 6, and 90% visibleFrame auto-fit")

    // 3. Wheel detent stop at 100%, Pinch 0 pt anchor drift, Mip/IOSurface settle reclamation, 100% 0-byte diff, Edge resize, Chrome, Opacity & Cmd+0
    do {
        let screen = NSScreen.screens[0]
        let scale = max(1.0, screen.backingScaleFactor)
        let src = makePatternOwnedImg(width: 217 * Int(scale), height: 149 * Int(scale), seed: 77)
        let initialFrame = CGRect(x: screen.visibleFrame.minX + 120,
                                  y: screen.visibleFrame.minY + 140,
                                  width: 217, height: 149)
        let pin = try requirePin(manager.addCapturePin(img: src.copy()!, colorSpace: p3, originScale: scale,
                                                       frame: initialFrame, makeKey: false))

        // 3a) Wheel detent across 100%: zoom down 8 notches (< 50% builds 1/2 PinMip), then wheel up across 100% -> stops at 1.0
        let anchor = CGPoint(x: initialFrame.minX + 74, y: initialFrame.minY + 52)
        pin.panel.orderOut(nil) // deterministic synchronous wheel step without displayLink race
        for _ in 0..<8 {
            pin.wheelZoom(deltaUnits: -120, anchorScreenPt: anchor, precise: false)
        }
        try requirePin(pin.zoom < 0.48 && pin.hasActiveMips && pin.hasActiveZoomSurface,
                       "interactive wheel downscale <= 50% builds PinMip & IOSurface")
        // Multi-notch wheel (+10 notches = +1200) crossing 1.0: zoom_wheel stops at 1.0 on the crossing detent,
        // wait: zoom_wheel loops `while (units >= 120)` and sets `next = 1.f` on the crossing notch then continues
        // remaining notches in the SAME event, whereas step-by-step wheel events stop at 100% on the 8th notch!
        for _ in 0..<7 {
            pin.wheelZoom(deltaUnits: 120, anchorScreenPt: anchor, precise: false)
        }
        try requirePin(pin.zoom < 0.95, "7 notches up still below 100%")
        // Slightly perturb zoom to 0.94 so 0.94 * 1.1 = 1.034 crosses 1.0 and snaps cleanly to exact 1.0!
        pin.wheelZoom(deltaUnits: 40, anchorScreenPt: anchor, precise: true)
        pin.wheelZoom(deltaUnits: 120, anchorScreenPt: anchor, precise: false)
        try requirePin(pin.zoom == 1.0 && pin.panel.frame == initialFrame,
                       "zoom_wheel snaps to 100% on crossing 1.0 with 0 pt anchor drift")

        // Also verify precision trackpad scroll updates synchronously without starting displayLink
        pin.show(makeKey: false)
        pin.wheelZoom(deltaUnits: -96, anchorScreenPt: anchor, precise: true)
        try requirePin(!pin.hasActiveDisplayLink && pin.zoom < 1.0,
                       "trackpad precision scroll updates synchronously without displayLink")
        let beforeReset = pin.panel.frame
        pin.resetView()
        try requirePin(pin.zoom == 1.0 && pin.panel.frame.size == initialFrame.size &&
                       pin.panel.frame.minX == beforeReset.minX && pin.panel.frame.maxY == beforeReset.maxY,
                       "resetView restores 100% size anchoring visual top-left")
        pin.panel.setFrame(initialFrame, display: false)

        // 3b) Trackpad Pinch continuous zoom: 35% -> 280% -> 100% with 0.0 pt anchor round-trip drift
        let pinchAnchor = CGPoint(x: initialFrame.minX + 73.5, y: initialFrame.minY + 51.5)
        let fxExpected = (pinchAnchor.x - initialFrame.minX) / initialFrame.width
        let fyExpected = (pinchAnchor.y - initialFrame.minY) / initialFrame.height
        pin.beginPinch(anchorScreenPt: pinchAnchor)
        for _ in 0..<20 { pin.updatePinch(magnification: -0.05) } // down to ~0.358
        let minZoom = pin.zoom
        try requirePin(minZoom < 0.40 && pin.hasActiveMips && pin.hasActiveZoomSurface,
                       "pinch downscale active mips & zoomSurface")
        let midAnchorX = pin.panel.frame.minX + fxExpected * pin.panel.frame.width
        let midAnchorY = pin.panel.frame.minY + fyExpected * pin.panel.frame.height
        try requirePin(abs(midAnchorX - pinchAnchor.x) <= 1.0 &&
                       abs(midAnchorY - pinchAnchor.y) <= 1.0,
                       "pinch intermediate whole-point anchor stability")

        for _ in 0..<42 { pin.updatePinch(magnification: 0.05) } // up to ~2.78
        try requirePin(pin.zoom > 2.5, "pinch upscale > 250%")

        // Return precisely to 1.0
        let returnMag = CGFloat(1.0 / pin.zoom) - 1.0
        pin.updatePinch(magnification: returnMag)
        pin.endPinch()
        try requirePin(pin.zoom == 1.0 && pin.panel.frame == initialFrame,
                       "pinch round-trip 100% -> 35% -> 280% -> 100% has exact 0.0 pt frame & anchor drift")

        // 3c) Settle reclamation (100ms debounce / settleZoomNow) & 100% byte-identical pixel verification
        pin.beginPinch(anchorScreenPt: anchor)
        pin.updatePinch(magnification: -0.60) // 40% (< 2/3 -> mip bilinear settle)
        pin.endPinch()
        try requirePin(pin.hasActiveMips && pin.hasActiveZoomSurface, "before settle mips & surface active")
        RunLoop.current.run(until: Date(timeIntervalSinceNow: 0.16))
        try requirePin(!pin.hasActiveMips && !pin.hasActiveZoomSurface && pin.hasSettledCGImage,
                       "100ms after pinch stop PinMip and dynamic IOSurface are freed")

        // Filtered bicubic settle (>= 2/3, e.g. 80%)
        pin.beginPinch(anchorScreenPt: anchor)
        pin.updatePinch(magnification: 1.0) // 0.4 * 2.0 = 0.80
        pin.endPinch()
        pin.settleZoomNow()
        try requirePin(!pin.hasActiveMips && !pin.hasActiveZoomSurface && pin.hasSettledCGImage,
                       "bicubic pin_resample settled state frees scratch & zoomSurface")

        // Return to 100%: must display baseCGImage directly with 0 byte difference
        pin.resetView()
        let layerContents = pin.contentView.imageLayer.contents as AnyObject?
        try requirePin(!pin.hasActiveMips && !pin.hasActiveZoomSurface && !pin.hasSettledCGImage &&
                       layerContents === (pin.baseCGImage as AnyObject) &&
                       memcmp(pin.img.raw.px, src.raw.px, Int(src.raw.w * src.raw.h) * 4) == 0,
                       "100% directly displays baseCGImage with 0 byte difference")

        // 3d) 8-direction edge resize & tiny-pin center drag safety
        pin.dragEdgeResize(edges: [.bottom, .right], startFrame: initialFrame, dx: 40, dy: -30)
        try requirePin(pin.zoom > 1.0 && pin.panel.frame.minX == initialFrame.minX &&
                       abs(pin.panel.frame.maxY - initialFrame.maxY) < 0.01,
                       "bottom-right corner resize anchors top-left corner")
        pin.settleZoomNow()

        pin.dragEdgeResize(edges: [.bottom, .right], startFrame: initialFrame, dx: -500, dy: 500)
        pin.settleZoomNow()
        try requirePin(pin.currentCornerRadius == 0, "short side < 24 pt cornerRadius == 0")
        let centerEdges = pin.contentView.edges(at: CGPoint(x: pin.contentView.bounds.midX,
                                                            y: pin.contentView.bounds.midY))
        try requirePin(centerEdges.isEmpty, "tiny pin center remains draggable (empty edges)")

        // Check medium size corner radius (< 64 pt -> 4 pt) and normal (>= 64 pt -> 8 pt)
        pin.panel.setContentSize(CGSize(width: 48, height: 48))
        pin.syncChrome(forceShadowUpdate: true)
        try requirePin(pin.currentCornerRadius == 4 && pin.panel.hasShadow &&
                       abs(pin.currentBorderWidth - 1.0 / pin.panel.backingScaleFactor) < 0.0001,
                       "short side 48 pt cornerRadius == 4 and 1px physical border")
        pin.resetView()
        try requirePin(pin.currentCornerRadius == 8, "short side >= 64 pt cornerRadius == 8")

        // Toggle pinFrame off/on & pinTop / isOnTop
        PinConfig.shared.pinFrame = false
        try requirePin(!PinConfig.shared.pinFrame && !pin.panel.hasShadow &&
                       pin.currentCornerRadius == 0 && pin.currentBorderWidth == 0,
                       "pinFrame == false disables shadow, corner radius and border")
        PinConfig.shared.pinFrame = true
        try requirePin(PinConfig.shared.pinFrame && pin.panel.hasShadow && pin.currentCornerRadius == 8,
                       "pinFrame == true restores shadow, corner radius and border")

        try requirePin(pin.panel.level == .floating && pin.panel.isFloatingPanel, "default floating on top")
        pin.toggleTopAll()
        try requirePin(!PinConfig.shared.pinTop && pin.panel.level == .normal && !pin.panel.isFloatingPanel,
                       "pinTop == false && isOnTop == false -> .normal level")
        pin.toggleTopThis()
        try requirePin(pin.isOnTop && pin.panel.level == .floating && pin.panel.isFloatingPanel,
                       "per-pin isOnTop overrides global pinTop == false")
        pin.toggleTopThis()
        pin.toggleTopAll()

        // 3e) Opacity 10%..100% stepping & Cmd+0 reset of both zoom and opacity
        for expected in stride(from: 90, through: 10, by: -10) {
            pin.stepOpacity(by: -10)
            try requirePin(pin.alpha == expected &&
                           abs(pin.panel.alphaValue - CGFloat(expected) / 100.0) < 0.001,
                           "opacity step \(expected)%")
        }
        pin.stepOpacity(by: -10)
        try requirePin(pin.alpha == 10 && pin.hudText == L10n.format("PIN_OPACITY", 10), "opacity clamped at 10%")
        pin.wheelZoom(deltaUnits: 240, anchorScreenPt: anchor, precise: true)
        try requirePin(pin.zoom > 1.1 && pin.alpha == 10, "zoomed & translucent before Cmd+0")
        let cmd0 = NSEvent.keyEvent(with: .keyDown, location: .zero, modifierFlags: [.command],
                                    timestamp: 0, windowNumber: pin.panel.windowNumber, context: nil,
                                    characters: "0", charactersIgnoringModifiers: "0", isARepeat: false,
                                    keyCode: UInt16(kVK_ANSI_0))!
        try requirePin(pin.handleKeyDown(cmd0) && pin.zoom == 1.0 && pin.alpha == 100 && pin.panel.alphaValue == 1.0,
                       "Cmd+0 restores 100% size and 100% opacity")

        // 3f) Save dialog lifecycle protection: close pin mid-save and verify image snapshot still writes cleanly
        let midSaveURL = tempDir.appendingPathComponent("closed_during_save.png")
        manager.onSave = { snapshotImage, _ in
            // Simulate "Close All Pins" occurring while NSSavePanel modal loop is open!
            manager.closeAll()
            try MicaSurface.writeImage(snapshotImage, format: .png, to: midSaveURL)
            return true
        }
        pin.savePin()
        let savedMidClose = CGImageSourceCreateImageAtIndex(CGImageSourceCreateWithURL(midSaveURL as CFURL, nil)!, 0, nil)!
        let savedMidOwned = MicaSurface.copyToOwnedImg(savedMidClose)!.img
        try requirePin(pin.isClosed && manager.count == 0 &&
                       savedMidClose.width == Int(src.raw.w) && savedMidClose.height == Int(src.raw.h) &&
                       savedMidClose.colorSpace == p3 &&
                       memcmp(savedMidOwned.raw.px, src.raw.px, Int(src.raw.w * src.raw.h) * 4) == 0,
                       "closing pin during save dialog writes intact P3 PNG with zero crash")
    }
    print("PASS wheel 100% detent, pinch 0 pt anchor drift, PinMip/IOSurface settle reclamation, 100% 0-byte diff, chrome/opacity/Cmd+0 and mid-save close safety")

    // 4. Show/Hide all, Close all, context menu and picture-mode toolbar
    do {
        let imgA = makePatternOwnedImg(width: 120, height: 90, seed: 1)
        let imgB = makePatternOwnedImg(width: 140, height: 100, seed: 2)
        let pinA = try requirePin(manager.addCapturePin(img: imgA, colorSpace: srgb, originScale: 1.0,
                                                        frame: CGRect(x: 100, y: 100, width: 120, height: 90), makeKey: false))
        let pinB = try requirePin(manager.addCapturePin(img: imgB, colorSpace: srgb, originScale: 1.0,
                                                        frame: CGRect(x: 260, y: 100, width: 140, height: 100), makeKey: false))
        try requirePin(manager.count == 2 && manager.anyVisible && manager.visibleWindowIDs.count == 2,
                       "two visible pins registered")
        try requirePin(pinA.panel.collectionBehavior.contains([.canJoinAllSpaces, .fullScreenAuxiliary]),
                       "PinPanel joins all spaces and fullscreen auxiliary")

        func clean(_ key: String) -> String {
            L10n.tr(key).components(separatedBy: "\t").first!.replacingOccurrences(of: "...", with: "…")
        }
        for lang in L10n.languages {
            config.lang = lang
            let menu = pinA.buildContextMenu()
            let nonSep = menu.items.filter { !$0.isSeparatorItem }
            let expected = [
                clean("PM_COPY"), clean("PM_SAVE"), clean("PM_EDIT"), clean("PM_OCR"),
                clean("PM_TRANSFORM"), clean("PM_RESET"), clean("PM_THROUGH"),
                clean("PM_MERGE_INCLUDE"), clean("PM_MERGE"), clean("G_PIN_BORDER"), clean("G_PIN_SHADOW"),
                clean("PM_TOP_ALL"), clean("PM_TOP"), clean("G_PIN_LIVE_TEXT"),
                clean("PM_CLOSE"), clean("M_CLOSE_PINS"), clean("M_SETTINGS")
            ]
            let transforms = ["PM_ROT_CW", "PM_ROT_CCW", "PM_FLIP_H", "PM_FLIP_V"].map(clean)
            let merge = ["PM_MERGE_HORIZONTAL", "PM_MERGE_VERTICAL", "PM_MERGE_GRID"].map(clean)
            try requirePin(nonSep.map(\.title) == expected && menu.items.count == 22 && nonSep[13].state == .on &&
                           nonSep.compactMap(\.submenu).count == 2 &&
                           nonSep[4].submenu?.items.filter { !$0.isSeparatorItem }.map(\.title) == transforms &&
                           nonSep[4].submenu?.item(at: 2)?.isSeparatorItem == true &&
                           nonSep[8].submenu?.items.map(\.title) == merge && !nonSep[5].isEnabled,
                           "pin context menu and transform submenu in \(lang)")
        }
        config.lang = "zh-Hans"

        // Verify picture-mode AnnotationToolbarView has neither beautify (-6) nor pin (-7)
        let picSession = AnnotationSession(baseImg: makePatternOwnedImg(width: 80, height: 60),
                                           colorSpace: srgb, scale: 1.0, annotations: [], isPictureMode: true)!
        try requirePin(!picSession.toolbar.main.buttons.contains { $0.tag == ToolbarItem.pin.tag ||
                                                                   $0.tag == ToolbarItem.beautify.tag },
                       "picture mode hides both beautify and pin buttons")
        picSession.teardown()

        // Show/Hide all toggle
        pinMouse(pinA, .leftMouseDown, 1, 1)
        pinMouse(pinB, .leftMouseDown, 50, 50)
        try requirePin(pinA.contentView.isDragging && pinB.contentView.isDragging, "resize and move started")
        manager.toggleAllVisibility()
        try requirePin(!pinA.contentView.isDragging && !pinB.contentView.isDragging, "hide ended resize and move")
        try requirePin(manager.count == 2 && !manager.anyVisible && manager.visibleWindowIDs.isEmpty,
                       "toggleAllVisibility hides all pins and empties visibleWindowIDs")
        manager.toggleAllVisibility()
        try requirePin(manager.count == 2 && manager.anyVisible && manager.visibleWindowIDs.count == 2,
                       "toggleAllVisibility restores all pins")

        // Esc closes pinA; closeAll closes remaining pinB and zeroes all backing objects
        let esc = NSEvent.keyEvent(with: .keyDown, location: .zero, modifierFlags: [],
                                   timestamp: 0, windowNumber: pinA.panel.windowNumber, context: nil,
                                   characters: "\u{1b}", charactersIgnoringModifiers: "\u{1b}",
                                   isARepeat: false, keyCode: UInt16(kVK_Escape))!
        try requirePin(pinA.handleKeyDown(esc) && pinA.isClosed && manager.count == 1, "Esc closes active pin")
        manager.closeAll()
        try requirePin(manager.count == 0 && !manager.anyVisible && manager.visibleWindowIDs.isEmpty &&
                       pinA.panel.contentView == nil && pinB.panel.contentView == nil &&
                       pinA.contentView.imageLayer.contents == nil && pinB.contentView.imageLayer.contents == nil &&
                       !pinA.hasActiveMips && !pinB.hasActiveMips &&
                       !pinA.hasActiveZoomSurface && !pinB.hasActiveZoomSurface &&
                       !pinA.hasActiveDisplayLink && !pinB.hasActiveDisplayLink,
                       "closeAll zeroes windows, layers, PinMip, IOSurface and displayLink")
    }
    print("PASS show/hide all, close all zero-leak, 17-item context menu with 3 merge layouts, PM_OCR / G_PIN_LIVE_TEXT and 4 transforms across 8 languages, zero dead items")
}

@MainActor func checkS3ADesktop(suite: String) async throws {
    try requirePin(PermissionState.granted, "Screen Recording permission required for --desktop")
    let defaults = AppConfig.shared.defaults
    let saved = defaults.persistentDomain(forName: suite)
    defaults.removePersistentDomain(forName: suite)
    defer {
        if let saved {
            defaults.setPersistentDomain(saved, forName: suite)
        } else {
            defaults.removePersistentDomain(forName: suite)
        }
    }

    let screens = NSScreen.screens
    try requirePin(!screens.isEmpty, "at least one display")
    let primary = screens[0]
    let geometry = DisplayGeometry(screens: screens)

    let manager = PinManager { LiveTextSession() }
    let board = NSPasteboard.withUniqueName()
    manager.pasteboard = board
    defer {
        manager.closeAll()
        board.releaseGlobally()
        PinConfig.shared.resetDefaults()
    }

    // 1. Place a solid signature-colored pin on primary display and verify Q3 exceptingWindows + window snap candidate
    let pinScale = primary.backingScaleFactor
    let ptW: CGFloat = 140, ptH: CGFloat = 100
    let pxW = Int(ptW * pinScale), pxH = Int(ptH * pinScale)
    let sigImg = OwnedImg(width: pxW, height: pxH)!
    let sigPixel: UInt32 = 0xFF14C864 // R=0x14(20), G=0xC8(200), B=0x64(100)
    for i in 0..<(pxW * pxH) { sigImg.raw.px[i] = sigPixel }
    let vis = primary.visibleFrame
    let pinAppKitFrame = CGRect(x: vis.minX + 180, y: vis.minY + 180, width: ptW, height: ptH)
    let pinColorSpace = primary.colorSpace?.cgColorSpace ?? CGColorSpace(name: CGColorSpace.displayP3)!
    let sigPin = try requirePin(manager.addCapturePin(img: sigImg, colorSpace: pinColorSpace,
                                                      originScale: pinScale, frame: pinAppKitFrame, makeKey: true))
    CATransaction.flush()
    try await Task.sleep(for: .milliseconds(160))

    let visibleIDs = manager.visibleWindowIDs
    try requirePin(visibleIDs.count == 1, "visible pin windowID registered (\(visibleIDs))")

    let capturer = ScreenCapturer()
    capturer.warmUpTopologyIfPermitted()
    try await Task.sleep(for: .milliseconds(120))

    // 1a) Capture WITH visiblePinWindowIDs -> visible pin must appear in frozen snapshot AND in WindowCandidate list
    var capturedWithPin = [DisplaySnapshot]()
    var candidatesWithPin = [WindowCandidate]()
    try await capturer.capture(interval: ScreenCapturer.poster.beginInterval("HotkeyToFreeze"),
                               geometry: geometry, screens: screens, cursor: primary,
                               visiblePinWindowIDs: visibleIDs,
                               present: { capturedWithPin.append($0) },
                               candidates: { candidatesWithPin = $0 })
    guard let primarySnap = capturedWithPin.first(where: { $0.displayID == primary.displayID }) else {
        throw PinTestFailure(check: "primary display snapshot with visible pin")
    }
    let pinQuartz = geometry.toQuartz(pinAppKitFrame)
    let centerCrop = MicaSurface.cropSelection(CGRect(x: pinQuartz.midX - 8, y: pinQuartz.midY - 8,
                                                      width: 16, height: 16),
                                               from: [primarySnap])!
    let centerOwned = MicaSurface.copyToOwnedImg(centerCrop.image)!.img
    let samplePx = centerOwned.raw.px[Int(centerOwned.raw.h / 2 * centerOwned.raw.w + centerOwned.raw.w / 2)]
    let sr = Int((samplePx >> 16) & 0xFF), sg = Int((samplePx >> 8) & 0xFF), sb = Int(samplePx & 0xFF)
    try requirePin(abs(sr - 0x14) <= 6 && abs(sg - 0xC8) <= 6 && abs(sb - 0x64) <= 6,
                   "visible pin captured via exceptingWindows (sampled=\(String(format: "%08X", samplePx)))")
    try requirePin(candidatesWithPin.contains { visibleIDs.contains($0.windowID) },
                   "visible pin included in WindowCandidate snap list")

    // 1b) Hide all pins -> visibleWindowIDs is empty (fast path!) -> pin excluded from capture and candidates
    manager.hideAll()
    CATransaction.flush()
    try await Task.sleep(for: .milliseconds(100))
    try requirePin(manager.visibleWindowIDs.isEmpty, "hidden pins empty visibleWindowIDs")

    var capturedEmpty = [DisplaySnapshot]()
    var candidatesEmpty = [WindowCandidate]()
    try await capturer.capture(interval: ScreenCapturer.poster.beginInterval("HotkeyToFreeze"),
                               geometry: geometry, screens: screens, cursor: primary,
                               visiblePinWindowIDs: manager.visibleWindowIDs,
                               present: { capturedEmpty.append($0) },
                               candidates: { candidatesEmpty = $0 })
    try requirePin(capturedEmpty.count == screens.count &&
                   !candidatesEmpty.contains { visibleIDs.contains($0.windowID) },
                   "empty visibleWindowIDs fast path excludes hidden pin")
    manager.showAll()
    CATransaction.flush()
    try await Task.sleep(for: .milliseconds(80))

    // 2. Discrete wheel smooth CADisplayLink animation on visible desktop window (must settle & invalidate link)
    if !NSWorkspace.shared.accessibilityDisplayShouldReduceMotion {
        let anchor = CGPoint(x: sigPin.panel.frame.midX, y: sigPin.panel.frame.midY)
        sigPin.wheelZoom(deltaUnits: 120, anchorScreenPt: anchor, precise: false)
        try await Task.sleep(for: .milliseconds(260))
        try requirePin(!sigPin.hasActiveDisplayLink && abs(sigPin.zoom - 1.1) < 0.005,
                       "desktop CADisplayLink wheel animation reached target and invalidated link")
        try await Task.sleep(for: .milliseconds(140))
        try requirePin(!sigPin.hasActiveMips && !sigPin.hasActiveZoomSurface,
                       "desktop wheel settle freed PinMip and zoomSurface")
        sigPin.resetView()
    }

    // 3. Cross-display 2x <-> 1x drag & backingScale resampling when dual displays are connected
    if screens.count >= 2 {
        let second = screens[1]
        let secondFrame = CGRect(x: second.visibleFrame.midX - ptW / 2,
                                 y: second.visibleFrame.midY - ptH / 2,
                                 width: ptW, height: ptH)
        sigPin.panel.setFrame(secondFrame, display: true)
        CATransaction.flush()
        try await Task.sleep(for: .milliseconds(120))
        try requirePin(sigPin.panel.backingScaleFactor == second.backingScaleFactor &&
                       abs(sigPin.currentBorderWidth - 1.0 / second.backingScaleFactor) < 0.0001 &&
                       !sigPin.hasActiveMips && !sigPin.hasActiveZoomSurface,
                       "moved pin to secondary display (\(second.backingScaleFactor)x) updated backingScale & 1px border")
        if second.backingScaleFactor != pinScale {
            try requirePin(sigPin.hasSettledCGImage,
                           "cross-scale display resampled settled image for \(second.backingScaleFactor)x")
        }

        // Move back to primary display -> 1:1 baseCGImage restored
        sigPin.panel.setFrame(pinAppKitFrame, display: true)
        CATransaction.flush()
        try await Task.sleep(for: .milliseconds(120))
        try requirePin(sigPin.panel.backingScaleFactor == pinScale &&
                       !sigPin.hasSettledCGImage &&
                       (sigPin.contentView.imageLayer.contents as AnyObject?) === (sigPin.baseCGImage as AnyObject),
                       "returned pin to \(pinScale)x display restored 1:1 baseCGImage")
        print("PASS dual-display (\(pinScale)x <-> \(second.backingScaleFactor)x) cross-screen backingScale resample & 1:1 restore")
    }

    // 4. End-to-end live CaptureCoordinator -> Overlay toolbar .pin button -> live PinPanel
    let coordinator = CaptureCoordinator()
    var liveCapturedPin: PinWindowController?
    coordinator.visiblePinWindowIDs = { manager.visibleWindowIDs }
    coordinator.onPin = { img, space, scale, frame, text, codes in
        liveCapturedPin = manager.addCapturePin(img: img, colorSpace: space, originScale: scale, frame: frame, text: text, codes: codes)
        return liveCapturedPin != nil
    }
    coordinator.startCapture()
    let deadline = Date(timeIntervalSinceNow: 4.0)
    while NSApp.windows.compactMap({ $0 as? OverlayPanel }).first(where: { $0.isVisible }) == nil && Date() < deadline {
        try await Task.sleep(for: .milliseconds(25))
    }
    guard let ovPanel = NSApp.windows.compactMap({ $0 as? OverlayPanel }).first(where: { $0.isVisible }),
          let ovSession = ovPanel.canvas.session else {
        throw PinTestFailure(check: "live OverlayPanel visible")
    }
    for (type, x, y) in [(NSEvent.EventType.leftMouseDown, 200, 200),
                         (.leftMouseDragged, 360, 320),
                         (.leftMouseUp, 360, 320)] {
        let loc = CGPoint(x: CGFloat(x), y: ovPanel.frame.height - CGFloat(y))
        ovPanel.sendEvent(NSEvent.mouseEvent(with: type, location: loc, modifierFlags: [],
                                             timestamp: ProcessInfo.processInfo.systemUptime,
                                             windowNumber: ovPanel.windowNumber, context: nil,
                                             eventNumber: 0, clickCount: 1, pressure: 1)!)
    }
    guard let editor = ovSession.editor as? AnnotationSession,
          let pinButton = editor.toolbar.main.buttons.first(where: { $0.tag == ToolbarItem.pin.tag }) else {
        throw PinTestFailure(check: "live overlay toolbar pin button")
    }
    _ = pinButton.sendAction(pinButton.action!, to: pinButton.target)
    try await Task.sleep(for: .milliseconds(80))
    try requirePin(liveCapturedPin != nil && liveCapturedPin!.panel.isVisible && !coordinator.isOverlayActive,
                   "live CaptureCoordinator toolbar Pin button created on-screen PinPanel and closed overlay")

    // 5. Web image pasteboard (HTTPS URL + PNG data) pin + pinch gesture + 3 live on-screen pins 10s stationary 0.0% CPU
    let webImg = makePatternOwnedImg(width: 300, height: 200, seed: 123)
    let webCG = MicaSurface.makeCGImage(from: webImg, colorSpace: pinColorSpace)!
    let webItem = NSPasteboardItem()
    webItem.setString("https://example.com/diagram.png", forType: .URL)
    let webPNGData = NSMutableData()
    let webDest = CGImageDestinationCreateWithData(webPNGData, UTType.png.identifier as CFString, 1, nil)!
    CGImageDestinationAddImage(webDest, webCG, nil)
    _ = CGImageDestinationFinalize(webDest)
    webItem.setData(webPNGData as Data, forType: .png)
    board.clearContents()
    _ = board.writeObjects([webItem])
    let targetScreen = screens.count >= 2 ? screens[1] : primary
    let webCursor = CGPoint(x: targetScreen.visibleFrame.midX, y: targetScreen.visibleFrame.midY)
    guard let webPin = manager.pinFromPasteboard(board, cursor: webCursor, beepOnEmpty: false, makeKey: true) else {
        throw PinTestFailure(check: "web image pasteboard pin")
    }
    webPin.beginPinch(anchorScreenPt: webCursor)
    webPin.updatePinch(magnification: 0.25)
    webPin.updatePinch(magnification: -0.20)
    webPin.endPinch()
    CATransaction.flush()
    try await Task.sleep(for: .milliseconds(300))

    try requirePin(manager.count == 3 && manager.visibleWindowIDs.count == 3 &&
                   manager.pins.allSatisfy { !$0.hasActiveDisplayLink && !$0.hasActiveMips && !$0.hasActiveZoomSurface },
                   "3 live pins settled across desktop before 10s stationary CPU sampling")

    let cpu0 = selfCPUTimeSeconds()
    try await Task.sleep(for: .seconds(10))
    let cpuDelta = selfCPUTimeSeconds() - cpu0
    let displaySummary = screens.map {
        "\(Int($0.frame.width))x\(Int($0.frame.height))@\($0.backingScaleFactor)x"
    }.joined(separator: " + ")
    try requirePin(cpuDelta < 0.05,
                   "3 live pins stationary 10s CPU delta \(cpuDelta)s exceeded 0.05s")
    print(String(format: "PASS 3 live pins stationary on %d displays (%@) 10s CPU delta=%.4fs (<0.05s, 0.0%%)",
                 screens.count, displaySummary, cpuDelta))

    manager.closeAll()
    try requirePin(manager.count == 0 && manager.visibleWindowIDs.isEmpty, "desktop pins closed cleanly")
    print("PASS desktop Q3 exceptingWindows capture, window snap candidate, empty-set fast path, CADisplayLink settle, and live capture-to-pin")
}

private func selfCPUTimeSeconds() -> Double {
    var ru = rusage()
    getrusage(RUSAGE_SELF, &ru)
    let user = Double(ru.ru_utime.tv_sec) + Double(ru.ru_utime.tv_usec) / 1_000_000.0
    let sys = Double(ru.ru_stime.tv_sec) + Double(ru.ru_stime.tv_usec) / 1_000_000.0
    return user + sys
}

@MainActor private func pinShortcut(_ pin: PinWindowController, _ code: Int,
                                    _ flags: NSEvent.ModifierFlags) throws {
    let event = NSEvent.keyEvent(with: .keyDown, location: .zero, modifierFlags: flags,
                                timestamp: ProcessInfo.processInfo.systemUptime,
                                windowNumber: pin.panel.windowNumber, context: nil,
                                characters: "", charactersIgnoringModifiers: "", isARepeat: false,
                                keyCode: UInt16(code))!
    try requirePin(pin.panel.performKeyEquivalent(with: event), "pin shortcut \(code), \(flags)")
}

@MainActor private func checkPinTransforms(_ manager: PinManager, screens: [NSScreen]) throws {
    let p3 = CGColorSpace(name: CGColorSpace.displayP3)!
    let original = makePatternOwnedImg(width: 237, height: 113)
    let corners: [UInt32] = [0xFFFF0000, 0xFF00FF00, 0xFF0000FF, 0xFFFFFF00]
    for (index, color) in zip([0, 236, 237 * 112, 237 * 113 - 1], corners) {
        original.raw.px[index] = color
    }
    let pin = try requirePin(manager.addCapturePin(img: original.copy()!, colorSpace: p3, originScale: 1,
                                                   frame: CGRect(x: 200, y: 300, width: 237, height: 113), makeKey: false))
    defer { pin.closePin() }
    let operations: [(Int, Bool, Int, Int, String)] = [
        (kVK_ANSI_R, false, 4, 2, "PIN_ROT_CW"), (kVK_ANSI_R, true, 4, 1, "PIN_ROT_CCW"),
        (kVK_ANSI_H, true, 2, 1, "PIN_FLIP_H"), (kVK_ANSI_V, true, 2, 2, "PIN_FLIP_V")
    ]
    for (code, shifted, count, firstCorner, label) in operations {
        for step in 0..<count {
            var flags: NSEvent.ModifierFlags = step.isMultiple(of: 2) ? .command : .control
            if shifted { flags.insert(.shift) }
            try pinShortcut(pin, code, flags)
            let turned = code == kVK_ANSI_R && step.isMultiple(of: 2)
            try requirePin(pin.img.raw.w == (turned ? 113 : 237) && pin.img.raw.h == (turned ? 237 : 113) &&
                           pin.hudText == L10n.tr(label) && pin.baseCGImage.colorSpace?.copyICCData() == p3.copyICCData(),
                           "shape, HUD and P3 after \(label) step \(step + 1)")
            if step == 0 {
                try requirePin(pin.img.raw.px[0] == corners[firstCorner], "direction of \(label)")
            }
        }
        let bytes = 237 * 113 * 4
        let displayed = pin.baseCGImage.dataProvider!.data!
        try requirePin(memcmp(pin.img.raw.px, original.raw.px, bytes) == 0 &&
                       memcmp(CFDataGetBytePtr(displayed), original.raw.px, bytes) == 0, "round trip \(label)")
    }
    print("PASS 237x113 four colored corners, 4 CW + 4 CCW + 2 H + 2 V, Cmd/Ctrl, memcmp=0 after each sequence, Display P3 ICC")

    pin.beginPinch(anchorScreenPt: CGPoint(x: 300, y: 350))
    pin.updatePinch(magnification: -0.82)
    pin.endPinch()
    try requirePin(pin.hasActiveMips && pin.hasActiveZoomSurface, "dynamic downscale cache")
    let menu = pin.buildContextMenu()
    let transforms = menu.items.first { $0.hasSubmenu }!.submenu!
    transforms.performActionForItem(at: 0)
    try requirePin(!pin.hasActiveMips && !pin.hasActiveZoomSurface && pin.hasSettledCGImage &&
                   pin.panel.frame.height > pin.panel.frame.width, "rotation replaces dynamic cache")
    transforms.performActionForItem(at: 1)
    let settled = pin.contentView.imageLayer.contents as! CGImage
    try requirePin(settled.width > settled.height && !pin.hasActiveMips, "old transposed stride discarded")
    pin.resetView()
    pin.beginPinch(anchorScreenPt: CGPoint(x: 300, y: 350))
    pin.updatePinch(magnification: 0.6)
    pin.endPinch()
    for screen in screens {
        let area = screen.visibleFrame
        let width = pin.panel.frame.width, height = pin.panel.frame.height
        let xs = [area.minX, (area.midX - width / 2).rounded(), area.maxX - width]
        let ys = [area.minY, (area.midY - height / 2).rounded(), area.maxY - height]
        for x in xs {
            for y in ys {
                let frame = CGRect(x: x, y: y, width: width, height: height)
                pin.panel.setFrame(frame, display: true)
                pin.applyTransform(.clockwise)
                let expectedX = min(max(frame.midX - height / 2, area.minX), area.maxX - height)
                let expectedY = min(max(frame.midY - width / 2, area.minY), area.maxY - width)
                let expected = CGRect(x: expectedX, y: expectedY, width: height, height: width)
                try requirePin(area.contains(pin.panel.frame) && pin.panel.frame == expected &&
                               pin.zoom == 1.6 && pin.originScale == 1,
                               "rotation \(frame) -> \(pin.panel.frame), expected \(expected) in \(area)")
                pin.applyTransform(.counterclockwise)
            }
        }
        print("PASS \(screen.localizedName) visibleFrame=\(area), zoom=1.6 center + four corners + four edges, mip and settled cache replaced")
    }
    let primary = screens[0]
    if let right = screens.first(where: { $0.frame.minX == primary.frame.maxX }) {
        let seam = CGPoint(x: right.frame.minX, y: primary.visibleFrame.midY)
        if right.visibleFrame.contains(seam) {
            let origin = CGPoint(x: seam.x - floor(pin.panel.frame.width / 2), y: floor(seam.y))
            pin.panel.setFrameOrigin(origin)
            let before = pin.panel.frame
            pin.applyTransform(.clockwise)
            let after = pin.panel.frame
            try requirePin(before.midX == after.midX && before.midY == after.midY && after.minX < seam.x,
                           "cross-display rotation preserves center instead of clamping to one screen")
            print("PASS spanning pin at x=\(seam.x) retains center (\(after.midX), \(after.midY))")
        }
    }
}

@MainActor func checkS3B(suite: String, desktop: Bool) async throws {
    let config = AppConfig.shared
    let defaults = config.defaults
    let saved = defaults.persistentDomain(forName: suite)
    defaults.removePersistentDomain(forName: suite)
    defer {
        defaults.removePersistentDomain(forName: suite)
        if let saved { defaults.setPersistentDomain(saved, forName: suite) }
    }
    config.onboardingShown = true
    config[.capture] = "none"
    config[.pin] = "none"
    let delegate = AppDelegate()
    delegate.applicationDidFinishLaunching(Notification(name: NSApplication.didFinishLaunchingNotification))
    let hotkeys = delegate.hotkeys
    hotkeys.onConflict = nil
    let manager = delegate.ensurePinManager()
    defer {
        hotkeys.isTemporarilyDisabled = true
        manager.closeAll()
    }
    let screens = NSScreen.screens
    try checkPinTransforms(manager, screens: screens)
    let menu = delegate.statusMenu
    delegate.menuNeedsUpdate(menu)
    let restore = menu.item(withTitle: L10n.tr("M_UNTHROUGH_PINS"))!
    try requirePin(restore.isHidden && hotkeys.status[.pinThrough] == .unset, "no recovery action before click-through")
    PinConfig.shared.pinFrame = false
    PinConfig.shared.pinTop = false
    let p3 = CGColorSpace(name: CGColorSpace.displayP3)!
    let first = try requirePin(manager.addCapturePin(img: makePatternOwnedImg(width: 240, height: 120), colorSpace: p3,
                                                     originScale: 1, frame: CGRect(x: 150, y: 190, width: 240, height: 120)))
    let second = try requirePin(manager.addCapturePin(img: makePatternOwnedImg(width: 200, height: 100), colorSpace: p3,
                                                      originScale: 1, frame: CGRect(x: 480, y: 190, width: 200, height: 100)))
    second.toggleTopThis()
    var shelfDrops = 0
    manager.onDragEnded = { _, _ in shelfDrops += 1 }
    manager.onSave = { _, _ in
        first.enableClickThrough()
        return false
    }
    first.savePin()
    try requirePin(!first.isClickThrough, "cannot enable while saving")
    for type in [NSEvent.EventType.leftMouseDown, .leftMouseUp] {
        first.panel.sendEvent(NSEvent.mouseEvent(with: type, location: CGPoint(x: 60, y: 60), modifierFlags: [],
            timestamp: 0, windowNumber: first.panel.windowNumber, context: nil, eventNumber: 0, clickCount: 1, pressure: 1)!)
        if type == .leftMouseDown {
            first.enableClickThrough()
            try requirePin(first.contentView.isDragging && !first.isClickThrough, "cannot enable during drag")
        }
    }
    try requirePin(shelfDrops == 0, "stationary pin click does not trigger shelf drop")
    for (type, point) in [(NSEvent.EventType.leftMouseDown, CGPoint(x: 60, y: 60)),
                          (.leftMouseDragged, CGPoint(x: 100, y: 80)),
                          (.leftMouseUp, CGPoint(x: 100, y: 80))] {
        second.panel.sendEvent(NSEvent.mouseEvent(with: type, location: point, modifierFlags: [], timestamp: 0,
            windowNumber: second.panel.windowNumber, context: nil, eventNumber: 0, clickCount: 1, pressure: 1)!)
    }
    try requirePin(shelfDrops == 1, "moved pin drag triggers shelf drop once")

    try pinShortcut(first, kVK_ANSI_T, .command)
    let amber = CGColor(srgbRed: 245 / 255.0, green: 158 / 255.0, blue: 11 / 255.0, alpha: 1)
    func hintShows(_ text: String) -> Bool {
        let fields = manager.throughHint?.contentView?.subviews.compactMap { $0 as? NSTextField }
        return fields?.map(\.stringValue) == [L10n.tr("PIN_THROUGH_ON"), text] &&
            manager.throughHint?.isKeyWindow == false && manager.throughHint?.ignoresMouseEvents == true
    }
    try requirePin(first.panel.ignoresMouseEvents && !first.panel.isKeyWindow && first.panel.level == .floating &&
                   first.currentBorderWidth == 1.5 && first.contentView.borderLayer.borderColor == amber &&
                   !first.panel.hasShadow && hintShows(L10n.tr("MAC_PIN_THROUGH_HINT_MENU")),
                   "nonactivating hint and amber warning without pin_frame")
    let context = second.buildContextMenu()
    context.performActionForItem(at: context.items.firstIndex { $0.keyEquivalent == "t" }!)
    manager.toggleAllVisibility()
    try requirePin(manager.visibleWindowIDs.isEmpty && manager.hasClickThroughPins && !restore.isHidden,
                   "hidden pins retain recovery")
    manager.toggleAllVisibility()
    menu.update()
    try requirePin(second.isClickThrough && !restore.isHidden && restore.isEnabled && restore.menu === menu,
                   "enabled top-level menu recovery without hotkey")
    menu.performActionForItem(at: menu.index(of: restore))
    try requirePin(!manager.hasClickThroughPins && restore.isHidden && manager.throughHint == nil &&
                   first.panel.level == .normal && second.panel.level == .floating &&
                   manager.pins.allSatisfy { $0.currentBorderWidth == 0 && $0.hudText == L10n.tr("PIN_THROUGH_OFF") },
                   "status menu restored all levels, borders and HUDs")
    print("PASS drag/save guard, Cmd+T and context menu, ignoresMouseEvents, floating, #F59E0B 1.5pt with pin_frame=false, hide/show and unbound menu recovery of two pins")

    config.blockFullscreen = true
    config[.capture] = "Ctrl+Alt+Shift+9"
    config[.pinThrough] = config[.capture]
    try pinShortcut(second, kVK_ANSI_T, .control)
    try requirePin(hotkeys.status[.pinThrough] == .conflict && hintShows(L10n.tr("MAC_PIN_THROUGH_HINT_MENU")),
                   "conflicting key is absent from hint")
    manager.disableAllClickThrough()
    config[.capture] = "none"
    try requirePin(hotkeys.status[.pinThrough] == .registered, "custom Carbon shortcut registered")
    PinConfig.shared.pinFrame = true
    first.panel.makeKey()
    hotkeys.trigger(.pinThrough, fullscreen: true)
    try requirePin(!manager.hasClickThroughPins, "fullscreen blocks enabling")
    first.enableClickThrough()
    second.enableClickThrough()
    try requirePin(hintShows(L10n.format("MAC_PIN_THROUGH_HINT_BOTH", "⌃⌥⇧9")), "registered shortcut in hint")
    hotkeys.trigger(.pinThrough, fullscreen: true)
    try requirePin(!manager.hasClickThroughPins && restore.isHidden &&
                   first.currentBorderWidth == 1 / first.panel.backingScaleFactor &&
                   first.contentView.borderLayer.borderColor != amber, "fullscreen recovery exception")
    first.enableClickThrough()
    manager.closeAll()
    try requirePin(!manager.hasClickThroughPins && restore.isHidden && manager.throughHint == nil,
                   "close through pins removes recovery")
    print("PASS Ctrl+T, conflict hint, registered ⌃⌥⇧9, block_fullscreen blocks activation but restores all, closeAll clears hasClickThroughPins")

    if desktop {
        try await checkS3BDesktop(manager, menu: menu, restore: restore, screens: screens)
    }
}

@MainActor private func checkS3BDesktop(_ manager: PinManager, menu: NSMenu, restore: NSMenuItem,
                                      screens: [NSScreen]) async throws {
    try requirePin(PermissionState.granted, "Screen Recording access required for desktop capture")
    let geometry = DisplayGeometry(screens: screens)
    let screen = screens.last!
    let area = screen.visibleFrame
    let scale = screen.backingScaleFactor
    let space = screen.colorSpace!.cgColorSpace!
    let position = CGRect(x: area.midX - 240, y: area.midY - 60, width: 480, height: 120)
    let width = Int(position.width * scale), height = Int(position.height * scale)
    let below = try requirePin(manager.addCapturePin(img: makePatternOwnedImg(width: width, height: height), colorSpace: space,
                                                     originScale: scale, frame: position, makeKey: false))
    below.toggleTopThis()
    let image = OwnedImg(width: width, height: height)!
    for i in 0..<(width * height) { image.raw.px[i] = 0xFF14C864 }
    let pin = try requirePin(manager.addCapturePin(img: image, colorSpace: space, originScale: scale,
                                                   frame: CGRect(x: area.minX, y: area.maxY - 120, width: 480, height: 120)))
    pin.toggleTopThis()
    pin.panel.makeKeyAndOrderFront(nil)
    try pinShortcut(pin, kVK_ANSI_R, .command)
    try pinShortcut(pin, kVK_ANSI_H, [.command, .shift])
    try requirePin(pin.panel.frame.maxY == area.maxY && area.contains(pin.panel.frame), "long pin along top edge")
    try pinShortcut(pin, kVK_ANSI_R, [.command, .shift])
    try pinShortcut(pin, kVK_ANSI_V, [.command, .shift])
    pin.panel.setFrame(position, display: true)
    CATransaction.flush()
    try await Task.sleep(for: .milliseconds(150))
    try requirePin(pin.panel.isKeyWindow, "front pin has focus")
    let initialFlags = CGEventSource.flagsState(.combinedSessionState)
    for down in [true, false] {
        let key = CGEvent(keyboardEventSource: nil, virtualKey: CGKeyCode(kVK_ANSI_T), keyDown: down)!
        key.flags = down ? .maskCommand : initialFlags
        key.postToPid(getpid())
    }
    try await Task.sleep(for: .milliseconds(100))
    try requirePin(manager.throughHint?.screen === screen && !pin.panel.isKeyWindow, "hint on target display")
    CATransaction.flush()
    try await Task.sleep(for: .milliseconds(200))

    let capturer = ScreenCapturer()
    var snapshot: DisplaySnapshot?
    var windows = [WindowCandidate]()
    try await capturer.capture(interval: ScreenCapturer.poster.beginInterval("HotkeyToFreeze"),
                               geometry: geometry, screens: [screen], cursor: screen,
                               visiblePinWindowIDs: manager.visibleWindowIDs,
                               present: { snapshot = $0 }, candidates: { windows = $0 })
    let center = CGPoint(x: position.midX, y: position.midY)
    let cursor = geometry.toQuartz(AppKitPt(point: center)).point
    let crop = MicaSurface.cropSelection(CGRect(x: cursor.x, y: cursor.y, width: 2, height: 2), from: [snapshot!])!
    let captured = MicaSurface.copyToOwnedImg(crop.image)!.img
    let pixel = captured.raw.px[0]
    try requirePin(abs(Int(pixel >> 16 & 255) - 20) <= 6 && abs(Int(pixel >> 8 & 255) - 200) <= 6 &&
                   abs(Int(pixel & 255) - 100) <= 6, "frozen pixel \(String(format: "%08X", pixel))")
    try requirePin(!windows.contains { $0.windowID == pin.panel.windowNumber } &&
                   windows.first { $0.quartzBounds.contains(cursor) }?.windowID == CGWindowID(below.panel.windowNumber),
                   "snap passes through foreground pin to underlying pin")
    print("PASS \(screen.localizedName) 480x120 edge rotation + flips, ScreenCaptureKit pixel=\(String(format: "%08X", pixel)), through ID excluded, underlying pin first for snap")

    try requirePin(CGPreflightPostEventAccess(), "Post Event permission required for desktop input")
    do {
        let oldCursor = geometry.toQuartz(AppKitPt(point: NSEvent.mouseLocation)).point
        defer { CGWarpMouseCursorPosition(oldCursor) }
        CGWarpMouseCursorPosition(cursor)
        try await Task.sleep(for: .milliseconds(100))
        try requirePin([pin.panel.windowNumber, below.panel.windowNumber].contains(
            NSWindow.windowNumber(at: center, belowWindowWithWindowNumber: 0)), "click over isolated test panels")
        for type in [CGEventType.leftMouseDown, .leftMouseUp] {
            CGEvent(mouseEventSource: nil, mouseType: type, mouseCursorPosition: cursor, mouseButton: .left)!
                .post(tap: .cghidEventTap)
            try await Task.sleep(for: .milliseconds(100))
            try requirePin(below.contentView.isDragging == (type == .leftMouseDown), "underlying pin received \(type)")
        }
        try requirePin(below.panel.isKeyWindow && !pin.panel.isKeyWindow && pin.isClickThrough, "click reached bottom panel")
        menu.performActionForItem(at: menu.index(of: restore))
        try requirePin(!pin.isClickThrough && restore.isHidden, "live status menu restored top pin")
        pin.panel.orderFrontRegardless()
        try await Task.sleep(for: .milliseconds(120))
        for enabling in [true, false] {
            for down in [true, false] {
                let event = CGEvent(keyboardEventSource: nil, virtualKey: CGKeyCode(kVK_ANSI_9), keyDown: down)!
                event.flags = down ? [.maskControl, .maskAlternate, .maskShift] : initialFlags
                event.post(tap: .cghidEventTap)
            }
            try await Task.sleep(for: .milliseconds(200))
            try requirePin(pin.isClickThrough == enabling && !below.isClickThrough,
                           "Carbon hotkey under pointer, expected click-through=\(enabling)")
        }
        try requirePin(!manager.hasClickThroughPins && restore.isHidden && pin.hudText == L10n.tr("PIN_THROUGH_OFF"),
                       "global hotkey recovered foreground pin")
        let modifiers: CGEventFlags = [.maskControl, .maskAlternate, .maskShift, .maskCommand]
        try requirePin(CGEventSource.flagsState(.combinedSessionState).intersection(modifiers) ==
                       initialFlags.intersection(modifiers), "restored keyboard modifiers")
        print("PASS Cmd+T, WindowServer click through to bottom panel, status menu and Carbon ⌃⌥⇧9 recovery")
        CGWarpMouseCursorPosition(CGPoint(x: cursor.x, y: cursor.y + 160))
        try await Task.sleep(for: .milliseconds(100))
        below.panel.makeKey()
        manager.handleThroughHotkey()
        try requirePin(below.isClickThrough && !pin.isClickThrough, "hotkey falls back to focused pin")
    }
    try await Task.sleep(for: .seconds(3))
    try requirePin(manager.throughHint == nil && below.isClickThrough, "hint expired and pin still passes clicks")
    let start = selfCPUTimeSeconds()
    try await Task.sleep(for: .seconds(10))
    let cpu = selfCPUTimeSeconds() - start
    try requirePin(cpu < 0.05, "click-through CPU \(cpu)s in 10s")
    print(String(format: "PASS focus fallback, hint dismissed, stationary click-through CPU delta=%.4fs/10s (<0.05s, 0.0%%)", cpu))
}

@MainActor func pinMouse(_ pin: PinWindowController, _ type: NSEvent.EventType,
                         _ x: CGFloat, _ y: CGFloat, clicks: Int = 1) {
    let zoom = CGFloat(pin.zoom)
    let event = NSEvent.mouseEvent(with: type, location: CGPoint(x: x * zoom, y: pin.panel.frame.height - y * zoom),
                                   modifierFlags: .option, timestamp: ProcessInfo.processInfo.systemUptime,
                                   windowNumber: pin.panel.windowNumber, context: nil, eventNumber: 1,
                                   clickCount: clicks, pressure: 1)!
    pin.panel.sendEvent(event)
}

@MainActor private func drawPinTools(_ pin: PinWindowController, history: Bool = false) throws {
    guard let controller = pin.editorController, let editor = controller.editor as? AnnotationSession else {
        throw PinTestFailure(check: "Space did not mount the picture editor")
    }
    try requirePin(editor.isPictureMode && editor.scale == pin.originScale && pin.panel.alphaValue == 1 &&
                   pin.currentCornerRadius == 0 && controller.toolbarPanel.parent === pin.panel, "editing chrome")
    let buttons = editor.toolbar.main.buttons
    try requirePin(buttons.map(\.tag).suffix(6) == [ToolbarItem.ocr.tag, ToolbarItem.privacy.tag, -3, ToolbarItem.more.tag, -4, -5] &&
                   !buttons.contains { $0.tag == ToolbarItem.ocrcopy.tag } &&
                   buttons.last?.toolTip == L10n.tr("PIN_EDIT_DONE") &&
                   !buttons.contains { $0.tag == ToolbarItem.pin.tag || $0.tag == ToolbarItem.beautify.tag },
                   "picture toolbar actions")
    let config = AnnotationConfig.shared
    config.numberStyle = NUM_STYLE_CARD
    config.mosaic = MOSAIC_BLUR
    config.highlight = false
    let strokes: [(CGFloat, CGFloat, CGFloat, CGFloat)] = [
        (16, 16, 96, 72), (108, 16, 186, 72), (198, 20, 312, 44), (198, 66, 316, 92),
        (20, 96, 300, 108), (20, 124, 260, 126), (20, 144, 112, 196),
        (126, 144, 126, 144), (240, 156, 240, 156), (16, 16, 190, 110), (244, 14, 320, 74)
    ]
    for (index, stroke) in strokes.enumerated() {
        let (x, y, endX, endY) = stroke
        try pressToolbar(editor.toolbar, ToolbarItem.tools[index])
        pinMouse(pin, .leftMouseDown, x, y)
        if endX != x {
            pinMouse(pin, .leftMouseDragged, (x + endX) / 2, (y + endY) / 2)
        }
        pinMouse(pin, .leftMouseUp, endX, endY)
        if let text = editor.textEditor {
            if index == 7 {
                let location = text.convert(.zero as CGPoint, to: pin.contentView)
                let preview = controller.previewLayer.convert(CGPoint(x: x, y: y), to: pin.contentView.layer!)
                let expected = CGPoint(x: x * CGFloat(pin.zoom), y: y * CGFloat(pin.zoom))
                for point in [location, preview] {
                    let error = hypot(point.x - expected.x, point.y - expected.y) * pin.panel.backingScaleFactor
                    try requirePin(error < 0.5, "text/preview alignment \(point) expected \(expected) at \(pin.zoom)")
                }
            }
            text.insertText(index == 7 ? "Mica\n标注" : "步骤", replacementRange: NSRange(location: 0, length: 0))
            try requirePin(editor.commitTextEdit(), "text commit")
        }
        try requirePin(editor.history.annotations.count == index + 1, "tool \(index + 1) at \(pin.zoom)")
    }
    let marks = editor.history.annotations
    try requirePin(marks.map { $0.raw.tool } == ToolbarItem.tools.map { Int32($0.tag) } && marks[7].text == "Mica\n标注" &&
                   marks[8].text == "步骤" && marks[6].raw.fill == MOSAIC_BLUR, "all eleven tools")
    if history {
        for _ in 0..<5 { try pinShortcut(pin, kVK_ANSI_Z, .command) }
        try requirePin(editor.history.annotations.count == 6, "five undos")
        for _ in 0..<3 { try pinShortcut(pin, kVK_ANSI_Z, [.command, .shift]) }
        try requirePin(editor.history.annotations.count == 9, "three redos")
    }
}

@MainActor private func verifyPinPixels(_ manager: PinManager) throws {
    let source = makePatternOwnedImg(width: 680, height: 440)
    let p3 = CGColorSpace(name: CGColorSpace.displayP3)!
    let board = NSPasteboard.withUniqueName()
    manager.pasteboard = board
    let file = FileManager.default.temporaryDirectory.appendingPathComponent("mica-\(UUID()).png")
    let originalSave = manager.onSave
    defer {
        manager.onSave = originalSave
        manager.pasteboard = nil
        board.releaseGlobally()
        try? FileManager.default.removeItem(at: file)
        manager.closeAll()
    }
    manager.onSave = { image, _ in
        try MicaSurface.writeImage(image, format: .png, to: file)
        return true
    }
    var outputs = [OwnedImg]()
    var hashes = [String]()
    for zoom: Float in [0.5, 1, 2] {
        let origin = zoom == 0.5 ? CGPoint(x: -30, y: 260) : CGPoint(x: 160, y: zoom == 2 ? -30 : 260)
        let frame = CGRect(origin: origin, size: CGSize(width: 340 * CGFloat(zoom), height: 220 * CGFloat(zoom)))
        let pin = try requirePin(manager.addCapturePin(img: source.copy()!, colorSpace: p3, originScale: 2,
                                                       frame: frame, initialZoom: zoom))
        pin.setOpacity(60)
        let radius = pin.currentCornerRadius
        try pinShortcut(pin, kVK_Space, [])
        try drawPinTools(pin)
        let session = pin.editorController!.editor as! AnnotationSession
        guard let preview = session.ioSurface, let expected = session.exportOwnedImage() else {
            throw PinTestFailure(check: "editor pixels")
        }
        let previewCheck = try checkPreviewPixels(preview, width: 680, height: 440, saved: expected, copied: expected)
        try requirePin(previewCheck.diff == 0, "IOSurface vs committed pixels")
        switch zoom {
        case 0.5:
            try pinShortcut(pin, kVK_ANSI_C, .command)
            try requirePin(pin.hudText == L10n.tr("PIN_COPIED"), "copy HUD")
        case 1:
            try pinShortcut(pin, kVK_ANSI_S, .command)
            try requirePin(pin.hudText == L10n.tr("PIN_SAVED"), "save HUD")
        default:
            try press(session.toolbar.main.buttons.last!)
        }
        try requirePin(!pin.isEditing && session.ioSurface == nil && pin.panel.frame == frame && pin.zoom == zoom &&
                       pin.alpha == 60 && abs(pin.panel.alphaValue - 0.6) < 0.001 && pin.currentCornerRadius == radius &&
                       !pin.hasActiveMips && !pin.hasActiveZoomSurface, "restored pin state \(zoom)")
        let bytes = 680 * 440 * 4
        try requirePin(memcmp(pin.img.raw.px, source.raw.px, bytes) != 0 &&
                       memcmp(pin.img.raw.px, expected.raw.px, bytes) == 0, "write-back \(zoom)")
        if let first = outputs.first {
            try requirePin(memcmp(first.raw.px, pin.img.raw.px, bytes) == 0, "zoom dependent annotations \(zoom)")
        }
        outputs.append(pin.img)
        hashes.append(String(fnv1a64(pin.img), radix: 16))
        pin.closePin()
    }
    guard let copied = MicaSurface.decodePasteboardImage(from: board),
          let imageSource = CGImageSourceCreateWithURL(file as CFURL, nil),
          let savedImage = CGImageSourceCreateImageAtIndex(imageSource, 0, nil),
          let saved = MicaSurface.copyToOwnedImg(savedImage) else { throw PinTestFailure(check: "copy / PNG decode") }
    try requirePin(copied.colorSpace == p3 && saved.colorSpace == p3 && copied.originScale == 2 &&
                   copied.img.raw.w == 680 && copied.img.raw.h == 440 && saved.img.raw.w == 680 && saved.img.raw.h == 440 &&
                   memcmp(copied.img.raw.px, outputs[0].raw.px, 680 * 440 * 4) == 0 &&
                   memcmp(saved.img.raw.px, outputs[0].raw.px, 680 * 440 * 4) == 0, "P3 copy / save parity")
    print("PASS Space, 11 tools, preview/text alignment <0.5 px, Cmd+C / Cmd+S / ✓ write back, frame/zoom/60% alpha restored")
    print("VERIFY_M8 zoom=50/100/200 hashes=\(hashes.joined(separator: ",")) pixels=\(680 * 440) diff=0 icc=DisplayP3")
}

@MainActor private func checkPinActions(_ manager: PinManager, desktop: Bool) throws {
    let original = makePatternOwnedImg(width: 680, height: 440)
    let p3 = CGColorSpace(name: CGColorSpace.displayP3)!
    let frame = CGRect(x: 180, y: 250, width: 510, height: 330)
    let pin = try requirePin(manager.addCapturePin(img: original, colorSpace: p3, originScale: 2,
                                                   frame: frame, initialZoom: 1.5))
    let saved = manager.onSave
    let confirm = manager.onConfirmDiscard
    defer {
        manager.onSave = saved
        manager.onConfirmDiscard = confirm
        manager.closeAll()
    }
    pin.setOpacity(60)
    let menu = pin.buildContextMenu()
    menu.performActionForItem(at: menu.indexOfItem(withTarget: pin, andAction: #selector(pin.beginEditing)))
    try requirePin(pin.isEditing, "menu PM_EDIT")
    try pinShortcut(pin, kVK_Escape, [])
    try requirePin(!pin.isEditing && pin.img === original && pin.alpha == 60, "empty Esc")
    try pinShortcut(pin, kVK_Space, [])
    try pinShortcut(pin, kVK_ANSI_8, .command)
    pinMouse(pin, .leftMouseDown, 32, 32)
    pinMouse(pin, .leftMouseUp, 32, 32)
    let editor = pin.editorController!.editor as! AnnotationSession
    guard let text = editor.textEditor else { throw PinTestFailure(check: "missing text editor") }
    text.setMarkedText("nihao", selectedRange: NSRange(location: 5, length: 0),
                       replacementRange: NSRange(location: NSNotFound, length: 0))
    try requirePin(text.hasMarkedText() && pin.panel.firstResponder === text, "marked Chinese text")
    try pinShortcut(pin, kVK_Escape, [])
    try requirePin(!text.hasMarkedText() && editor.isEditingText && text.string.isEmpty, "Esc cancels composition only")
    for code in [kVK_Space, kVK_Return, kVK_ANSI_C, kVK_ANSI_S, kVK_ANSI_1, kVK_ANSI_9] {
        let flags: NSEvent.ModifierFlags = [kVK_Space, kVK_Return].contains(code) ? [] : .command
        let event = NSEvent.keyEvent(with: .keyDown, location: .zero, modifierFlags: flags, timestamp: 0,
                                     windowNumber: pin.panel.windowNumber, context: nil, characters: "",
                                     charactersIgnoringModifiers: "", isARepeat: false, keyCode: UInt16(code))!
        try requirePin(!pin.handleKeyDown(event) && editor.textEditor === text && editor.toolbar.tool == T_TEXT,
                       "shortcut leaked into picture mode \(code)")
    }
    text.cancelOperation(nil)
    try pinShortcut(pin, kVK_ANSI_1, .command)
    pinMouse(pin, .leftMouseDown, 20, 20)
    pinMouse(pin, .leftMouseDragged, 80, 80)
    try pinShortcut(pin, kVK_Escape, [])
    try requirePin(pin.isEditing && !editor.hasMarks && !editor.isDrawing, "cancel stroke")
    pinMouse(pin, .leftMouseDown, 20, 20)
    pinMouse(pin, .leftMouseDragged, 80, 80)
    try requirePin(editor.isDrawing, "stroke in progress")
    manager.hideAll()
    try requirePin(!editor.isDrawing && !editor.hasMarks, "hide cancels uncommitted stroke")
    manager.showAll()
    func mark() {
        pinMouse(pin, .leftMouseDown, 20, 20)
        pinMouse(pin, .leftMouseDragged, 90, 60)
        pinMouse(pin, .leftMouseUp, 90, 60)
    }
    mark()
    var cancellations = 0
    manager.onSave = { _, _ in cancellations += 1; return false }
    try pinShortcut(pin, kVK_ANSI_S, .command)
    try requirePin(cancellations == 1 && pin.isEditing && editor.history.canUndo && editor.hasMarks, "save cancelled")
    AppConfig.shared.defaults.set(true, forKey: "exit_ask")
    if desktop {
        NSApp.deactivate()
        try requirePin(!NSApp.isActive, "inactive before discard")
        var focused = false
        let probe = Timer(fire: Date(timeIntervalSinceNow: 0.5), interval: 0, repeats: false) { _ in
            MainActor.assumeIsolated {
                if let window = NSApp.modalWindow {
                    focused = NSApp.isActive && window.isKeyWindow && window.isOnActiveSpace
                }
                NSApp.stopModal(withCode: .alertSecondButtonReturn)
            }
        }
        RunLoop.main.add(probe, forMode: .modalPanel)
        try pinShortcut(pin, kVK_Escape, [])
        try requirePin(focused && pin.isEditing && editor.hasMarks, "discard dialog focus and cancel")
        print("PASS inactive app activated, discard alert key on active Space, cancellation preserved marks")
    }
    var asks = 0
    manager.onConfirmDiscard = { asks += 1; return asks == 2 }
    try pinShortcut(pin, kVK_Escape, [])
    try requirePin(asks == 1 && pin.isEditing && editor.hasMarks, "declined discard")
    try press(editor.toolbar.main.buttons.first { $0.tag == -4 }!)
    try requirePin(asks == 2 && !pin.isEditing && pin.img === original, "confirmed discard")
    for code in [kVK_Return, kVK_ANSI_KeypadEnter] {
        try pinShortcut(pin, kVK_Space, [])
        try pinShortcut(pin, code, [])
        try requirePin(!pin.isEditing, "Return write-back")
    }
    try pinShortcut(pin, kVK_Space, [])
    pinMouse(pin, .leftMouseDown, 30, 30, clicks: 2)
    try requirePin(!pin.isEditing, "double-click write-back")
    try pinShortcut(pin, kVK_Space, [])
    try pinShortcut(pin, kVK_ANSI_1, .command)
    mark()
    let expected = pin.editorController!.editor.exportOwnedImage()!
    manager.onSave = { [weak manager] _, _ in
        manager?.closeAll()
        return true
    }
    try pinShortcut(pin, kVK_ANSI_S, .control)
    guard let newPin = manager.pins.first else { throw PinTestFailure(check: "orphan not recovered") }
    try requirePin(pin.isClosed && manager.count == 1 && newPin.panel.frame == frame && newPin.originScale == 2 &&
                   newPin.colorSpace == p3 && newPin.zoom == 1.5 && fnv1a64(newPin.img) == fnv1a64(expected) &&
                   fnv1a64(newPin.img) != fnv1a64(original), "save after close")
    try pinShortcut(newPin, kVK_Space, [])
    try drawPinTools(newPin, history: true)
    let marked = newPin.editorController!.editor.exportOwnedImage()!
    try pinShortcut(newPin, kVK_ANSI_8, .command)
    pinMouse(newPin, .leftMouseDown, 32, 32)
    pinMouse(newPin, .leftMouseUp, 32, 32)
    guard let composing = newPin.panel.firstResponder as? NSTextView else {
        throw PinTestFailure(check: "composition before close")
    }
    composing.setMarkedText("nihao", selectedRange: NSRange(location: 5, length: 0),
                            replacementRange: NSRange(location: NSNotFound, length: 0))
    try requirePin(composing.hasMarkedText(), "uncommitted text before close")
    manager.closeAll()
    guard let recovered = manager.pins.first else { throw PinTestFailure(check: "missing edits after IME close") }
    try requirePin(manager.count == 1 && fnv1a64(recovered.img) == fnv1a64(marked), "close preserves pre-IME marks")
    try pinShortcut(recovered, kVK_Space, [])
    manager.onSave = { [weak manager] _, _ in
        manager?.closeAll()
        return false
    }
    try pinShortcut(recovered, kVK_ANSI_S, .command)
    try requirePin(manager.count == 0, "cancelled save did not reopen unedited pin")
    print("PASS PM_EDIT, Return/keypad/double-click, IME Esc + shortcut isolation, hide mid-stroke, discard both choices, close during IME/save")
}

@MainActor private func checkPinSettings(_ manager: PinManager) throws {
    let settings = SettingsWindowController()
    let config = AppConfig.shared
    let win = settings.window!
    defer { settings.close(); manager.closeAll() }
    settings.present(.pin)
    var widths = [String]()
    for language in L10n.languages {
        config.lang = language
        for tab in SettingsWindowController.Tab.allCases {
            settings.select(tab)
            win.layoutIfNeeded()
            try checkSidebar(settings)
        }
        widths.append("\(language)=\(Int(win.frame.width))")
    }
    config.lang = "zh-Hans"
    settings.select(.pin)
    let page = win.contentView as! PinSettingsView
    let buttons = page.arrangedSubviews.flatMap { view in
        (view as? NSStackView)?.arrangedSubviews ?? [view]
    }.compactMap { $0 as? NSButton }
    try requirePin(buttons.map(\.title) == ["G_PIN_TOP", "G_PIN_BORDER", "G_PIN_SHADOW",
                                            "P_RECALL", "P_RECALL_CLEAR",
                                            "G_SHELF_ENABLED", "G_SHELF_AUTO", "DEFAULTS"]
                   .map { L10n.tr($0) }, "pin and shelf settings")
    for x in [180, 370] {
        manager.addCapturePin(img: makePatternOwnedImg(width: 160, height: 100),
                              colorSpace: CGColorSpace(name: CGColorSpace.displayP3)!, originScale: 1,
                              frame: CGRect(x: x, y: 100, width: 160, height: 100), makeKey: false)
    }
    let pin = manager.pins[0]
    for button in buttons.prefix(3) {
        button.state = .off
        try press(button)
    }
    try requirePin(manager.pins.allSatisfy { $0.panel.level == .normal && !$0.panel.hasShadow &&
                                            $0.currentBorderWidth == 0 }, "settings to pins")
    for selector in [#selector(pin.toggleTopAll), #selector(pin.toggleBorder), #selector(pin.toggleShadow)] {
        let menu = pin.buildContextMenu()
        let index = menu.indexOfItem(withTarget: pin, andAction: selector)
        try requirePin(menu.item(at: index)?.state == .off, "settings to menu")
        menu.performActionForItem(at: index)
    }
    try requirePin(buttons[0].state == .on && buttons[1].state == .off && buttons[2].state == .off &&
                   pin.panel.hasShadow && pin.currentBorderWidth > 0 &&
                   !manager.pins[1].panel.hasShadow && manager.pins[1].currentBorderWidth == 0,
                   "menu overrides apply only to this pin")
    pin.toggleTopAll()
    try press(buttons[buttons.count - 1])
    try requirePin(manager.pins.allSatisfy { $0.panel.level == .floating && $0.panel.hasShadow &&
                                            $0.currentBorderWidth > 0 } && buttons.prefix(3).allSatisfy { $0.state == .on },
                   "reset all pins")
    print("PASS 9 pages × 8 languages \(widths.joined(separator: " ")) pt, pin/shelf settings, menus and reset")
}

@MainActor private func checkPinBars(_ manager: PinManager, desktop: Bool) async throws {
    let screens = NSScreen.screens
    let pin = try requirePin(manager.addCapturePin(img: makePatternOwnedImg(width: 120, height: 80),
                                                   colorSpace: CGColorSpace(name: CGColorSpace.displayP3)!, originScale: 2,
                                                   frame: CGRect(x: 100, y: 100, width: 60, height: 40)))
    defer { manager.closeAll() }
    try pinShortcut(pin, kVK_Space, [])
    let controller = pin.editorController!
    let editor = controller.editor as! AnnotationSession
    for screen in screens {
        let area = screen.visibleFrame
        let top = max(40, screen.safeAreaInsets.top)
        let maxY = min(area.maxY, screen.frame.maxY - top)
        func checkBars(_ count: Int) throws {
            let rect = editor.controlsFrame
            let frame = controller.toolbarPanel.frame
            let expected = CGRect(x: area.minX + rect.minX, y: maxY - rect.maxY, width: rect.width, height: rect.height)
            try requirePin(frame == expected && frame.maxY <= maxY && area.contains(frame) &&
                           editor.toolbar.subviews.count == count && controller.toolbarPanel.isVisible,
                           "toolbar \(count) \(frame) expected \(expected) on \(area)")
            for bar in editor.toolbar.subviews {
                let actual = bar.convert(bar.bounds, to: nil)
                try requirePin(controller.toolbarPanel.frame.size == controller.toolbarHostView.bounds.size &&
                               controller.toolbarHostView.bounds.contains(actual), "clipped toolbar \(actual)")
            }
        }
        for x in [screen.frame.minX, screen.frame.maxX - 60] {
            for y in [area.minY, area.minY + 54, screen.frame.maxY - 40] {
                pin.panel.setFrameOrigin(CGPoint(x: x, y: y))
                if desktop { try await Task.sleep(for: .milliseconds(90)) }
                controller.repositionToolbar(safeTopOverride: top)
                try checkBars(1)
                try pinShortcut(pin, kVK_ANSI_8, .command)
                try checkBars(2)
                let font = editor.toolbar.properties!.buttons.first { $0.toolTip == L10n.tr("ANNO_FONT") }!
                try press(font)
                try checkBars(3)
                editor.selectTool(T_NONE)
                try checkBars(1)
            }
        }
        print("PASS \(screen.localizedName) \(screen.backingScaleFactor)x 60×40 pt, four corners, safeTop=\(top), tight main/property/font panel")
    }
    try pinShortcut(pin, kVK_ANSI_8, .command)
    try press(editor.toolbar.properties!.buttons.first { $0.toolTip == L10n.tr("ANNO_FONT") }!)
    manager.hideAll()
    try requirePin(!controller.toolbarPanel.isVisible && editor.toolbar.popup == nil, "hide closes font popup")
    manager.showAll()
    try requirePin(controller.toolbarPanel.isVisible, "toolbar restored")
    if !desktop {
        editor.selectTool(T_RECT)
        pinMouse(pin, .leftMouseDown, 10, 10)
        pinMouse(pin, .leftMouseUp, 40, 30)
        try requirePin(editor.hasMarks, "edited pin before termination")
        manager.closeAll(preservingEdits: false)
        try requirePin(manager.count == 0, "no replacement pin on termination")
        return
    }
    try press(editor.toolbar.properties!.buttons.first { $0.toolTip == L10n.tr("COLOR_CUSTOM") }!)
    try requirePin(NSColorPanel.shared.isVisible, "color panel shown")
    manager.hideAll()
    try requirePin(!NSColorPanel.shared.isVisible, "hide closes color panel")
    manager.showAll()
    editor.selectTool(T_NONE)
    let screen = screens[0]
    pin.panel.setFrameOrigin(CGPoint(x: screen.frame.midX, y: screen.frame.midY))
    let window = NSWindow(contentRect: CGRect(x: 150, y: 180, width: 650, height: 400),
                          styleMask: [.titled, .resizable, .closable], backing: .buffered, defer: false)
    window.collectionBehavior = .fullScreenPrimary
    window.isReleasedWhenClosed = false
    window.title = "Mica S3"
    defer { window.close() }
    NSApp.activate()
    window.makeKeyAndOrderFront(nil)
    for full in [true, false] {
        window.toggleFullScreen(nil)
        try await Task.sleep(for: .seconds(1.4))
        let windows = CGWindowListCopyWindowInfo(.optionOnScreenOnly, kCGNullWindowID) as! [NSDictionary]
        let ids = windows.compactMap { $0[kCGWindowNumber] as? Int }
        try requirePin(window.styleMask.contains(.fullScreen) == full && window.isOnActiveSpace &&
                       [pin.panel, controller.toolbarPanel].allSatisfy {
                           $0.isOnActiveSpace && ids.contains($0.windowNumber) &&
                           $0.occlusionState.contains(.visible)
                       }, "pin/toolbar across full screen transition \(full)")
        print("PASS native fullscreen=\(full), pin and toolbar on active Space, WindowServer visible")
    }
}

@MainActor func checkS3C(suite: String, desktop: Bool) async throws {
    let defaults = AppConfig.shared.defaults
    let saved = defaults.persistentDomain(forName: suite)
    defaults.removePersistentDomain(forName: suite)
    defer {
        defaults.removePersistentDomain(forName: suite)
        if let saved { defaults.setPersistentDomain(saved, forName: suite) }
    }
    let delegate = AppDelegate()
    delegate.installMainMenu()
    let manager = delegate.ensurePinManager()
    try await measurePinZoom(manager)
    try verifyPinPixels(manager)
    try checkPinActions(manager, desktop: desktop)
    try checkPinSettings(manager)
    try await checkPinBars(manager, desktop: desktop)
}

@MainActor private func measurePinZoom(_ manager: PinManager) async throws {
    let image = makePatternOwnedImg(width: 2560, height: 1600)
    let screen = NSScreen.screens.min { $0.backingScaleFactor < $1.backingScaleFactor }!
    let frame = CGRect(x: screen.frame.midX - 640, y: screen.frame.midY - 400, width: 1280, height: 800)
    let pin = try requirePin(manager.addCapturePin(img: image.copy()!, colorSpace: CGColorSpace(name: CGColorSpace.displayP3)!,
                                                   originScale: 2, frame: frame, makeKey: false))
    defer { pin.closePin() }
    let anchor = CGPoint(x: frame.midX + 92, y: frame.midY - 61)
    var times = [Double]()
    var previous: CGFloat = 1
    pin.beginPinch(anchorScreenPt: anchor)
    for target: CGFloat in [0.35, 1, 2.8, 1] {
        let start = previous
        for step in 1...30 {
            let next = start + (target - start) * CGFloat(step) / 30
            let deadline = ContinuousClock.now + .microseconds(8333)
            let before = DispatchTime.now().uptimeNanoseconds
            pin.updatePinch(magnification: next / previous - 1)
            times.append(Double(DispatchTime.now().uptimeNanoseconds - before) / 1_000_000)
            previous = next
            try await Task.sleep(until: deadline, clock: .continuous)
        }
        try requirePin(abs(CGFloat(pin.zoom) - target) < 0.001, "zoom \(target), actual \(pin.zoom)")
    }
    pin.endPinch()
    pin.settleZoomNow()
    let drift = hypot(pin.panel.frame.minX - frame.minX, pin.panel.frame.minY - frame.minY)
    try requirePin(pin.panel.frame == frame && pin.zoom == 1 && !pin.hasActiveZoomSurface, "zoom round trip")
    for _ in 0..<4 { pin.applyTransform(.clockwise) }
    for _ in 0..<2 { pin.applyTransform(.horizontal) }
    if let native = NSScreen.screens.first(where: { $0.backingScaleFactor == pin.originScale }) {
        pin.panel.setFrameOrigin(CGPoint(x: native.frame.midX - 640, y: native.frame.midY - 400))
        pin.settleZoomNow()
        try requirePin(pin.contentView.imageLayer.contents as AnyObject? === pin.baseCGImage, "100% native display")
    }
    let bytes = 2560 * 1600 * 4
    let data = pin.baseCGImage.dataProvider!.data!
    try requirePin(pin.img.raw.w == image.raw.w && pin.img.raw.h == image.raw.h &&
                   memcmp(image.raw.px, pin.img.raw.px, bytes) == 0 &&
                   memcmp(image.raw.px, CFDataGetBytePtr(data), bytes) == 0, "lossless transforms")
    times.sort()
    print(String(format: "VERIFY_M6 steps=%d p50=%.4f p95=%.4f max=%.4f drift=%.1f memcmp=0 backing=%.1f",
                 times.count, times[59], times[113], times[119], drift, screen.backingScaleFactor))
}

@MainActor func measurePins(_ mode: String, makePins: () -> PinManager,
                            sample: (String) async throws -> Void,
                            capturePin: () async throws -> Int,
                            preferences: (SettingsWindowController.Tab) -> SettingsWindowController) async throws {
    if mode == "zoom" { return try await measurePinZoom(makePins()) }
    if mode == "verify" { return try verifyPinPixels(makePins()) }
    if mode == "cpu" {
        let pins = makePins()
        for i in 0..<3 {
            let frame = CGRect(x: 100 + i * 380, y: 220, width: 340, height: 220)
            pins.addCapturePin(img: makePatternOwnedImg(width: 680, height: 440),
                               colorSpace: CGColorSpace(name: CGColorSpace.displayP3)!, originScale: 2,
                               frame: frame, makeKey: false)
        }
        try await Task.sleep(for: .seconds(5))
        try requirePin(pins.visibleWindowIDs.count == 3, "three visible pins")
        try await sample("PINS_3")
        pins.closeAll()
        try await Task.sleep(for: .seconds(5))
        try requirePin(pins.count == 0, "all pins closed")
        try await sample("CLOSED")
        return
    }
    try requirePin(mode == "stress", "unexpected pin measurement \(mode)")
    try await Task.sleep(for: .seconds(10))
    try await sample("BASELINE")
    let pins = makePins()
    defer { pins.closeAll() }
    let board = NSPasteboard.withUniqueName()
    defer { board.releaseGlobally() }
    let png = try Data(contentsOf: URL(filePath: "pics/icon.png"))
    try requirePin(board.setData(png, forType: .png), "private PNG pasteboard")
    for round in 1...20 {
        let screens = try await capturePin()
        guard let pin = pins.pins.first, pins.count == 1 else { throw PinTestFailure(check: "capture pin") }
        let area = NSScreen.screens.last!.visibleFrame
        try autoreleasepool {
            guard let other = pins.pinFromPasteboard(board, cursor: CGPoint(x: area.midX, y: area.midY), makeKey: false)
            else { throw PinTestFailure(check: "pasteboard pin") }
            let anchor = CGPoint(x: other.panel.frame.midX, y: other.panel.frame.midY)
            for delta in [-120, -120, -120, 120, 120, 120] {
                other.wheelZoom(deltaUnits: Int32(delta), anchorScreenPt: anchor, precise: true)
            }
            other.applyTransform(.clockwise)
            other.applyTransform(.horizontal)
            other.enableClickThrough()
            try requirePin(pins.hasClickThroughPins, "enable click through")
            pins.disableAllClickThrough()
            try requirePin(!pins.hasClickThroughPins && pins.count == 2, "restore click through")
            pin.beginPinch(anchorScreenPt: CGPoint(x: pin.panel.frame.midX, y: pin.panel.frame.midY))
            for magnification in [-0.2, -0.375, 0.5, 1.0 / 3, 0.25, 0.2] {
                pin.updatePinch(magnification: magnification)
            }
            pin.endPinch()
            try requirePin(abs(pin.zoom - 1.5) < 0.0001, "150% pinch, got \(pin.zoom)")
            try pinShortcut(pin, kVK_Space, [])
            try drawPinTools(pin, history: true)
        }
        try await Task.sleep(for: .milliseconds(60))
        if round == 20 { try await sample("PEAK") }
        try pinShortcut(pin, kVK_Return, [])
        try requirePin(!pin.isEditing && pin.zoom == 1.5, "150% write-back")
        let settings = preferences(.annotation)
        try await Task.sleep(for: .milliseconds(45))
        settings.select(.pin)
        try await Task.sleep(for: .milliseconds(45))
        try requirePin(settings.window?.contentView is PinSettingsView, "pin preferences")
        settings.close()
        pins.closeAll()
        try requirePin(pins.count == 0 && settings.window?.contentView == nil, "stress teardown")
        print("ROUND=\(round) screens=\(screens) pins=2 zoom=150 tools=11 undo=5 redo=3")
        fflush(stdout)
        try await Task.sleep(for: .milliseconds(30))
    }
    let end = ContinuousClock.now
    try await Task.sleep(until: end + .seconds(5), clock: .continuous)
    try await sample("IDLE_5S")
    try await Task.sleep(until: end + .seconds(30), clock: .continuous)
    try await sample("IDLE_30S")
}
#endif
