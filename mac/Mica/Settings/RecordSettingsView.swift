import AppKit

final class RecordSettingsView: SettingsPage {
    var onHotkeys: (() -> Void)?
    private let path = NSTextField(labelWithString: "")
    lazy var destination = popup(["P_FOLLOW", "P_CUSTOM"].map(L10n.tr), selected: 0, action: #selector(changeDirectory))
    lazy var videoRate = popup(RecordConfig.videoRates.map(String.init), selected: 0, action: #selector(update))
    lazy var gifRate = popup(RecordConfig.gifRates.map(String.init), selected: 0, action: #selector(update))
    lazy var audio = popup(RecordAudioMode.allCases.map { title($0.titleKey) }, selected: 0, action: #selector(update))
    lazy var cursor = option(title("REC_CURSOR"), action: #selector(update))
    lazy var clickFX = option(title("REC_CLICK_FX"), action: #selector(update))
    lazy var hdr = option(title("MAC_REC_HDR"), action: #selector(update))
    lazy var hideBar = option(title("MAC_REC_HIDE"), action: #selector(update))
    lazy var countdown = option(title("REC_COUNTDOWN") + "  " + L10n.format("C_DELAY_SEC", 3), action: #selector(update))
    lazy var shortcuts = SettingsButton(title: title("P_RECORD_KEYS"), target: self, action: #selector(showHotkeys))

    override init() {
        super.init()
        row(NSTextField(labelWithString: title("C_REC_DIR")), destination)
        path.usesSingleLineMode = true
        path.setAccessibilityLabel(title("C_REC_DIR"))
        path.lineBreakMode = .byTruncatingMiddle
        path.setContentCompressionResistancePriority(.defaultLow, for: .horizontal)
        let change = actionButton(title("C_CHANGE"), action: #selector(choose))
        let open = actionButton(title("G_OPEN_DIR"), action: #selector(reveal))
        row(path, change, open)
        separator()
        row(NSTextField(labelWithString: "MP4 · " + title("P_FPS")), videoRate)
        row(NSTextField(labelWithString: "GIF · " + title("P_FPS")), gifRate)
        row(NSTextField(labelWithString: "MP4 · " + title("P_AUDIO")), audio)
        separator()
        addArrangedSubview(cursor)
        addArrangedSubview(clickFX)
        addArrangedSubview(countdown)
        addArrangedSubview(hideBar)
        if #available(macOS 15, *) { addArrangedSubview(hdr) }
        shortcuts.isBordered = false
        shortcuts.contentTintColor = .linkColor
        addArrangedSubview(shortcuts)
        refresh()
    }

    required init?(coder: NSCoder) { fatalError() }

    private func refresh() {
        let value = RecordConfig.current
        destination.selectItem(at: value.directory.isEmpty ? 0 : 1)
        let save = config.defaults.string(forKey: "save_dir")!
        let fallback = save.isEmpty ? URL.downloadsDirectory.appending(path: "Mica/Recordings").path : save
        path.stringValue = value.directory.isEmpty ? fallback : value.directory
        path.toolTip = path.stringValue
        videoRate.selectItem(at: RecordConfig.videoRates.firstIndex(of: value.fps)!)
        gifRate.selectItem(at: RecordConfig.gifRates.firstIndex(of: value.gifFPS)!)
        audio.selectItem(at: RecordAudioMode.allCases.firstIndex(of: value.audio)!)
        cursor.state = value.cursor ? .on : .off
        clickFX.state = value.clickFX ? .on : .off
        clickFX.isEnabled = value.cursor
        hdr.state = value.hdr ? .on : .off
        hideBar.state = value.hideBar ? .on : .off
        countdown.state = value.countdown == 0 ? .off : .on
    }

    @objc private func changeDirectory() {
        if destination.indexOfSelectedItem == 1 { return choose() }
        setDirectory("")
    }

    func setDirectory(_ path: String) {
        RecordConfig.current.directory = path
        refresh()
    }

    @objc private func choose() {
        let panel = NSOpenPanel()
        panel.canChooseDirectories = true
        panel.canChooseFiles = false
        panel.canCreateDirectories = true
        panel.directoryURL = URL(filePath: path.stringValue)
        panel.beginSheetModal(for: window!) { [weak self] response in
            guard response == .OK, let url = panel.url else {
                self?.refresh()
                return
            }
            self?.setDirectory(url.path)
        }
    }

    @objc private func reveal() {
        NSWorkspace.shared.open(FileNaming(defaults: config.defaults, window: nil).recordingDirectory())
    }

    @objc private func showHotkeys() { onHotkeys?() }

    @objc private func update() {
        RecordConfig.current = RecordConfig(directory: RecordConfig.current.directory,
                                            fps: RecordConfig.videoRates[videoRate.indexOfSelectedItem],
                                            gifFPS: RecordConfig.gifRates[gifRate.indexOfSelectedItem],
                                            countdown: countdown.state == .on ? 3 : 0, cursor: cursor.state == .on,
                                            clickFX: clickFX.state == .on, audio: RecordAudioMode.allCases[audio.indexOfSelectedItem],
                                            hideBar: hideBar.state == .on, hdr: hdr.state == .on)
        clickFX.isEnabled = cursor.state == .on
    }

    override func resetPage() {
        RecordConfig.current = RecordConfig()
        refresh()
    }
}
