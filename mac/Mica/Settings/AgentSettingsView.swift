import AppKit

struct AgentInstallation {
    static let clients = [("Agents", ".agents"), ("Claude Code", ".claude"), ("Cursor", ".cursor"),
                          ("Gemini", ".gemini/config"), ("Codex", ".codex"), ("Grok", ".grok")]
    let home: URL
    let localBin: URL
    let executable: URL
    let search: [String]

    init(home: URL = FileManager.default.homeDirectoryForCurrentUser,
         localBin: URL = URL(fileURLWithPath: "/usr/local/bin"),
         executable: URL = AppBundle.executableURL,
         path: String = ProcessInfo.processInfo.environment["PATH"] ?? "") {
        self.home = home
        self.localBin = localBin
        self.executable = executable.resolvingSymlinksInPath()
        search = path.split(separator: ":").map(String.init)
    }

    var link: URL {
        let personal = home.appendingPathComponent(".local/bin/mica")
        let local = localBin.appendingPathComponent("mica")
        if linked(personal) || search.contains(personal.deletingLastPathComponent().path) { return personal }
        if linked(local) || (search.contains(localBin.path) && FileManager.default.isWritableFile(atPath: localBin.path)) { return local }
        return personal
    }

    func linked(_ url: URL) -> Bool {
        (try? FileManager.default.destinationOfSymbolicLink(atPath: url.path)) == executable.path
    }

    func toggleLink() throws {
        let target = link
        let fm = FileManager.default
        if linked(target) { return try fm.removeItem(at: target) }
        try fm.createDirectory(at: target.deletingLastPathComponent(), withIntermediateDirectories: true)
        if (try? fm.destinationOfSymbolicLink(atPath: target.path)) != nil {
            try fm.removeItem(at: target)
        }
        try fm.createSymbolicLink(at: target, withDestinationURL: executable)
    }

    func skill(_ index: Int) -> URL {
        home.appendingPathComponent(Self.clients[index].1 + "/skills/mica/SKILL.md")
    }

    func sync(_ indices: [Int], install: Bool) throws {
        let fm = FileManager.default
        let source = AppBundle.bundleURL.appendingPathComponent("Contents/Resources/SKILL.md")
        let data = install ? try Data(contentsOf: source) : nil
        for index in indices {
            let file = skill(index)
            if let data {
                try fm.createDirectory(at: file.deletingLastPathComponent(), withIntermediateDirectories: true)
                try data.write(to: file, options: .atomic)
                continue
            }
            if fm.fileExists(atPath: file.path) { try fm.removeItem(at: file) }
        }
    }
}

final class AgentSettingsView: SettingsPage {
    private let installation = AgentInstallation()
    private lazy var mcp = option(title("MAC_MCP_ALLOW"), action: #selector(change))
    private lazy var capture = option(title("C_CLI_CAPTURE"), action: #selector(change))
    private lazy var link = actionButton("", action: #selector(toggleLink))
    private let status = NSTextField(labelWithString: "")
    private var clients = [NSButton]()
    private lazy var install = actionButton(title("MAC_AGENT_INSTALL"), action: #selector(sync(_:)))
    private lazy var remove = actionButton(title("MAC_AGENT_REMOVE"), action: #selector(sync(_:)))

    override init() {
        super.init()
        addArrangedSubview(capture)
        row(mcp, actionButton(title("MAC_MCP_COPY"), action: #selector(copyMCP)))
        separator()
        row(NSTextField(labelWithString: title("AG_CLI_HEAD")), link)
        addArrangedSubview(status)
        separator()
        row(NSTextField(labelWithString: "SKILL.md"), install, remove)
        for (index, client) in AgentInstallation.clients.enumerated() {
            let button = option(client.0, action: #selector(change))
            button.toolTip = installation.skill(index).path
            clients.append(button)
            addArrangedSubview(button)
        }
        NotificationCenter.default.addObserver(self, selector: #selector(refresh), name: NSApplication.didBecomeActiveNotification, object: nil)
        refresh()
    }

    deinit { NotificationCenter.default.removeObserver(self) }
    required init?(coder: NSCoder) { fatalError() }

    @objc private func refresh() {
        mcp.state = CliConfig.mcpEnabled ? .on : .off
        capture.state = CliConfig.cliCapture ? .on : .off
        let file = installation.link
        let directory = file.deletingLastPathComponent().path
        let visible = installation.search.contains(directory)
        link.title = title(installation.linked(file) ? "AG_PATH_REMOVE" : "AG_PATH_ADD")
        let short = file.path.replacingOccurrences(of: installation.home.path + "/", with: "~/")
        status.stringValue = short + (visible ? "   ✓ PATH" : "   ∉ PATH")
        status.toolTip = visible ? nil : "export PATH=\"\(directory):$PATH\""
        for (index, button) in clients.enumerated() {
            let installed = FileManager.default.fileExists(atPath: installation.skill(index).path)
            button.title = AgentInstallation.clients[index].0 + (installed ? "   ✓" : "")
        }
        change()
    }

    @objc private func copyMCP() {
        NSPasteboard.general.clearContents()
        NSPasteboard.general.setString(CliConfig.mcpConfiguration, forType: .string)
    }

    @objc private func change() {
        if CliConfig.mcpEnabled != (mcp.state == .on) { CliConfig.mcpEnabled = mcp.state == .on }
        if CliConfig.cliCapture != (capture.state == .on) { CliConfig.cliCapture = capture.state == .on }
        install.isEnabled = clients.contains { $0.state == .on }
        remove.isEnabled = install.isEnabled
    }

    @objc private func toggleLink() {
        do { try installation.toggleLink() }
        catch { NSApp.presentError(error) }
        refresh()
    }

    @objc private func sync(_ sender: NSButton) {
        do { try installation.sync(clients.indices.filter { clients[$0].state == .on }, install: sender === install) }
        catch { NSApp.presentError(error) }
        refresh()
    }

    override func resetPage() {
        config.defaults.removeObject(forKey: "cli_capture")
        config.defaults.removeObject(forKey: "mcp_enabled")
        for button in clients { button.state = .off }
        refresh()
    }
}
