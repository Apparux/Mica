import Foundation

@MainActor final class TranslateStore: TranslateSettingsProviding {
    static let shared = TranslateStore()
    private(set) var preferences: TranslatePreferences
    private let fileURL: URL

    init(root: URL? = nil) {
        fileURL = (root ?? TranslateConfig.directory).appendingPathComponent("translate.json")
        if let data = try? Data(contentsOf: fileURL),
           let saved = try? JSONDecoder().decode(TranslatePreferences.self, from: data),
           saved.services.allSatisfy(TranslateClient.validSettings),
           Set(saved.services.map(\.id)).count == saved.services.count,
           saved.defaultServiceID == -1 || saved.services.contains(where: { $0.id == saved.defaultServiceID }),
           saved.sourceLanguage == "auto" || TranslateConfig.languages.contains(saved.sourceLanguage),
           TranslateConfig.languages.contains(saved.targetLanguage) {
            preferences = saved
            return
        }
        let newProfile = !FileManager.default.fileExists(atPath: fileURL.path)
        preferences = TranslatePreferences(defaultServiceID: newProfile ? TranslateServiceID.index : -1,
                                           sourceLanguage: "auto", targetLanguage: TranslateConfig.interfaceLanguage,
                                           services: Self.builtIns())
    }

    func service(_ id: Int) -> TranslateService? {
        preferences.services.first { $0.id == id }
    }

    func save(_ service: TranslateService, key: String = "", clear: Bool = false) throws {
        guard TranslateClient.validSettings(service) else { throw TranslateErrorCode.config }
        var updated = preferences
        switch updated.services.firstIndex(where: { $0.id == service.id }) {
        case .some(let index): updated.services[index] = service
        case .none: updated.services.append(service)
        }
        try persist(updated, id: service.id, key: key, clear: clear)
    }

    func delete(_ id: Int) throws {
        guard TranslateServiceID.custom.contains(id) else { throw TranslateErrorCode.config }
        var updated = preferences
        updated.deleteService(id)
        try persist(updated, id: id, key: "", clear: true)
    }

    func setDefault(serviceID: Int, source: String, target: String) throws {
        guard serviceID == -1 || service(serviceID) != nil, TranslateConfig.languages.contains(target),
              source == "auto" || TranslateConfig.languages.contains(source) else { throw TranslateErrorCode.config }
        var updated = preferences
        updated.defaultServiceID = serviceID
        updated.sourceLanguage = source
        updated.targetLanguage = target
        try persist(updated, id: serviceID, key: "", clear: false)
    }

    func hasSavedKey(serviceID: Int) -> Bool {
        TranslateKeychain.load(serviceID: serviceID) != nil
    }

    func test(_ service: TranslateService, key: String?) async -> TranslateResult {
        await TranslateClient.translate("Hello, world!", service: service, source: "en", target: "zh-CN", testKey: key)
    }

    private func persist(_ updated: TranslatePreferences, id: Int, key: String, clear: Bool) throws {
        let data = try JSONEncoder().encode(updated)
        try FileManager.default.createDirectory(at: fileURL.deletingLastPathComponent(),
                                                withIntermediateDirectories: true)
        let changeKey = clear || !key.isEmpty
        let previous = changeKey ? TranslateKeychain.load(serviceID: id) : nil
        if changeKey {
            guard TranslateKeychain.save(clear ? "" : key, serviceID: id) else { throw TranslateErrorCode.secret }
        }
        do {
            try data.write(to: fileURL, options: .atomic)
        } catch {
            if changeKey && !TranslateKeychain.save(previous ?? "", serviceID: id) { throw TranslateErrorCode.secret }
            throw error
        }
        preferences = updated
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
