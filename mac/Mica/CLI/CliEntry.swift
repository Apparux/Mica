import AppKit
import MicaCore

struct CliCommand {
    static let usage = [
        "mcp": "[config|tools]", "help": "[COMMAND]", "version": "", "status": "", "quit": "", "exit": "",
        "monitors": "", "windows": "[--filter WORD]",
        "annotate": "--image FILE [--spec FILE | --ops JSON | --stdin] [--beautify PRESET] [--beautify-pad PAD] [--beautify-frame FRAME] [--out PATH | --temp]",
        "ocr": "[--copy | --image FILE | SOURCE] [--tab] [--once]",
        "privacy": "(--image FILE | SOURCE) [--whole-line] [--blur] [--out PATH | --temp] [--once]",
        "translate": "(--text TEXT | --clipboard | --stdin | --image FILE | --list | --window | --capture) [--from LANG] [--to LANG] [--service ID]",
        "start": "[--hotkey KEY] [--ACTION-hotkey KEY]", "settings": "[PAGE]",
        "capture": "[SOURCE] [--hdr] [--delay S] [--out PATH | --temp] [--clip] [--pin] [--max-width PX] [--beautify PRESET] [--beautify-pad PAD] [--beautify-frame FRAME] [--privacy [--privacy-line] [--blur]] [--once]",
        "clipboard": "[--save PATH | --temp | --text] [--once]",
        "pin": "[FILE [--pos X,Y] | --list | --close ID|all | --merge horizontal|vertical|grid] [--once]",
        "pick": "[--wait [--timeout S]] [--once]", "ruler": "[--hide | --cross | --cross-hide]",
        "record": "(--duration S | --start | --status | --stop) [SOURCE] [--hdr] [--format mp4|gif] [--fps N] [--audio off|sys|mic|both] [--cursor | --no-cursor] [--click-fx] [--out PATH | --temp]",
        "scroll": "SOURCE [--steps N] [--wheel N] [--delay MS] [--max-height PX] [--max-width PX] [--timeout S] [--scroll-at X,Y] [--horizontal] [--out PATH | --temp]",
        "update": "[--install]"
    ]

    var mcpClient: String?
    let name: String
    let argv: [String]
    let cwd: String
    private(set) var options = [String: String]()
    private(set) var argument: String?

    func has(_ key: String) -> Bool { options[key] != nil }
    subscript(_ key: String) -> String? { options[key] }
    func count(_ keys: String...) -> Int { keys.filter(has).count }

    init(_ args: [String], cwd: String = FileManager.default.currentDirectoryPath) throws {
        guard let first = args.first else { throw CliReply.usage }
        name = ["-h":"help", "--help":"help", "--version":"version"][first] ?? first
        guard Self.usage[name] != nil else { throw CliReply.usage }
        self.cwd = cwd
        argv = args
        let valued: Set<String> = ["filter","image","spec","ops","beautify","beautify-pad","beautify-frame",
            "out","from","to","service","monitor","rect","timeout","delay","max-width","save","pos","close","merge",
            "duration","fps","format","audio","steps","wheel","max-height","scroll-at"]
        var rest = args.dropFirst()
        while let token = rest.popFirst() {
            if ["-h","--help"].contains(token) {
                options["help"] = ""
                continue
            }
            if !token.hasPrefix("--") {
                guard ["help","settings","pin","mcp"].contains(name), argument == nil else { throw CliReply.usage }
                argument = token
                continue
            }
            let key = String(token.dropFirst(2))
            let hotkey = name == "start" && HotkeyAction.allCases.contains { $0.rawValue.replacingOccurrences(of: "_", with: "-") == key }
            let source = ["full","monitor","rect","window"].contains(key) && ["ocr","privacy","capture","record","scroll"].contains(name)
            let wait = ["wait","timeout"].contains(key) && ["ocr","privacy","capture"].contains(name)
            let available = Self.usage[name]!.split { !$0.isLetter && !$0.isNumber && $0 != "-" }
            guard !has(key), !key.isEmpty, key != "ACTION-hotkey",
                  key == "json" || source || wait || hotkey || available.contains(Substring(token)) else { throw CliReply.usage }
            let valueRequired = valued.contains(key) || hotkey || (key == "window" && name != "translate") ||
                (key == "text" && name == "translate")
            if valueRequired {
                guard let value = rest.popFirst(), !value.isEmpty || key == "text",
                      !value.hasPrefix("--") || key == "text" else { throw CliReply.usage }
                options[key] = value
                continue
            }
            options[key] = ""
        }
        guard !has("help") else { return }
        guard count("temp","out","save") <= 1, count("full","rect","window","image","wait") <= 1,
              !has("monitor") || has("full"), !has("timeout") || has("wait") || name == "scroll" else { throw CliReply.usage }
    }

    func number(_ key: String, _ range: ClosedRange<Int>, default fallback: Int) throws -> Int {
        guard let raw = self[key] else { return fallback }
        guard let value = Int(raw), range.contains(value) else { throw CliReply.usage }
        return value
    }

    func file(_ path: String) -> URL {
        URL(fileURLWithPath: path, relativeTo: URL(fileURLWithPath: cwd, isDirectory: true)).standardizedFileURL
    }

    func destination(_ ext: String = "png") -> URL {
        let filename = "mica-\(name)-\(UUID().uuidString).\(ext)"
        guard let path = self["out"] ?? self["save"] else {
            return FileManager.default.temporaryDirectory.appendingPathComponent(filename)
        }
        let url = file(path)
        return url.hasDirectoryPath ? url.appendingPathComponent(filename) : url
    }

    func help() throws -> CliReply {
        let topic = name == "help" ? argument : name
        let topics = topic.map { [$0] } ?? Self.usage.keys.sorted()
        let lines = try topics.map { command -> String in
            guard let usage = Self.usage[command] else { throw CliReply.usage }
            return "mica \(command) \(usage) [--json]"
        }
        let message = (lines + ["SOURCE = --full [--monitor N] | --window ID|TITLE|active | --rect X,Y,W,H | --wait [--timeout S] (interactive capture, ocr, privacy)"]).joined(separator: "\n")
        return CliReply(["help": message], text: message)
    }

    @MainActor func beautify(_ spec: CliBeautify? = nil) throws -> BeautifyPrefs? {
        guard has("beautify") || spec?.enabled == true else {
            guard !has("beautify-pad"), !has("beautify-frame") else { throw CliReply.usage }
            return nil
        }
        var prefs = AnnotationConfig.shared.beautifyPrefs
        prefs.enabled = true
        prefs.shadow = spec?.shadow ?? prefs.shadow
        prefs.round = spec?.round ?? prefs.round
        if let preset = self["beautify"] ?? spec?.preset, !beautify_parse_preset(Array(preset.utf16) + [0], &prefs.preset) { throw CliReply.usage }
        if let pad = self["beautify-pad"] ?? spec?.padding, !beautify_parse_padding(Array(pad.utf16) + [0], &prefs.padding) { throw CliReply.usage }
        if let frame = self["beautify-frame"] ?? spec?.frame, !beautify_parse_frame(Array(frame.utf16) + [0], &prefs.frame) { throw CliReply.usage }
        return prefs
    }
}

enum CliEntry {
    static func arguments(_ argv: [String]) -> [String]? {
        var rest = argv.dropFirst()
        if rest.first == "--defaults-suite" { rest = rest.dropFirst(2) }
        guard let first = rest.first else { return nil }
        if first.hasPrefix("-psn_") || first.hasPrefix("-Apple") || first.hasPrefix("-NS") ||
            first == "-NSDocumentRevisionsDebugMode" || first == "-hotkey" || first == "--recheck" || first == "-mica-once" { return nil }
        #if MICA_SELF_TEST
        if first == "--self-test" || first.hasPrefix("--measure-") { return nil }
        #endif
        return Array(rest)
    }

    static func applicationBundlePath(for path: String = AppBundle.executableURL.path) -> URL {
        URL(fileURLWithPath: path).resolvingSymlinksInPath()
            .deletingLastPathComponent().deletingLastPathComponent().deletingLastPathComponent()
    }

    @MainActor static func status(running: Bool) -> CliReply {
        let exe = AppBundle.executableURL
        let service = AppBundle.bundleURL.appendingPathComponent("Contents/XPCServices/\(AppBundle.bundleID).OCRService.xpc/Contents/MacOS/MicaOCRService")
        return CliReply(["running": running, "version": UpdateChecker.current, "exe": exe.path,
                         "ocr_installed": FileManager.default.isExecutableFile(atPath: service.path),
                         "cli_capture": CliConfig.cliCapture], text: running ? "Mica is running" : "Mica is not running",
                        code: running ? .success : .notRunning)
    }

    static func bounds(_ rect: CGRect) -> [String: Int] {
        ["x": Int(rect.minX), "y": Int(rect.minY), "width": Int(rect.width), "height": Int(rect.height)]
    }

    @MainActor static func monitors() throws -> CliReply {
        let screens = NSScreen.screens
        guard !screens.isEmpty else { throw CliReply.error(.failure, "no_monitors", "No displays") }
        let geometry = DisplayGeometry(screens: screens)
        let list = screens.enumerated().map { offset, screen -> [String: Any] in
            var fields: [String: Any] = bounds(geometry.toQuartz(screen.frame))
            fields["index"] = offset + 1
            fields["name"] = screen.localizedName
            fields["primary"] = screen.displayID == CGMainDisplayID()
            fields["work"] = bounds(geometry.toQuartz(screen.visibleFrame))
            fields["scale"] = screen.backingScaleFactor
            return fields
        }
        return CliReply(["monitors": list], text: screens.enumerated().map { "\($0.offset + 1)\t\($0.element.localizedName)" }.joined(separator: "\n"))
    }

    struct Window {
        let id: CGWindowID
        let pid: pid_t
        let owner: String
        let title: String
        let frame: CGRect
        let active: Bool
        var handle: String { String(format: "0x%08X", id) }
        func matches(_ query: String) -> Bool {
            query.isEmpty || owner.localizedCaseInsensitiveContains(query) || title.localizedCaseInsensitiveContains(query)
        }
    }

    @MainActor static func windows() -> [Window] {
        let front = NSWorkspace.shared.frontmostApplication?.processIdentifier
        var found = false
        let raw = CGWindowListCopyWindowInfo([.optionOnScreenOnly, .excludeDesktopElements], kCGNullWindowID) as? [NSDictionary] ?? []
        return raw.compactMap { item in
            guard item[kCGWindowLayer] as? Int == 0, let id = item[kCGWindowNumber] as? CGWindowID,
                  let pid = item[kCGWindowOwnerPID] as? pid_t, let bounds = item[kCGWindowBounds] as? NSDictionary,
                  let frame = CGRect(dictionaryRepresentation: bounds), !frame.isEmpty else { return nil }
            let active = !found && front == pid
            if active { found = true }
            return Window(id: id, pid: pid, owner: item[kCGWindowOwnerName] as? String ?? "",
                          title: item[kCGWindowName] as? String ?? "", frame: frame, active: active)
        }
    }

    @MainActor static func windowList(_ filter: String) -> CliReply {
        let list = windows().filter { $0.matches(filter) }
        let rows = list.map { window -> [String: Any] in
            var fields: [String: Any] = bounds(window.frame)
            fields["hwnd"] = window.handle
            fields["title"] = window.title
            fields["process"] = window.owner
            fields["pid"] = window.pid
            fields["active"] = window.active
            fields["minimized"] = false
            return fields
        }
        return CliReply(["windows": rows], text: list.map { "\($0.handle)\t\($0.owner)\t\($0.title)" }.joined(separator: "\n"))
    }
}
