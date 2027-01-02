import AppKit

enum RecordFormat: String, CaseIterable {
    case mp4, gif
}

enum RecordAudioMode: String, CaseIterable {
    case off, system, mic, both

    var systemAudio: Bool { self == .system || self == .both }
    var microphone: Bool { self == .mic || self == .both }
    var titleKey: String {
        switch self {
        case .off: return "REC_AUD_OFF"
        case .system: return "REC_AUD_SYS"
        case .mic: return "REC_AUD_MIC"
        case .both: return "REC_AUD_BOTH"
        }
    }
}

struct RecordConfig: Equatable {
    var directory = ""
    var fps = 30
    var gifFPS = 15
    var countdown = 3
    var cursor = true
    var clickFX = false
    var audio = RecordAudioMode.off
    var hideBar = false
    var hdr = false

    static let videoRates = [15, 30, 60]
    static let gifRates = [10, 15]

    @MainActor private static let defaults: UserDefaults = {
        let defaults = AppConfig.shared.defaults
        defaults.register(defaults: RecordConfig().values)
        return defaults
    }()

    private var values: [String: Any] {
        ["rec_dir": directory, "rec_fps": fps, "rec_gif_fps": gifFPS, "rec_countdown": countdown,
         "rec_cursor": cursor, "rec_click_fx": clickFX, "rec_audio": audio.rawValue, "rec_hide_bar": hideBar,
         "rec_hdr": hdr]
    }

    @MainActor static var current: Self {
        get {
            let fps = defaults.integer(forKey: "rec_fps")
            let gif = defaults.integer(forKey: "rec_gif_fps")
            return Self(directory: defaults.string(forKey: "rec_dir")!,
                        fps: videoRates.contains(fps) ? fps : 30, gifFPS: gifRates.contains(gif) ? gif : 15,
                        countdown: defaults.integer(forKey: "rec_countdown") == 0 ? 0 : 3,
                        cursor: defaults.bool(forKey: "rec_cursor"), clickFX: defaults.bool(forKey: "rec_click_fx"),
                        audio: RecordAudioMode(rawValue: defaults.string(forKey: "rec_audio")!) ?? .off,
                        hideBar: defaults.bool(forKey: "rec_hide_bar"), hdr: defaults.bool(forKey: "rec_hdr"))
        }
        set {
            for (key, value) in newValue.values { defaults.set(value, forKey: key) }
        }
    }
}

struct RecordRequest {
    let displayID: CGDirectDisplayID
    let display: CGRect
    let scale: CGFloat
    let geometry: DisplayGeometry
    var format: RecordFormat
    private(set) var pixels: CGRect
    var width: Int { Int(pixels.width) }
    var height: Int { Int(pixels.height) }
    @MainActor var supportsHDR: Bool {
        format == .mp4 && NSScreen.screens.contains { $0.displayID == displayID && $0.supportsHDR }
    }
    var sourceRect: CGRect {
        CGRect(x: pixels.minX / scale, y: pixels.minY / scale, width: pixels.width / scale, height: pixels.height / scale)
    }
    var selection: CGRect { sourceRect.offsetBy(dx: display.minX, dy: display.minY) }

    init?(format: RecordFormat, selection: CGRect, screens: [DisplaySnapshot], geometry: DisplayGeometry) {
        func area(_ screen: DisplaySnapshot) -> CGFloat {
            let part = screen.quartzFrame.intersection(selection)
            return part.width * part.height
        }
        guard let screen = screens.max(by: { area($0) < area($1) }) else { return nil }
        let part = selection.intersection(screen.quartzFrame)
        guard part.width * screen.scale >= 32, part.height * screen.scale >= 32 else { return nil }
        self.format = format
        self.geometry = geometry
        displayID = screen.displayID
        display = screen.quartzFrame
        scale = screen.scale
        pixels = .zero
        resize(to: screen.pixels(part).rect)
    }

    mutating func resize(to rect: CGRect) {
        let bounds = CGSize(width: floor(display.width * scale), height: floor(display.height * scale))
        let w = max(32, Int(min(bounds.width, rect.width)) & ~1)
        let h = max(32, Int(min(bounds.height, rect.height)) & ~1)
        pixels = CGRect(x: max(0, min(bounds.width - CGFloat(w), rect.minX.rounded())),
                        y: max(0, min(bounds.height - CGFloat(h), rect.minY.rounded())),
                        width: CGFloat(w), height: CGFloat(h))
    }
}

enum RecordSessionState {
    case ready, countdown, recording, paused, saving
    var live: Bool { self == .recording || self == .paused }
}

struct RecordResult {
    let url: URL
    let duration: TimeInterval
    let bytes: Int
}

struct RecordSessionCallbacks {
    let pasteboard: NSPasteboard
    let onState: (RecordSessionState) -> Void
    let onEnd: (RecordResult?) -> Void
    let showMessage: (String) -> Void
    var canStopExternally: () -> Bool = { false }
}

@MainActor protocol RecordSessionControlling: AnyObject {
    var state: RecordSessionState { get }
    func start()
    func togglePause()
    func stop()
    func interrupt()
}
