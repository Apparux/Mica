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

enum TranslateErrorCode: Int, Error {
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

    var messageKey: String {
        switch self {
        case .ok: return "TR_SUCCESS"
        case .cancel: return "TR_CANCELLED"
        case .network: return "TR_NETWORK"
        case .status: return "TR_HTTP_ERROR"
        case .json: return "TR_PARSE_ERROR"
        case .config, .offlineMissing, .offlineLanguage, .offlineFailed, .offlineInstall: return "TR_CONFIG_ERROR"
        case .empty: return "TR_EMPTY"
        case .limit: return "TR_LIMIT"
        case .secret: return "TR_KEY_ERROR"
        case .layout: return "TR_PIC_LAYOUT"
        case .paragraph: return "MAC_TR_LINE_LIMIT"
        }
    }

    func retryService(for id: Int) -> Int? {
        guard [.network, .status, .json, .empty].contains(self) || id == TranslateServiceID.google && self == .limit
        else { return nil }
        if id == TranslateServiceID.index { return TranslateServiceID.google }
        if id == TranslateServiceID.google { return TranslateServiceID.index }
        return nil
    }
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

    var isCustomEndpoint: Bool { kind == .httpJSON || kind == .chatCompletions }
    var usesCredential: Bool { [.youdao, .baidu, .microsoft].contains(kind) || !authHeader.isEmpty }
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

struct TranslateOcrLine: Equatable {
    var text: String
    var bounds: CGRect
    var angle: CGFloat
    var confidence: Float
    var orientedSize: CGSize? = nil
}

struct TranslateParagraph: Equatable {
    var text: String
    var bounds: CGRect
    var lineIndices: [Int]
    var angle: CGFloat = 0
}

protocol OcrEngineProvider {
    func recognize(_ image: CGImage) async throws -> [TranslateOcrLine]
}

protocol ParagraphGrouper {
    func group(_ lines: [TranslateOcrLine]) throws -> [TranslateParagraph]
}

@MainActor protocol TranslatePictureControlling: AnyObject {
    var onDisplay: ((CGImage?) -> Void)? { get set }
    var onClose: (() -> Void)? { get set }
    var hasFocus: Bool { get }
    func present(_ image: CGImage, lines: [TranslateOcrLine]?, beside frame: CGRect)
    func selectionWillChange()
    func setDialogHidden(_ hidden: Bool)
    func close()
}

@MainActor protocol TranslateSettingsProviding: AnyObject {
    var preferences: TranslatePreferences { get }
    func service(_ id: Int) -> TranslateService?
    func save(_ service: TranslateService, key: String, clear: Bool) throws
    func delete(_ id: Int) throws
    func setDefault(serviceID: Int, source: String, target: String) throws
    func hasSavedKey(serviceID: Int) -> Bool
    func test(_ service: TranslateService, key: String?) async -> TranslateResult
}

@MainActor enum TranslateConfig {
    static let languages = ["zh-CN", "zh-TW", "en", "ja", "ko", "fr", "de", "es", "ru"]

    static let directory: URL = {
        if AppConfig.defaultsSuite != nil {
            return FileManager.default.temporaryDirectory.appendingPathComponent("Mica-translate-\(UUID().uuidString)")
        }
        return FileManager.default.urls(for: .applicationSupportDirectory, in: .userDomainMask)[0]
            .appendingPathComponent("io.github.dark-hxx.Mica")
    }()

    static var interfaceLanguage: String {
        let preferred = AppConfig.shared.lang == "auto" ? Locale.preferredLanguages : [AppConfig.shared.lang]
        let code = Bundle.preferredLocalizations(from: L10n.languages, forPreferences: preferred).first ?? "en"
        if code == "zh-Hans" { return "zh-CN" }
        if code == "zh-Hant" { return "zh-TW" }
        return code
    }

    static func fillLanguages(_ popup: NSPopUpButton, source: Bool) {
        if source {
            popup.addItem(withTitle: L10n.tr("TR_AUTO"))
            popup.lastItem?.representedObject = "auto"
        }
        for code in languages {
            popup.addItem(withTitle: Locale(identifier: code).localizedString(forIdentifier: code) ?? code)
            popup.lastItem?.representedObject = code
        }
        popup.setAccessibilityLabel(L10n.tr(source ? "TR_SRC_LANG" : "TR_DST_LANG"))
    }

    static func fillServices(_ popup: NSPopUpButton, preferences: TranslatePreferences, selectedID: Int) {
        popup.removeAllItems()
        if selectedID == -1 {
            popup.addItem(withTitle: "—")
            popup.lastItem?.representedObject = -1
        }
        let ids = TranslateServiceID.builtInOrder + Array(TranslateServiceID.custom)
        for id in ids {
            guard let service = preferences.services.first(where: { $0.id == id }) else { continue }
            let suffix = id == preferences.defaultServiceID ? " · " + L10n.tr("TR_DEFAULT_BADGE") : ""
            let item = NSMenuItem(title: service.name + suffix, action: nil, keyEquivalent: "")
            item.representedObject = id
            popup.menu?.addItem(item)
        }
        popup.selectItem(at: popup.indexOfItem(withRepresentedObject: selectedID))
    }
}
