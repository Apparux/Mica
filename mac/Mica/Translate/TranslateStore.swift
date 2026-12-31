import Foundation

@MainActor final class TranslateStore: TranslateSettingsProviding {
    static let shared = TranslateStore()
    private(set) var preferences: TranslatePreferences
    private let fileURL: URL

    init(root: URL? = nil) {
        let root = root ?? Self.defaultRoot()
        fileURL = root.appendingPathComponent("translate.json")
        if let data = try? Data(contentsOf: fileURL),
           let saved = try? JSONDecoder().decode(TranslatePreferences.self, from: data) {
            preferences = saved
            return
        }
        preferences = TranslatePreferences(defaultServiceID: TranslateServiceID.index,
                                           sourceLanguage: "auto", targetLanguage: Self.currentTargetLanguage(),
                                           services: Self.builtIns())
    }

    func service(_ id: Int) -> TranslateService? {
        preferences.services.first { $0.id == id }
    }

    func save(_ service: TranslateService) throws {
        if let index = preferences.services.firstIndex(where: { $0.id == service.id }) {
            preferences.services[index] = service
        } else {
            preferences.services.append(service)
        }
        try persist()
    }

    func delete(_ id: Int) throws {
        preferences.deleteService(id)
        let removed = TranslateKeychain.delete(serviceID: id)
        guard removed else { throw TranslateStoreError.keychain }
        try persist()
    }

    func setDefault(serviceID: Int, source: String, target: String) throws {
        preferences.defaultServiceID = serviceID
        preferences.sourceLanguage = source
        preferences.targetLanguage = target
        try persist()
    }

    func saveKey(_ secret: String, serviceID: Int, clear: Bool) throws {
        let saved = clear ? TranslateKeychain.delete(serviceID: serviceID)
            : secret.isEmpty || TranslateKeychain.save(secret, serviceID: serviceID)
        guard saved else { throw TranslateSettingsError.keychain }
    }

    func hasSavedKey(serviceID: Int) -> Bool {
        TranslateKeychain.load(serviceID: serviceID) != nil
    }

    func currentTargetLanguage() -> String { Self.currentTargetLanguage() }

    func translate(_ text: String, service: TranslateService, source: String, target: String) async -> TranslateResult {
        await TranslateClient.translate(text, service: service, source: source, target: target)
    }

    func persist() throws {
        let encoder = JSONEncoder()
        encoder.outputFormatting = .prettyPrinted
        let data = try encoder.encode(preferences)
        try FileManager.default.createDirectory(at: fileURL.deletingLastPathComponent(),
                                                withIntermediateDirectories: true)
        try data.write(to: fileURL, options: .atomic)
    }

    private static func defaultRoot() -> URL {
        if let index = CommandLine.arguments.firstIndex(of: "--defaults-suite"),
           CommandLine.arguments.indices.contains(index + 1) {
            return URL(fileURLWithPath: NSTemporaryDirectory())
                .appendingPathComponent("mica-s8b-tests", isDirectory: true)
                .appendingPathComponent(CommandLine.arguments[index + 1], isDirectory: true)
        }
        return FileManager.default.urls(for: .applicationSupportDirectory, in: .userDomainMask)[0]
            .appendingPathComponent("io.github.dark-hxx.Mica", isDirectory: true)
    }

    static func currentTargetLanguage() -> String {
        let language = AppConfig.shared.lang
        if language != "auto" { return language == "zh-Hans" ? "zh-CN" : language == "zh-Hant" ? "zh-TW" : language }
        let preferred = Locale.preferredLanguages.first ?? "en"
        if preferred.hasPrefix("zh-Hant") || preferred.hasPrefix("zh-TW") { return "zh-TW" }
        if preferred.hasPrefix("zh") { return "zh-CN" }
        let code = String(preferred.prefix(2))
        return ["en", "ja", "ko", "fr", "de", "es"].contains(code) ? code : "en"
    }

    private static func builtIns() -> [TranslateService] {
        [
            TranslateService(id: 18, kind: .index, name: "Bilibili Index-Translate", endpoint: "https://index-translate.bilibili.com/v1/chat/completions", model: "Index-Translate-2B", account: "", authHeader: "", optionsJSON: "{}", timeout: 60),
            TranslateService(id: 0, kind: .google, name: "Google", endpoint: "https://translate.googleapis.com/translate_a/single", model: "", account: "", authHeader: "", optionsJSON: "{}", timeout: 30),
            TranslateService(id: 19, kind: .youdao, name: "Youdao", endpoint: "https://openapi.youdao.com/api", model: "", account: "", authHeader: "", optionsJSON: "{}", timeout: 30),
            TranslateService(id: 20, kind: .baidu, name: "Baidu Translate", endpoint: "https://fanyi-api.baidu.com/api/trans/vip/translate", model: "", account: "", authHeader: "", optionsJSON: "{}", timeout: 30),
            TranslateService(id: 21, kind: .microsoft, name: "Microsoft Azure Translator", endpoint: "https://api.cognitive.microsofttranslator.com/translate?api-version=3.0", model: "", account: "", authHeader: "", optionsJSON: "{}", timeout: 30)
        ]
    }
}

enum TranslateStoreError: Error {
    case keychain
}
