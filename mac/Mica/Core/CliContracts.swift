import Foundation

@MainActor enum CliConfig {
    static func sanitizeMcpClient(_ raw: String) -> String {
        let controls = CharacterSet.controlCharacters
        let whitespace = CharacterSet.whitespacesAndNewlines
        let scalars = raw.unicodeScalars
        if raw.count <= 40 && !scalars.contains(where: controls.contains) &&
            scalars.first.map({ !whitespace.contains($0) }) == true &&
            scalars.last.map({ !whitespace.contains($0) }) == true {
            return raw
        }
        var clean = String()
        clean.reserveCapacity(min(raw.utf8.count, 40))
        for scalar in scalars where !controls.contains(scalar) {
            clean.unicodeScalars.append(scalar)
        }
        clean = clean.trimmingCharacters(in: whitespace)
        return clean.isEmpty ? "MCP" : String(clean.prefix(40))
    }

    static var mcpEnabled: Bool {
        get { AppConfig.shared.defaults.object(forKey: "mcp_enabled") as? Bool ?? true }
        set { AppConfig.shared.defaults.set(newValue, forKey: "mcp_enabled") }
    }

    static var mcpConfiguration: String {
        let server: [String: Any] = ["command": AppBundle.executableURL.path, "args": ["mcp"]]
        let data = try! JSONSerialization.data(withJSONObject: ["mcpServers": ["mica": server]],
                                               options: [.withoutEscapingSlashes, .sortedKeys])
        return String(decoding: data, as: UTF8.self)
    }

    static var cliCapture: Bool {
        get { AppConfig.shared.defaults.object(forKey: "cli_capture") as? Bool ?? true }
        set { AppConfig.shared.defaults.set(newValue, forKey: "cli_capture") }
    }
}

enum CliExitCode: Int32, Codable, CaseIterable {
    case success, failure, usage, notRunning, nothing, hotkey, cancelled, timeout, forbidden
}

struct CliReply: Codable, Error {
    let code: CliExitCode
    let text: String
    let json: String

    init(_ fields: [String: Any] = [:], text: String = "OK", code: CliExitCode = .success) {
        self.code = code
        self.text = text
        let object = fields.merging(["ok": code == .success]) { previous, _ in previous }
        json = String(decoding: try! JSONSerialization.data(withJSONObject: object, options: [.withoutEscapingSlashes]), as: UTF8.self)
    }

    static func error(_ code: CliExitCode, _ slug: String, _ message: String) -> Self {
        Self(["code": code.rawValue, "error": slug, "message": message.trimmingCharacters(in: .newlines)],
             text: message, code: code)
    }

    static let usage = error(.usage, "usage", "Invalid arguments. See mica help <command>.")
    static let cancelled = error(.cancelled, "cancelled", "Cancelled")
    static let timeout = error(.timeout, "timeout", "Timed out")
    static let forbidden = error(.forbidden, "forbidden", "Noninteractive capture is disabled in AI Agent settings.")

    func finish(json requested: Bool) -> Never {
        let stream = requested || code == .success ? FileHandle.standardOutput : .standardError
        stream.write(Data(((requested ? json : text) + "\n").utf8))
        exit(code.rawValue)
    }
}
