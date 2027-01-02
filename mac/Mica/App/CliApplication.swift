import AppKit
import CoreText
import MicaCore

@MainActor enum CliApplication {
    static func run(_ input: [String]) -> Never {
        let command: CliCommand
        do { command = try CliCommand(input) }
        catch { CliReply.usage.finish(json: input.contains("--json")) }
        let job = Task { @MainActor in
            if command.name == "mcp" && !command.has("help") {
                do {
                    try await CliMcpServer(execute: execute).run(Array(input.dropFirst()))
                    exit(0)
                } catch {
                    CliReply.usage.finish(json: false)
                }
            }
            let result = await execute(command)
            result.finish(json: command.has("json"))
        }
        signal(SIGINT, SIG_IGN)
        let interrupt = DispatchSource.makeSignalSource(signal: SIGINT, queue: .global())
        interrupt.setEventHandler {
            job.cancel()
            CliReply.cancelled.finish(json: command.has("json"))
        }
        interrupt.resume()
        withExtendedLifetime(interrupt) { CFRunLoopRun() }
        exit(1)
    }

    static func execute(_ command: CliCommand) async -> CliReply {
        do {
            if command.has("help") || command.name == "help" { return try command.help() }
            switch command.name {
            case "update" where !command.has("install"):
                return try await checkUpdate()
            case "version": return CliReply(["version": UpdateChecker.current], text: "Mica \(UpdateChecker.current)")
            case "monitors": return try CliEntry.monitors()
            case "windows": return CliEntry.windowList(command["filter"] ?? "")
            case "annotate": return try command.annotate(label: drawLabel)
            case "ocr", "privacy":
                if let image = command["image"] {
                    guard !command.has("copy") else { throw CliReply.usage }
                    let input = try CliCommand.load(command.file(image))
                    return try await inspect(command, image: input.img, space: input.colorSpace)
                }
            case "translate" where !command.has("window") && !command.has("capture"):
                return try await translate(command)
            default: break
            }
            return try await CliIpcTransport.forward(command, suite: AppConfig.defaultsSuite)
        } catch let reply as CliReply { return reply }
        catch { return .error(.failure, "failed", error.localizedDescription) }
    }

    nonisolated static func drawLabel(_ op: CliOp, _ target: Surf, _ ink: UInt32, _ number: Int32?) throws {
        var surf = target
        let origin = try op.point(op.x, op.y)
        let item = OwnedAnno()
        item.raw.color = ink
        let radius = min(64, max(6, op.radius ?? op.weight ?? 14))
        let size = min(200, max(8, op.fontSize ?? (number == nil ? op.weight ?? 20 : ov_num_font_px(radius))))
        let style = (op.bold == true ? OwnedAnno.bold : 0) | (op.italic == true ? OwnedAnno.italic : 0) |
            (op.underline == true ? OwnedAnno.underline : 0)
        let color = try CliOp.rgb(op.calloutColor ?? op.labelColor, default: ink)
        let text = op.text ?? ""
        guard (number != nil || !text.isEmpty), text.utf16.count <= 65535 else { throw CliOp.bad }
        func layout(_ value: String) -> AnnotationTextRenderer {
            AnnotationTextRenderer(text: value, pixelSize: CGFloat(size), name: op.font ?? "", style: style, color: color)
        }
        func wrapped() -> AnnotationTextRenderer {
            guard let width = op.maxWidth, width > 0 else { return layout(text) }
            let attributed = NSAttributedString(string: text, attributes: [.font: layout("").font])
            let typesetter = CTTypesetterCreateWithAttributedString(attributed)
            var start = 0
            var lines = [String]()
            while start < attributed.length {
                let length = max(1, CTTypesetterSuggestLineBreak(typesetter, start, Double(width)))
                lines.append((text as NSString).substring(with: NSRange(location: start, length: length)).trimmingCharacters(in: .newlines))
                start += length
            }
            return layout(lines.joined(separator: "\n"))
        }
        let label = wrapped()
        let background = op.bg ?? op.background
        let fill = try CliOp.rgb(background, default: 0)
        let alpha = min(255, max(0, op.bgAlpha ?? (number == nil ? 200 : 255)))
        guard let number else {
            if background != nil {
                d_fill_alpha(&surf, rect_inflate(label.bounds(at: origin), 5), fill, alpha)
            }
            return label.draw(at: origin, on: target)
        }
        item.raw.tool = T_NUMBER
        item.raw.size = radius
        item.raw.radius = op.card == true ? 1 : 0
        item.number = number
        guard item.appendPoint(origin), item.setText(text) else { throw CocoaError(.fileReadTooLarge) }
        if !text.isEmpty {
            let x = op.tx ?? op.textX, y = op.ty ?? op.textY
            if x != nil || y != nil {
                guard item.appendPoint(try op.point(x,y)) else { throw CliOp.bad }
            }
            if x == nil && y == nil {
                guard AnnotationNumberController.place(item, drag: nil, in: surf.clip, scale: 1, label: label) else { throw CliOp.bad }
            }
        }
        let digits = try CliOp.rgb(op.textColor, default: ov_num_ink(ink))
        let bg = background == nil ? nil : AnnotationTextRenderer.ink(fill).copy(alpha: CGFloat(alpha) / 255)
        AnnotationNumberController.draw(item, on: target, editing: false, label: label, digitInk: digits, background: bg)
    }

    static func inspect(_ command: CliCommand, image: OwnedImg, space: CGColorSpace) async throws -> CliReply {
        let start = CFAbsoluteTimeGetCurrent()
        let (ocr, output) = try await OcrXpcClient.shared.recognize(image, space: space)
        let elapsed = (CFAbsoluteTimeGetCurrent() - start) * 1000
        if command.name == "ocr" {
            let lines = OcrXpcClient.translationLines(ocr.raw)
            let blocks = lines.enumerated().map { index, line -> [String: Any] in
                var row: [String: Any] = CliEntry.bounds(line.bounds)
                row["score"] = line.confidence
                row["row"] = ocr.raw.line[index].row
                row["text"] = line.text
                return row
            }
            var text = output.plain
            if command.has("tab") {
                var value = Str()
                defer { str_free(&value) }
                ocr_text(&ocr.raw, 9, &value)
                text = output.tableTSV ?? String(decoding: UnsafeBufferPointer(start: value.p, count: Int(value.n)), as: UTF16.self)
            }
            return CliReply(["ok": true, "text": text, "blocks": blocks, "width": image.raw.w, "height": image.raw.h,
                             "find_ms": ocr.raw.ms_find, "read_ms": elapsed], text: text, code: blocks.isEmpty ? .nothing : .success)
        }
        let whole = command.has("whole-line")
        let masks = try PrivacyRedactor.detect(image, ocr: ocr, wholeLine: whole)
        let result = try redact(command, image: image, masks: masks)
        let url = command.destination()
        let final = try CliCommand.render(result, space: space, prefs: command.beautify())
        try CliCommand.save(final, at: url)
        let boxes = masks.map { CliEntry.bounds(DisplayPx(clip: $0.rect).rect) }
        return CliReply(["path": url.path, "file": url.path, "masks": boxes.count, "blur": command.has("blur"),
                         "whole_line": whole, "width": final.width, "height": final.height, "boxes": boxes], text: url.path)
    }

    static func redact(_ command: CliCommand, image: OwnedImg, masks: [PrivacyMask]) throws -> OwnedImg {
        guard let result = image.copy() else { throw CocoaError(.fileReadTooLarge) }
        DrawQueue.sync {
            image.withSurf { source in
                result.withSurf { dst in
                    for mask in masks {
                        if command.has("blur") {
                            d_gaussian_blur(&dst, &source, mask.rect, mask.block)
                            continue
                        }
                        d_mosaic(&dst, &source, mask.rect, mask.block)
                    }
                }
            }
        }
        return result
    }

    static func translate(_ command: CliCommand) async throws -> CliReply {
        guard command.count("text","clipboard","stdin","image","list") == 1 else { throw CliReply.usage }
        let store = TranslateStore.shared
        let prefs = store.preferences
        if command.has("list") {
            guard command.count("from","to","service") == 0 else { throw CliReply.usage }
            let list = prefs.services.map { ["id": $0.id, "name": $0.name, "default": $0.id == prefs.defaultServiceID] as [String: Any] }
            return CliReply(["services": list], text: prefs.services.map { "\($0.id)\t\($0.name)" + ($0.id == prefs.defaultServiceID ? " *" : "") }.joined(separator: "\n"))
        }
        let source = command["from"] ?? prefs.sourceLanguage, target = command["to"] ?? prefs.targetLanguage
        guard source == "auto" || TranslateConfig.languages.contains(source), TranslateConfig.languages.contains(target) else { throw CliReply.usage }
        let id = try command.number("service", 0...21, default: prefs.defaultServiceID)
        guard let service = store.service(id) else { throw CliReply.error(.failure, "config", L10n.tr("TR_CONFIG_ERROR")) }
        let text: String
        switch (command["text"], command["image"], command.has("stdin")) {
        case (let value?, _, _): text = value
        case (_, let path?, _):
            let input = try CliCommand.load(command.file(path))
            text = try await OcrXpcClient.shared.recognize(input.img, space: input.colorSpace).1.plain
        case (_, _, true):
            let bytes = FileHandle.standardInput.readDataToEndOfFile()
            guard let value = String(data: bytes, encoding: .utf8), !value.utf16.contains(0), value.utf16.count <= 16000 else { throw CliReply.usage }
            text = value.hasPrefix("\u{feff}") ? String(value.dropFirst()) : value
        default: text = NSPasteboard.general.string(forType: .string) ?? ""
        }
        guard !text.isEmpty else { throw CliReply.error(.nothing, "input", L10n.tr("TR_INPUT_ERROR")) }
        let result = await TranslateClient.translate(text, service: service, source: source, target: target, allowFlip: !command.has("to"))
        guard result.code == .ok else {
            let errors = ["","cancelled","network","http","json","config","empty","limit","secret","layout",
                          "offline_missing","offline_language","offline_failed","offline_install","paragraph"]
            let code: CliExitCode = result.code == .cancel ? .cancelled : result.code == .empty ? .nothing : .failure
            throw CliReply.error(code, errors[result.code.rawValue], L10n.tr(result.code.messageKey))
        }
        return CliReply(["service": id, "source": source, "detected": result.detectedSource, "target": result.effectiveTarget,
                         "text": result.text, "elapsed_ms": result.elapsedMilliseconds], text: result.text)
    }
}
