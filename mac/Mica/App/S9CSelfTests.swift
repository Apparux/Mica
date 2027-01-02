#if MICA_SELF_TEST
import AppKit
import AVFoundation
import Carbon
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
    try requireAnnotation(!NSScreen.shouldCaptureHDR(current: 1, potential: 16, preference: false) &&
                          NSScreen.shouldCaptureHDR(current: 4, potential: 1, preference: false) &&
                          NSScreen.shouldCaptureHDR(current: 1, potential: 16, preference: true),
                          "active HDR auto-capture and opt-in potential headroom")
    let image = try s9cFixture()
    let white = image.cropping(to: CGRect(x: 0, y: 0, width: 64, height: 65))!
    let peak = MicaSurface.calculateHeadroom(image)
    let local = MicaSurface.calculateHeadroom(white)
    let standard = try MicaSurface.exportImage(image, hdr: false)
    let high = try MicaSurface.exportImage(image, hdr: true)
    try requireAnnotation(standard.bitsPerComponent == 8 && MicaSurface.hasHighlights(high),
                          "default SDR export and HDR override")
    let mapped = MicaSurface.copyToOwnedImg(image)!
    let sdr = MicaSurface.copyToOwnedImg(white)!
    let gray = mapped.img.raw.px[0] & 255
    let bright = mapped.img.raw.px[90] & 255
    let neutral = sdr.img.raw.px[0] & 255
    let untagged = MicaSurface.linearCanvas(64, 65)!
    untagged.draw(white, in: CGRect(x: 0, y: 0, width: 64, height: 65))
    let preview = MicaSurface.copyToOwnedImg(untagged.makeImage()!)!
    try requireAnnotation(preview.img.raw.px[0] == 0xffffffff, "untagged linear reference white")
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
    let yellow = OwnedAnno()
    yellow.raw.tool = T_MARKER
    yellow.raw.fill = MARKER_LINE
    yellow.raw.size = 14
    yellow.raw.color = 0xffcc00
    try requireAnnotation(yellow.setPoints([POINT(x: 96, y: 14), POINT(x: 120, y: 14)]), "yellow HDR marker")
    let blue = OwnedAnno()
    blue.raw.tool = T_MARKER
    blue.raw.fill = MARKER_LINE
    blue.raw.size = 14
    blue.raw.color = 0x0000ff
    try requireAnnotation(blue.setPoints([POINT(x: 96, y: 32), POINT(x: 120, y: 32)]), "blue HDR marker")
    let highlight = OwnedAnno()
    highlight.raw.tool = T_HIGHLIGHT
    highlight.raw.size = 4
    highlight.raw.radius = 4
    highlight.raw.color = 0xffcc00
    try requireAnnotation(highlight.setPoints([POINT(x: 96, y: 40), POINT(x: 120, y: 58)]), "HDR highlight")
    let colorEditor = AnnotationSession(baseImg: mapped.img, colorSpace: mapped.colorSpace, scale: 1,
                                        annotations: [yellow, blue, highlight], isPictureMode: true)!
    defer { colorEditor.teardown() }
    let colored = colorEditor.compositeHDR(crop: image)!
    let coloredSDR = MicaSurface.copyToOwnedImg(colored)!.img
    func rgb(_ x: Int, _ y: Int) -> (red: UInt32, green: UInt32, blue: UInt32) {
        let pixel = coloredSDR.raw.px[y * Int(coloredSDR.raw.w) + x]
        return ((pixel >> 16) & 255, (pixel >> 8) & 255, pixel & 255)
    }
    let yellowPixel = rgb(108, 14)
    let bluePixel = rgb(108, 32)
    let highlightPixel = rgb(108, 49)
    try requireAnnotation(yellowPixel.red > 180 && yellowPixel.green > 100 && yellowPixel.blue < 100 &&
                          bluePixel.blue > bluePixel.red + 60 && bluePixel.blue > bluePixel.green + 60 &&
                          highlightPixel.red > 180 && highlightPixel.green > 100 && highlightPixel.blue < 180 &&
                          MicaSurface.calculateHeadroom(colored) > 2.5,
                          "HDR yellow and blue multiply markers and highlight keep color and peak")
    print("S9C1 multiply yellow=\(yellowPixel.red),\(yellowPixel.green),\(yellowPixel.blue) blue=\(bluePixel.red),\(bluePixel.green),\(bluePixel.blue) highlight=\(highlightPixel.red),\(highlightPixel.green),\(highlightPixel.blue) peak=\(MicaSurface.calculateHeadroom(colored))")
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
    let preWritePeak = MicaSurface.calculateHeadroom(editor.editor.compositeHDR(crop: pin.hdrCGImage!)!)
    editor.commitAndWriteBack()
    print("S9C2 mosaic composedPeak=\(preWritePeak) writtenPeak=\(pin.hdrCGImage.map(MicaSurface.calculateHeadroom) ?? 0)")
    try requireAnnotation(pin.hdrCGImage.map(MicaSurface.hasHighlights) == true, "editor highlights")
    let other = manager.addImage(sdr)!
    let merged = manager.mergePins(layout: PIN_MERGE_GRID, makeKey: false)!
    try requireAnnotation(other.hdrCGImage == nil && merged.hdrCGImage.map(MicaSurface.hasHighlights) == true,
                          "linear merge")
    let original = MicaSurface.copyToOwnedImg(sdr)!
    NSApp.activate(ignoringOtherApps: true)
    let recallPin = manager.addCapturePin(img: original.img, colorSpace: original.colorSpace, originScale: 1,
                                          frame: CGRect(x: 220, y: 180, width: 128, height: 65), makeKey: true)!
    await store.drain()
    try requireAnnotation(recallPin.hdrCGImage == nil && recallPin.recallID != nil, "SDR recall original")
    let pageHDR = NSEvent.keyEvent(with: .keyDown, location: .zero, modifierFlags: .option, timestamp: 0,
                                   windowNumber: recallPin.panel.windowNumber, context: nil, characters: "↑",
                                   charactersIgnoringModifiers: "↑", isARepeat: false,
                                   keyCode: UInt16(kVK_UpArrow))!
    try requireAnnotation(recallPin.handleRecallShortcut(pageHDR), "page from SDR to HDR recall")
    await store.drain()
    try requireAnnotation(recallPin.hdrCGImage.map(MicaSurface.hasHighlights) == true &&
                          recallPin.contentView.imageLayer.toneMapMode == .never, "HDR recall enables EDR")
    recallPin.toggleThumbnail()
    try requireAnnotation(recallPin.isCollapsed, "collapse HDR recall thumbnail")
    recallPin.escape()
    let restoreLayer = recallPin.contentView.imageLayer
    try requireAnnotation(!recallPin.isCollapsed && recallPin.hdrCGImage == nil &&
                          restoreLayer.toneMapMode == .automatic && restoreLayer.contentsGravity == .resize,
                          "escape restores expanded SDR content and EDR state")
    if #available(macOS 26, *) {
        try requireAnnotation(restoreLayer.preferredDynamicRange == .standard, "escape resets pin dynamic range")
    }
    print("S9C2 recall SDR→HDR→thumbnail→Escape collapsed=0 HDR=0 toneMap=automatic dynamicRange=standard")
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

@MainActor private func checkHDRMovie(_ url: URL) async throws {
    let asset = AVURLAsset(url: url)
    let track = try await asset.loadTracks(withMediaType: .video).first!
    let desc = try await track.load(.formatDescriptions).first!
    let tags = CMFormatDescriptionGetExtensions(desc) as! [String: Any]
    let primaries = tags[kCMFormatDescriptionExtension_ColorPrimaries as String] as? String
    let transfer = tags[kCMFormatDescriptionExtension_TransferFunction as String] as? String
    let matrix = tags[kCMFormatDescriptionExtension_YCbCrMatrix as String] as? String
    let atoms = tags[kCMFormatDescriptionExtension_SampleDescriptionExtensionAtoms as String] as? [String: Data]
    let hevc = atoms?["hvcC"]
    let depth = hevc.flatMap { $0.count > 18 ? 8 + Int($0[17] & 7) : nil }
    print("S9C3 HEVC depth=\(depth ?? 0) primaries=\(primaries ?? "-") transfer=\(transfer ?? "-") matrix=\(matrix ?? "-")")
    try requireAnnotation(CMFormatDescriptionGetMediaSubType(desc) == kCMVideoCodecType_HEVC && depth == 10 &&
                          primaries == AVVideoColorPrimaries_ITU_R_2020 &&
                          transfer == AVVideoTransferFunction_SMPTE_ST_2084_PQ &&
                          matrix == AVVideoYCbCrMatrix_ITU_R_2020, "HEVC Main10 BT.2020 PQ")
    _ = try await AVAssetImageGenerator(asset: asset).image(at: .zero)
}

@MainActor private func checkRecordingHDR(desktop: Bool) async throws {
    let directory = FileManager.default.temporaryDirectory.appendingPathComponent(UUID().uuidString + ".noindex")
    try FileManager.default.createDirectory(at: directory, withIntermediateDirectories: false)
    let board = NSPasteboard.withUniqueName()
    let original = RecordConfig.current
    defer {
        RecordToastPanel.current?.close()
        RecordConfig.current = original
        board.releaseGlobally()
        try? FileManager.default.removeItem(at: directory)
    }
    let url = directory.appendingPathComponent("synthetic.mp4")
    let writer = try RecordMp4Writer(url: url, width: 192, height: 108, fps: 30, audio: false, isHDR: true)
    var buffer: CVPixelBuffer?
    let attributes = [kCVPixelBufferIOSurfacePropertiesKey: [:] as NSDictionary] as CFDictionary
    guard CVPixelBufferCreate(nil, 192, 108, kCVPixelFormatType_420YpCbCr10BiPlanarVideoRange,
                              attributes, &buffer) == kCVReturnSuccess, let buffer,
          CVPixelBufferLockBaseAddress(buffer, []) == kCVReturnSuccess else { throw AnnotationFailure(check: "x420") }
    for plane in 0..<2 {
        let count = CVPixelBufferGetBytesPerRowOfPlane(buffer, plane) * CVPixelBufferGetHeightOfPlane(buffer, plane) / 2
        let values = CVPixelBufferGetBaseAddressOfPlane(buffer, plane)!.assumingMemoryBound(to: UInt16.self)
        values.update(repeating: plane == 0 ? 768 << 6 : 512 << 6, count: count)
    }
    CVPixelBufferUnlockBaseAddress(buffer, [])
    for (key, value) in [(kCVImageBufferColorPrimariesKey, kCVImageBufferColorPrimaries_ITU_R_2020),
                         (kCVImageBufferTransferFunctionKey, kCVImageBufferTransferFunction_SMPTE_ST_2084_PQ),
                         (kCVImageBufferYCbCrMatrixKey, kCVImageBufferYCbCrMatrix_ITU_R_2020)] {
        CVBufferSetAttachment(buffer, key, value, .shouldPropagate)
    }
    try requireAnnotation(try writer.append(buffer, at: .zero), "first 10-bit sample")
    let saved = try await writer.finish(at: CMTime(value: 1, timescale: 2))
    try requireAnnotation(saved != nil, "HDR movie saved")
    try await checkHDRMovie(url)
    let request = try recordingRequest(.mp4)
    let sdr = try recordFrame()
    RecordConfig.current = RecordConfig(directory: directory.path, countdown: 0, clickFX: true, hdr: true)
    for badFrame in [false, true] {
        var attempts = [Bool]()
        var messages = [String]()
        let callbacks = RecordSessionCallbacks(pasteboard: board, onState: { _ in }, onEnd: { _ in },
                                               showMessage: { messages.append($0) })
        let session = RecordSessionController(request: request, callbacks: callbacks) { candidate in
            attempts.append(candidate.isHDR)
            if candidate.isHDR && !badFrame { throw CocoaError(.featureUnsupported) }
            candidate.video.sync { candidate.receive(sdr, at: RecordCaptureEngine.now) }
        }
        session.start()
        session.perform(.start)
        try await waitRecord("SDR fallback") { session.engine?.hasFrame == true || session.ended }
        let badge = session.bar.controls[.hdr]
        try requireAnnotation(attempts == (request.supportsHDR ? [true, false] : [false]) &&
                              (!request.supportsHDR || badge?.title == "SDR") &&
                              !session.config.hdr && session.config.clickFX && RecordConfig.current.hdr,
                              "fallback, badge, click preference")
        session.perform(.discard)
        try await waitRecord("discard SDR") { session.ended }
        let files = try FileManager.default.contentsOfDirectory(atPath: directory.path)
        try requireAnnotation(files == ["synthetic.mp4"] && messages.isEmpty, "no partial movie or alert")
        print("S9C3 fallback HDR attempts=\(attempts) invalidFrame=\(badFrame) SDR clickFX=1 rec_hdr=1")
    }
    let protected = directory.appendingPathComponent("existing.mp4")
    let originalBytes = Data("keep existing output".utf8)
    try originalBytes.write(to: protected)
    let failedWriter = try RecordMp4Writer(url: protected, width: 192, height: 108, fps: 30,
                                           audio: false, isHDR: true)
    do {
        _ = try failedWriter.append(sdr, at: RecordCaptureEngine.now)
        throw AnnotationFailure(check: "invalid HDR frame accepted")
    } catch is CocoaError {
        failedWriter.cancel()
    }
    let remains = try Data(contentsOf: protected)
    let leftovers = try FileManager.default.contentsOfDirectory(atPath: directory.path).sorted()
    try requireAnnotation(remains == originalBytes && leftovers == ["existing.mp4", "synthetic.mp4"],
                          "failed recording preserves target and cleans staging")
    print("S9C3 output target preserved=1 staging=noindex-clean")
    if desktop && request.supportsHDR {
        let live = try await RecordCaptureEngine.launch(request: request, config: RecordConfig.current,
                                                        url: directory.appendingPathComponent("live.mp4")) {
            try await $0.start()
        }
        let result = try await live.finish(save: true, at: RecordCaptureEngine.now)
        try requireAnnotation(result != nil, "live recording")
        if live.isHDR { try await checkHDRMovie(live.url) }
        print("S9C3 SCStream live HDR=\(live.isHDR)")
    }
}


@MainActor private func checkMCP(stress: Bool, desktop: Bool) async throws {
    typealias Object = [String: Any]
    let directory = FileManager.default.temporaryDirectory.appendingPathComponent(UUID().uuidString + ".noindex")
    try FileManager.default.createDirectory(at: directory, withIntermediateDirectories: false)
    defer { try? FileManager.default.removeItem(at: directory) }
    let suite = stress ? AppConfig.defaultsSuite! : AppConfig.defaultsSuite! + ".mcp"
    try FileManager.default.createSymbolicLink(at: directory.appendingPathComponent("mica"),
                                              withDestinationURL: AppBundle.executableURL)
    func run(_ args: [String], _ messages: [Object] = []) throws -> [Object] {
        try autoreleasepool {
            let process = Process()
            let input = Pipe(), output = Pipe()
            process.executableURL = URL(fileURLWithPath: "/usr/bin/env")
            process.currentDirectoryURL = URL(fileURLWithPath: "/tmp", isDirectory: true)
            process.arguments = ["mica", "--defaults-suite", suite] + args
            process.environment = ProcessInfo.processInfo.environment.merging(["PATH": directory.path + ":/usr/bin:/bin"]) { _, new in new }
            process.standardInput = input
            process.standardOutput = output
            try process.run()
            for packet in messages {
                var data = try JSONSerialization.data(withJSONObject: packet)
                data.append(10)
                try input.fileHandleForWriting.write(contentsOf: data)
            }
            try input.fileHandleForWriting.close()
            let result = output.fileHandleForReading.readDataToEndOfFile()
            process.waitUntilExit()
            try requireAnnotation(process.terminationStatus == 0, "MCP process \(args)")
            return try result.split(separator: 10).map { try JSONSerialization.jsonObject(with: Data($0)) as! Object }
        }
    }
    func packet(_ id: Int, _ method: String, _ params: Object = [:]) -> Object {
        ["jsonrpc":"2.0", "id":id, "method":method, "params":params]
    }
    func call(_ id: Int, _ name: String, _ args: Object = [:]) -> Object {
        packet(id, "tools/call", ["name":"mica_" + name, "arguments":args])
    }
    let version = stress ? "2024-11-05" : "2025-11-25"
    let hello = packet(1, "initialize", ["protocolVersion":version, "clientInfo":["name":"Mica QA", "version":"1"]])
    let initialized: Object = ["jsonrpc":"2.0", "method":"notifications/initialized"]
    let request = [hello, initialized, packet(2, "ping"), call(3, "monitors")]
    let replies = try run(["mcp"], request)
    let results = replies.compactMap { $0["result"] as? Object }
    try requireAnnotation(replies.compactMap { $0["id"] as? Int } == [1,2,3] && results.count == 3 &&
                          results[0]["protocolVersion"] as? String == version && results[1].isEmpty &&
                          results[2]["isError"] as? Bool == false, "PATH symlink stdio JSON-RPC round trip")
    if stress { return }
    let defaults = UserDefaults(suiteName: suite)!
    defer {
        defaults.removePersistentDomain(forName: suite)
        defaults.synchronize()
        try? FileManager.default.removeItem(at: FileManager.default.homeDirectoryForCurrentUser
            .appendingPathComponent("Library/Preferences/\(suite).plist"))
    }
    let config = try run(["mcp","config"]).first?["mcpServers"] as? [String: Object]
    let tools = try run(["mcp","tools"]).first?["tools"] as? [Object]
    try requireAnnotation(config?["mica"]?["command"] as? String == AppBundle.executableURL.path &&
                          tools?.count == 11, "MCP configuration and tools")
    defaults.set(false, forKey: "cli_capture")
    defaults.synchronize()
    let capture = call(8, "capture", ["rect":"0,0,64,64", "inline":true])
    let packets = [hello, initialized, packet(4,"tools/list"), call(5,"status"),
                   call(6,"translate",["text":"text"]), call(7,"translate",["text":"text","allow_network":1]), capture]
    let reply = try run(["mcp"], packets).compactMap { $0["result"] as? Object }
    let listed = reply[1]["tools"] as? [Object]
    try requireAnnotation(reply.count == 6 && listed?.count == 11 && reply[2]["isError"] as? Bool == false &&
                          reply.suffix(3).allSatisfy { $0["isError"] as? Bool == true }, "MCP CLI and network gates")
    defaults.set(false, forKey: "mcp_enabled")
    defaults.synchronize()
    let disabled = try run(["mcp"], [hello, initialized, call(9,"status")]).last?["error"] as? Object
    try requireAnnotation(disabled?["code"] as? Int == -32001, "MCP disabled")
    print("S9C3 MCP PATH initialize initialized ping tools/list=11 tools/call=OK capture=denied network=denied disabled=OK")
    if desktop {
        defaults.set(true, forKey: "mcp_enabled")
        defaults.set(true, forKey: "cli_capture")
        defaults.set(false, forKey: "auto_update")
        defaults.set(true, forKey: "mac_onboarding_shown")
        defaults.synchronize()
        let daemon = Process()
        daemon.executableURL = AppBundle.executableURL
        daemon.arguments = ["--defaults-suite", suite, "-mica-once"]
        try daemon.run()
        defer {
            if daemon.isRunning { daemon.terminate() }
            daemon.waitUntilExit()
        }
        let socket = CliIpcTransport.socketPath(suite: suite)
        try await waitRecord("isolated MCP daemon") { FileManager.default.fileExists(atPath: socket) }
        let inline = try run(["mcp"], [hello, initialized, capture]).last?["result"] as? Object
        let item = (inline?["content"] as? [Object])?.first
        guard let encoded = item?["data"] as? String, let png = Data(base64Encoded: encoded) else {
            throw AnnotationFailure(check: "MCP inline \(String(describing: item?["text"]))")
        }
        try requireAnnotation(encoded.utf8.count <= 32 * 1024 * 1024 &&
                              png.starts(with: [137,80,78,71,13,10,26,10]), "inline PNG")
        daemon.waitUntilExit()
        print("S9C3 MCP inline PNG Base64=\(encoded.utf8.count)")
    }
}

@MainActor func checkS9C3(desktop: Bool) async throws {
    try await checkRecordingHDR(desktop: desktop)
    try await checkMCP(stress: false, desktop: desktop)
    let longName = String(repeating: "A", count: 41)
    try requireAnnotation(CliConfig.sanitizeMcpClient("  Agent\u{0000}\n ") == "Agent" &&
                          CliConfig.sanitizeMcpClient("") == "MCP" &&
                          CliConfig.sanitizeMcpClient(longName) == String(repeating: "A", count: 40),
                          "MCP client control, empty and length sanitization")
    let host = AppDelegate()
    defer { OcrToastPanel.dismiss() }
    for (raw, expected) in [("  Agent\u{0000}\n ", "Agent"), ("", "MCP"),
                            (longName, String(repeating: "A", count: 40))] {
        var command = try CliCommand(["status"])
        command.mcpClient = raw
        let reply = try await host.dispatchCli(command)
        let toast = NSApp.windows.first { $0 is OcrToastPanel && $0.isVisible }
        let label = (toast?.contentView as? NSVisualEffectView)?.subviews.first as? NSTextField
        try requireAnnotation(reply.code == .success && label?.stringValue == "MCP · " + expected,
                              "MCP daemon sanitizes client before toast")
    }
    print("S9C3 MCP client control=1 empty=1 max_chars=40 dispatch=3")
}

@MainActor func measureS9Round(host: AppDelegate) async throws {
    try await measureS8Round()
    guard #available(macOS 15, *) else { throw CocoaError(.featureUnsupported) }
    let store = PinRecallStore.shared
    store.clear()
    await store.drain()
    OcrConfig.shared.qrDetect = false
    OcrConfig.shared.pinLiveText = false
    try autoreleasepool {
        let manager = host.ensurePinManager()
        defer { manager.closeAll(preservingEdits: false) }
        let hdr = try s9cFixture()
        guard let sdr = MicaSurface.sdrImage(hdr), manager.addImage(hdr) != nil, manager.addImage(sdr) != nil,
              let merged = manager.mergePins(layout: PIN_MERGE_GRID, makeKey: false), let high = merged.hdrCGImage
        else { throw AnnotationFailure(check: "stress HDR merge") }
        let png = try MicaSurface.encodeHDRPNG(high)
        let standardURL = FileManager.default.temporaryDirectory.appendingPathComponent(UUID().uuidString + ".noindex")
        try MicaSurface.writeImage(sdr, format: .png, to: standardURL)
        defer { try? FileManager.default.removeItem(at: standardURL) }
        let standard = try Data(contentsOf: standardURL)
        try requireAnnotation(png[24] == 16 && standard[24] == 8, "HDR and SDR export")
    }
    try await checkMCP(stress: true, desktop: false)
    await store.drain()
    let descriptors = await store.descriptors()
    store.clear()
    await store.drain()
    try requireAnnotation(!descriptors.isEmpty && descriptors.allSatisfy { fcntl($0, F_GETFD) == -1 } &&
                          store.openTemporaryFiles == 0 && store.diskByteUsage == 0 && store.memoryByteUsage == 0,
                          "recall cleanup")
    MemoryReclaim.flushDeferred()
    print("S9_ROUND SDR=8 HDR=16 merge=1 fd=0 MCP=1")
}
#endif
