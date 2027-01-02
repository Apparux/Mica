import AppKit
import MicaCore

extension CliCommand {
    func coordinates(_ key: String, count: Int = 2) throws -> [Int] {
        let parts = self[key]!.split(separator: ",", omittingEmptySubsequences: false)
        let values = parts.compactMap { Int($0) }
        guard parts.count == count, values.count == count, values.allSatisfy({ (-32768...32767).contains($0) }) else { throw CliReply.usage }
        return values
    }

    func scaled(_ image: CGImage, maximumHeight: Int? = nil) throws -> CGImage {
        let width = try number("max-width", 16...16384, default: image.width)
        let height = maximumHeight ?? image.height
        let scale = min(1, min(CGFloat(width) / CGFloat(image.width), CGFloat(height) / CGFloat(image.height)))
        guard scale < 1 else { return image }
        let scaledWidth = max(1, Int(CGFloat(image.width) * scale))
        let scaledHeight = max(1, Int(CGFloat(image.height) * scale))
        guard let context = MicaSurface.extended(image) ? MicaSurface.linearCanvas(scaledWidth, scaledHeight) :
            CGContext(data: nil, width: scaledWidth, height: scaledHeight, bitsPerComponent: 8, bytesPerRow: 0,
                                      space: image.colorSpace ?? CGColorSpaceCreateDeviceRGB(),
                                      bitmapInfo: CGImageAlphaInfo.premultipliedLast.rawValue) else { throw CocoaError(.fileReadTooLarge) }
        context.interpolationQuality = .high
        context.draw(image, in: CGRect(x: 0, y: 0, width: scaledWidth, height: scaledHeight))
        guard let result = context.makeImage() else { throw CocoaError(.fileReadTooLarge) }
        return result
    }
}

extension AppDelegate {
    func startCliServer() throws {
        cliServer = try CliIpcTransport.Server(suite: AppConfig.defaultsSuite, afterReply: { [weak self] name in
            guard let self else { return }
            let once = args.contains("-mica-once") && !self.captureBusy && self.ensurePinManager().count == 0
            if name == "quit" || name == "exit" || once { NSApp.terminate(nil) }
        }) { [weak self] command in
            guard let self else { throw CliReply.cancelled }
            return try await self.dispatchCli(command)
        }
    }

    func dispatchCli(_ cmd: CliCommand) async throws -> CliReply {
        if let rawClient = cmd.mcpClient {
            guard CliConfig.mcpEnabled else { throw CliReply.error(.forbidden, "mcp", "MCP disabled") }
            let client = CliConfig.sanitizeMcpClient(rawClient)
            OcrToastPanel.show("MCP · " + client, near: CGRect(origin: NSEvent.mouseLocation, size: .zero))
        }
        switch cmd.name {
        case "update": return try await CliApplication.checkUpdate(host: self)
        case "status": return CliEntry.status(running: true)
        case "start":
            let bindings = try HotkeyAction.allCases.compactMap { action -> (HotkeyAction, String)? in
                guard let value = cmd[action.rawValue.replacingOccurrences(of: "_", with: "-")] else { return nil }
                guard let binding = HotkeyBinding(value) else { throw CliReply.usage }
                return (action, binding.iniString)
            }
            for (action, value) in bindings { AppConfig.shared[action] = value }
            if bindings.contains(where: { hotkeys.status[$0.0] == .conflict }) {
                throw CliReply.error(.hotkey, "hotkey", "Shortcut already in use")
            }
            return CliEntry.status(running: true)
        case "quit", "exit":
            if cliRecording != nil { _ = try await endCliRecording() }
            return CliReply()
        case "settings":
            let pages = SettingsWindowController.Tab.allCases
            guard let page = pages.first(where: { String(describing: $0) == (cmd.argument ?? "general") }) else { throw CliReply.usage }
            presentSettings(page)
            return CliReply()
        case "ruler":
            guard cmd.count("hide","cross","cross-hide") <= 1 else { throw CliReply.usage }
            setRuler(crosshair: cmd.has("cross") || cmd.has("cross-hide"), show: !cmd.has("hide") && !cmd.has("cross-hide"))
            return CliReply()
        case "pin": return try cliPin(cmd)
        case "clipboard": return try cliClipboard(cmd)
        case "translate":
            guard cmd.count("window","capture") == 1, cmd.options.count == (cmd.has("json") ? 2 : 1) else { throw CliReply.usage }
            handle(cmd.has("window") ? .translate : .translateCapture)
            return CliReply()
        case "record" where cmd.has("status") || cmd.has("stop"):
            guard cmd.options.count == (cmd.has("json") ? 2 : 1) else { throw CliReply.usage }
            guard let cliRecording else { throw CliReply.error(.nothing, "no_recording", "No recording") }
            if cmd.has("stop") { return try await endCliRecording() }
            return cliRecording.reply()
        case "capture","ocr","privacy","record","scroll","pick": return try await cliCapture(cmd)
        default: throw CliReply.usage
        }
    }

    private func cliClipboard(_ cmd: CliCommand) throws -> CliReply {
        guard cmd.count("text","save","temp") <= 1 else { throw CliReply.usage }
        if cmd.has("text") {
            guard let text = cliBoard.string(forType: .string) else { throw CliReply.error(.nothing,"no_text","No text") }
            return CliReply(["type":"text","text":text], text: text)
        }
        let save = cmd.has("save") || cmd.has("temp")
        guard let source = MicaSurface.decodePasteboardImage(from: cliBoard) else {
            if save { throw CliReply.error(.nothing,"no_image","No image") }
            let kind = cliBoard.string(forType: .string) == nil ? "empty" : "text"
            return CliReply(["type":kind], text: kind)
        }
        let image = try CliCommand.render(source.img, space: source.colorSpace, prefs: nil)
        var data: [String: Any] = ["type":"image","width":image.width,"height":image.height]
        guard save else { return CliReply(data, text: "image \(image.width)×\(image.height)") }
        let url = cmd.destination()
        try CliCommand.save(image, at: url)
        data["file"] = url.path
        return CliReply(data, text: url.path)
    }

    private func cliPin(_ cmd: CliCommand) throws -> CliReply {
        let manager = ensurePinManager()
        let geometry = DisplayGeometry(screens: NSScreen.screens)
        func row(_ pin: PinWindowController) -> [String: Any] {
            var fields: [String: Any] = CliEntry.bounds(geometry.toQuartz(pin.imageFrame))
            fields["id"] = pin.panel.windowNumber
            fields["zoom"] = pin.zoom
            fields["visible"] = pin.panel.isVisible
            fields["click_through"] = pin.isClickThrough
            return fields
        }
        if let name = cmd["merge"] {
            guard cmd.argument == nil, cmd.count("list", "close", "pos") == 0 else {
                throw CliReply.usage
            }
            let layout: Int32
            switch name {
            case "horizontal": layout = PIN_MERGE_HORIZONTAL
            case "vertical": layout = PIN_MERGE_VERTICAL
            case "grid": layout = PIN_MERGE_GRID
            default: throw CliReply.usage
            }
            guard let pin = manager.mergePins(layout: layout, makeKey: false) else {
                throw CliReply.error(.failure, "merge_failed", "Cannot merge pins")
            }
            return CliReply(row(pin), text: String(pin.panel.windowNumber))
        }
        if cmd.has("list") || cmd.has("close") {
            guard cmd.count("list","close","pos") == 1, cmd.argument == nil else { throw CliReply.usage }
            if let target = cmd["close"] {
                guard target == "all" || Int(target) != nil else { throw CliReply.usage }
                let matches = manager.pins.filter { target == "all" || String($0.panel.windowNumber) == target }
                guard !matches.isEmpty || target == "all" else { throw CliReply.error(.nothing,"no_pin","No such pin") }
                for pin in matches { pin.closePin(preservingEdits: false, autoShelf: false) }
                var data = ["closed":matches.count]
                data["id"] = Int(target)
                return CliReply(data)
            }
            return CliReply(["pins":manager.pins.map(row)], text: manager.pins.map {
                "\($0.panel.windowNumber)\t\($0.imageFrame)" + ($0.isClickThrough ? " [click-through]" : "")
            }.joined(separator: "\n"))
        }
        let position = cmd.has("pos") ? try cmd.coordinates("pos") : nil
        let board = cmd.argument == nil ? cliBoard : NSPasteboard.withUniqueName()
        defer { if cmd.argument != nil { board.releaseGlobally() } }
        if let path = cmd.argument {
            let input = try CliCommand.load(cmd.file(path))
            let image = try input.img.hdrCGImage ?? CliCommand.render(input.img, space: input.colorSpace, prefs: nil)
            try MicaSurface.copyToPasteboard(image, pointSize: CGSize(width: image.width, height: image.height), to: board)
        }
        guard let pin = manager.pinFromPasteboard(board, beepOnEmpty: false, makeKey: false) else {
            throw CliReply.error(.nothing, "no_image", "No image")
        }
        if let position {
            let point = CGPoint(x: position[0], y: position[1])
            pin.panel.setFrameTopLeftPoint(geometry.toAppKit(QuartzPt(point: point)).point)
        }
        return CliReply(row(pin), text: String(pin.panel.windowNumber))
    }

    private func cliCapture(_ cmd: CliCommand) async throws -> CliReply {
        let headless = cmd.count("rect","window","full") == 1
        if ["record","scroll"].contains(cmd.name) && !headless { throw CliReply.usage }
        if cmd.name == "privacy" && !headless && !cmd.has("wait") { throw CliReply.usage }
        if cmd.name == "capture" {
            guard cmd.has("privacy") || cmd.count("privacy-line","blur") == 0,
                  !cmd.has("privacy") || cmd.count("clip","pin") == 0 else { throw CliReply.usage }
            _ = try cmd.beautify()
        }
        if headless && !CliConfig.cliCapture { throw CliReply.forbidden }
        if cmd.name == "scroll" && !PermissionState.accessibilityGranted {
            throw CliReply.error(.failure,"scroll_input_failed","Accessibility access required")
        }
        guard !captureBusy else { throw CliReply.error(.failure,"busy","Capture in progress") }
        guard PermissionState.granted else { throw CliReply.error(.failure,"screen_permission","Screen Recording access required") }
        if !headless && !cmd.has("wait") {
            if cmd.name == "ocr" { handle(cmd.has("copy") ? .ocrCopy : .ocr); return CliReply() }
            if cmd.name == "pick" { handle(.colorPicker); return CliReply() }
            if cmd.count("out","temp","clip","pin","privacy","max-width","beautify","hdr") == 0 {
                let delay = try cmd.number("delay",1...60,default:0)
                if delay > 0 { coordinator.startCountdown(seconds: delay) }
                if delay == 0 { coordinator.startCapture() }
                return CliReply()
            }
        }
        cliCapturing = true
        defer { cliCapturing = false }
        if cmd.name == "capture", cmd.has("delay") { try await Task.sleep(for: .seconds(try cmd.number("delay",1...60,default:0))) }
        if headless {
            let target = try await CliTarget(cmd)
            if cmd.name == "record" { return try await beginCliRecording(cmd, target: target) }
            if cmd.name == "scroll" { return try await target.scroll(cmd) }
            guard let crop = MicaSurface.cropSelection(target.area, from: target.screens) else { throw CliReply.usage }
            return try await deliver(cmd, frame: (crop.image, target.area.origin))
        }
        let output = try await waitForSelection(cmd)
        if let color = output.1 { return Self.cliColor(color, point: output.2) }
        guard let image = output.0 else { throw CliReply.cancelled }
        return try await deliver(cmd, frame: (image, output.2))
    }

    private func deliver(_ cmd: CliCommand, frame: (CGImage, CGPoint)) async throws -> CliReply {
        guard let source = MicaSurface.copyToOwnedImg(frame.0) else { throw CocoaError(.fileReadTooLarge) }
        if cmd.name != "capture" {
            let reply = try await CliApplication.inspect(cmd, image: source.img, space: source.colorSpace)
            if cmd.has("copy") && reply.code == .success {
                cliBoard.clearContents()
                cliBoard.setString(reply.text, forType: .string)
            }
            return reply
        }
        var pixels = source.img
        if cmd.has("privacy") {
            let result = try await OcrXpcClient.shared.recognize(pixels, space: source.colorSpace)
            let masks = try PrivacyRedactor.detect(pixels, ocr: result.0, wholeLine: cmd.has("privacy-line"))
            pixels = try CliApplication.redact(cmd, image: pixels, masks: masks)
            if let hdr = source.img.hdrCGImage {
                guard let canvas = MicaSurface.linearCanvas(hdr.width, hdr.height),
                      let redacted = MicaSurface.makeCGImage(from: pixels, colorSpace: source.colorSpace)
                else { throw CocoaError(.fileWriteUnknown) }
                canvas.draw(hdr, in: CGRect(x: 0, y: 0, width: hdr.width, height: hdr.height))
                for mask in masks {
                    var rect = DisplayPx(clip: mask.rect).rect
                    guard let patch = redacted.cropping(to: rect) else { throw CocoaError(.fileWriteUnknown) }
                    rect.origin.y = CGFloat(hdr.height) - rect.maxY
                    canvas.draw(patch, in: rect)
                }
                guard let output = canvas.makeImage() else { throw CocoaError(.fileWriteUnknown) }
                if MicaSurface.hasHighlights(output) { pixels.hdrCGImage = output }
            }
        }
        let prefs = try cmd.beautify()
        let rendered: CGImage
        if let hdr = pixels.hdrCGImage {
            guard let output = prefs.map({ MicaSurface.beautifyHDR(hdr, prefs: $0, space: source.colorSpace) }) ?? hdr
            else { throw CocoaError(.fileWriteUnknown) }
            rendered = output
        } else {
            rendered = try CliCommand.render(pixels, space: source.colorSpace, prefs: prefs)
        }
        let image = try cmd.scaled(rendered)
        let url = cmd.count("out","temp") > 0 || cmd.count("clip","pin") == 0 ? cmd.destination() : nil
        if url != nil || cmd.has("clip") {
            let output = try MicaSurface.exportImage(image, hdr: cmd.has("hdr") || AppConfig.shared.hdrOutput)
            if let url { try CliCommand.save(output, at: url) }
            if cmd.has("clip") {
                try MicaSurface.copyToPasteboard(output, pointSize: CGSize(width: image.width, height: image.height), to: cliBoard)
            }
        }
        if cmd.has("pin"), ensurePinManager().addImage(image) == nil { throw CocoaError(.fileReadTooLarge) }
        return CliReply(["file":url?.path as Any,"saved":url != nil,"pinned":cmd.has("pin"),"clipboard":cmd.has("clip"),
                         "x":Int(frame.1.x),"y":Int(frame.1.y),"width":image.width,"height":image.height,
                         "action":url != nil ? "save" : cmd.has("clip") ? "copy" : "pin"], text:url?.path ?? "OK")
    }

    private func waitForSelection(_ cmd: CliCommand) async throws -> (CGImage?,String?,CGPoint) {
        let timeout = try cmd.number("timeout",1...3600,default:3600)
        let session = coordinator.session
        let previous = session.onEnd
        return try await withCheckedThrowingContinuation { continuation in
            var output: (CGImage?,String?,CGPoint)?
            var failure = CliReply.cancelled
            let timer = DispatchWorkItem {
                failure = .timeout
                session.teardown()
            }
            session.onSelectionOutput = { output = ($0,$1,$2) }
            session.onEnd = {
                timer.cancel()
                session.onSelectionOutput = nil
                session.onEnd = previous
                previous?()
                guard let output else { return continuation.resume(throwing: failure) }
                continuation.resume(returning: output)
            }
            coordinator.startCapture(mode: cmd.name == "pick" ? .colorPicker : .copyOnSelect,
                                     hdrOutput: cmd.has("hdr") || AppConfig.shared.hdrOutput)
            guard coordinator.isOverlayActive else { return session.teardown() }
            DispatchQueue.main.asyncAfter(deadline: .now() + .seconds(timeout), execute: timer)
        }
    }

    private static func cliColor(_ value: String, point: CGPoint) -> CliReply {
        let color = Int(value.dropFirst(), radix: 16) ?? 0
        let rgb = value.hasPrefix("#") ? [color >> 16, color >> 8 & 255, color & 255] :
            value.split(separator: ",").map { Int($0.trimmingCharacters(in: .whitespaces))! }
        let hex = String(format: "#%02X%02X%02X",rgb[0],rgb[1],rgb[2])
        return CliReply(["hex":hex,"r":rgb[0],"g":rgb[1],"b":rgb[2],"rgb":rgb.map(String.init).joined(separator: ","),
                         "x":Int(point.x),"y":Int(point.y)], text:hex)
    }
}
