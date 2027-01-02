import Foundation

@MainActor final class CliMcpServer {
    typealias Object = [String: Any]
    private static let versions = ["2025-11-25", "2025-06-18", "2025-03-26", "2024-11-05"]
    private static let source = "full monitor rect window"
    private static let files = "out temp"
    private static let fields = [
        "status": "", "monitors": "", "windows": "filter",
        "capture": "\(source) \(files) inline hdr max_width clip pin delay privacy privacy_line blur beautify beautify_pad beautify_frame",
        "ocr": "\(source) image tab", "privacy": "\(source) \(files) image blur whole_line",
        "annotate": "\(files) image ops beautify beautify_pad beautify_frame",
        "pin": "file pos list close merge",
        "scroll": "\(source) \(files) steps wheel delay max_height max_width timeout scroll_at horizontal",
        "record": "\(source) \(files) duration start status stop format fps audio cursor no_cursor click_fx hdr",
        "translate": "list text image from to service allow_network"
    ]
    private static let flags: Set<String> = [
        "full", "inline", "clip", "pin", "hdr", "privacy", "privacy_line", "blur", "whole_line", "tab", "temp",
        "list", "horizontal", "start", "status", "stop", "cursor", "no_cursor", "click_fx", "allow_network"
    ]
    private static let numbers: Set<String> = [
        "monitor", "max_width", "max_height", "delay", "steps", "wheel", "timeout", "duration", "fps", "service"
    ]
    private static let tools: [Object] = fields.keys.sorted().map { name in
        var properties = Object()
        for token in fields[name]!.split(separator: " ") {
            let key = String(token)
            let type = flags.contains(key) ? "boolean" : numbers.contains(key) ? "integer" : "string"
            properties[key] = ["type": type]
        }
        if name == "pin" { properties["merge"] = ["type": "string", "enum": ["horizontal","vertical","grid"]] }
        if name == "capture" { properties["inline"] = ["type":"boolean", "description":"Return PNG as image content (32 MiB Base64 limit)"] }
        if name == "translate" { properties["allow_network"] = ["type":"boolean", "description":"Required for online translation"] }
        let schema: Object = ["type": "object", "properties": properties, "additionalProperties": false]
        return ["name": "mica_" + name, "description": "mica " + name + " " + CliCommand.usage[name]!,
                "inputSchema": schema]
    }

    private var client: String?
    private let execute: (CliCommand) async -> CliReply

    init(execute: @escaping (CliCommand) async -> CliReply) { self.execute = execute }

    func run(_ arguments: [String]) async throws {
        if arguments == ["config"] {
            print(CliConfig.mcpConfiguration)
            return
        }
        if arguments == ["tools"] {
            try write(["tools": Self.tools])
            return
        }
        guard arguments.isEmpty else { throw CliReply.usage }
        while let line = readLine() {
            if let reply = await respond(Data(line.utf8)) { try write(reply) }
        }
    }

    private func write(_ response: Object) throws {
        var data = try JSONSerialization.data(withJSONObject: response, options: [.withoutEscapingSlashes])
        data.append(10)
        try FileHandle.standardOutput.write(contentsOf: data)
    }

    func respond(_ data: Data) async -> Object? {
        let request = try? JSONSerialization.jsonObject(with: data, options: [.fragmentsAllowed])
        let packet = request as? Object
        let id = packet?["id"]
        func error(_ code: Int, _ message: String) -> Object {
            ["jsonrpc": "2.0", "id": code == -32600 ? NSNull() : id ?? NSNull(),
             "error": ["code": code, "message": message]]
        }
        guard request != nil else { return error(-32700, "Parse error") }
        guard let packet, packet["jsonrpc"] as? String == "2.0", let method = packet["method"] as? String,
              id == nil || id is String || id is NSNull ||
                (id is NSNumber && CFGetTypeID(id as CFTypeRef) != CFBooleanGetTypeID())
        else { return error(-32600, "Invalid Request") }
        guard let id else { return nil }
        let params = packet["params"] as? Object ?? [:]
        let result: Object
        switch method {
        case "initialize":
            let version = params["protocolVersion"] as? String ?? ""
            let name = (params["clientInfo"] as? Object)?["name"] as? String ?? ""
            let clean = name.components(separatedBy: .controlCharacters).joined().trimmingCharacters(in: .whitespaces)
            client = clean.isEmpty ? "MCP" : String(clean.prefix(40))
            result = ["protocolVersion": Self.versions.contains(version) ? version : Self.versions[0],
                      "capabilities": ["tools": ["listChanged": false]],
                      "serverInfo": ["name": "mica", "version": UpdateChecker.current]]
        case "ping": result = [:]
        case "tools/list": result = ["tools": CliConfig.mcpEnabled ? Self.tools : []]
        case "tools/call":
            guard let client else { return error(-32002, "Initialize first") }
            guard CliConfig.mcpEnabled else { return error(-32001, "MCP disabled") }
            guard let name = params["name"] as? String, name.hasPrefix("mica_"),
                  let args = (params["arguments"] ?? Object()) as? Object else { return error(-32602, "Invalid params") }
            do { result = try await call(String(name.dropFirst(5)), args: args, client: client) }
            catch let failure as CliReply { result = Self.content(failure) }
            catch { result = Self.content(.error(.failure, "failed", error.localizedDescription)) }
        default: return error(-32601, "Method not found")
        }
        return ["jsonrpc": "2.0", "id": id, "result": result]
    }

    private static func content(_ reply: CliReply) -> Object {
        ["content": [["type": "text", "text": reply.json]],
         "isError": reply.code != .success && reply.code != .notRunning]
    }

    private func call(_ command: String, args: Object, client: String) async throws -> Object {
        guard let keys = Self.fields[command] else { throw CliReply.usage }
        let allowed = Set(keys.split(separator: " ").map(String.init))
        var options = [command]
        var flags = Set<String>()
        for (key, value) in args {
            guard allowed.contains(key) else { throw CliReply.usage }
            let option = "--" + key.replacingOccurrences(of: "_", with: "-")
            if Self.flags.contains(key) {
                guard CFGetTypeID(value as CFTypeRef) == CFBooleanGetTypeID(), let enabled = value as? Bool
                else { throw CliReply.usage }
                if enabled {
                    flags.insert(key)
                    if key != "inline" && key != "allow_network" { options.append(option) }
                }
                continue
            }
            if Self.numbers.contains(key) {
                guard CFGetTypeID(value as CFTypeRef) != CFBooleanGetTypeID(), let number = value as? Int
                else { throw CliReply.usage }
                options += [option, String(number)]
                continue
            }
            guard let string = value as? String, !string.utf8.contains(0) else { throw CliReply.usage }
            if key == "file" {
                guard !string.hasPrefix("--") else { throw CliReply.usage }
                options.append(string)
                continue
            }
            options += [option, string]
        }
        if command == "translate" && !flags.contains("list") && !flags.contains("allow_network") {
            throw CliReply.error(.forbidden, "network", "Online translation requires allow_network: true")
        }
        if ["capture", "ocr", "privacy", "scroll", "record"].contains(command),
           args["image"] == nil, flags.isDisjoint(with: ["status","stop"]) {
            guard CliConfig.cliCapture else { throw CliReply.forbidden }
            guard flags.contains("full") || args["window"] != nil || args["rect"] != nil else { throw CliReply.usage }
        }
        let inline = flags.contains("inline")
        let temporary = FileManager.default.temporaryDirectory.appendingPathComponent(UUID().uuidString + ".noindex")
        if inline {
            guard args["out"] == nil, !flags.contains("temp") else { throw CliReply.usage }
            try FileManager.default.createDirectory(at: temporary, withIntermediateDirectories: false,
                                                    attributes: [.posixPermissions: 0o700])
            options += ["--out", temporary.appendingPathComponent("capture.png").path]
        }
        defer { if inline { try? FileManager.default.removeItem(at: temporary) } }
        var request = try CliCommand(options)
        request.mcpClient = client
        let reply = await execute(request)
        guard inline, reply.code == .success else { return Self.content(reply) }
        let url = request.destination()
        let size = try url.resourceValues(forKeys: [.fileSizeKey]).fileSize!
        guard size <= 24 * 1024 * 1024 else { throw CliReply.error(.failure, "size", "PNG exceeds inline limit") }
        let encoded = try Data(contentsOf: url).base64EncodedString()
        guard encoded.utf8.count <= 32 * 1024 * 1024 else { throw CliReply.usage }
        return ["content": [["type": "image", "mimeType": "image/png", "data": encoded]], "isError": false]
    }
}
