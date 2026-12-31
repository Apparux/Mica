import AppKit

enum TranslateServiceID {
    static let index = 18
    static let google = 0
    static let youdao = 19
    static let baidu = 20
    static let microsoft = 21
    static let custom = 1...16
    static let builtInOrder = [index, google, youdao, baidu, microsoft]
}

enum TranslateServiceKind: String, Codable, CaseIterable {
    case index
    case google
    case youdao
    case baidu
    case microsoft
    case chatCompletions
    case httpJSON
}

enum TranslateErrorCode: Int, Codable {
    case ok = 0
    case cancel = 1
    case network = 2
    case status = 3
    case json = 4
    case config = 5
    case empty = 6
    case limit = 7
    case secret = 8
    case layout = 9
    case offlineMissing = 10
    case offlineLanguage = 11
    case offlineFailed = 12
    case offlineInstall = 13
    case paragraph = 14
}

struct TranslateService: Codable, Equatable, Identifiable {
    var id: Int
    var kind: TranslateServiceKind
    var name: String
    var endpoint: String
    var model: String
    var account: String
    var authHeader: String
    var optionsJSON: String
    var timeout: Int
}

struct TranslatePreferences: Codable, Equatable {
    var defaultServiceID = TranslateServiceID.index
    var sourceLanguage = "auto"
    var targetLanguage = "en"
    var services: [TranslateService] = []

    mutating func deleteService(_ id: Int) {
        services.removeAll { $0.id == id }
        if defaultServiceID == id { defaultServiceID = -1 }
    }
}

struct TranslateResult {
    var code: TranslateErrorCode
    var text: String
    var effectiveSource: String
    var effectiveTarget: String
    var detectedSource: String
    var retryServiceID: Int?
    var elapsedMilliseconds: Double
}

enum TranslateSettingsError: Error {
    case keychain
}

struct TranslateOcrLine: Equatable {
    var text: String
    var bounds: CGRect
    var angle: CGFloat
    var confidence: Float
}

struct TranslateParagraph: Equatable {
    var text: String
    var bounds: CGRect
    var lineRange: Range<Int>
}

protocol OcrEngineProvider {
    func recognize(_ image: CGImage) async throws -> [TranslateOcrLine]
}

protocol ParagraphGrouper {
    func group(_ lines: [TranslateOcrLine]) throws -> [TranslateParagraph]
}

@MainActor protocol TranslateSettingsProviding: AnyObject {
    var preferences: TranslatePreferences { get }
    func service(_ id: Int) -> TranslateService?
    func save(_ service: TranslateService) throws
    func delete(_ id: Int) throws
    func setDefault(serviceID: Int, source: String, target: String) throws
    func saveKey(_ secret: String, serviceID: Int, clear: Bool) throws
    func hasSavedKey(serviceID: Int) -> Bool
    func currentTargetLanguage() -> String
    func translate(_ text: String, service: TranslateService, source: String, target: String) async -> TranslateResult
}

@MainActor final class TranslateConfig {
    static let shared = TranslateConfig(defaults: AppConfig.shared.defaults)
    private let defaults: UserDefaults

    init(defaults: UserDefaults) {
        self.defaults = defaults
        defaults.register(defaults: [
            "translate_hotkey": "none",
            "translate_clipboard_hotkey": "none",
            "translate_capture_hotkey": "none"
        ])
    }

    var textHotkey: String {
        get { defaults.string(forKey: "translate_hotkey")! }
        set { defaults.set(newValue, forKey: "translate_hotkey") }
    }

    var clipboardHotkey: String {
        get { defaults.string(forKey: "translate_clipboard_hotkey")! }
        set { defaults.set(newValue, forKey: "translate_clipboard_hotkey") }
    }

    var captureHotkey: String {
        get { defaults.string(forKey: "translate_capture_hotkey")! }
        set { defaults.set(newValue, forKey: "translate_capture_hotkey") }
    }
}
