import Foundation

extension Notification.Name {
    static let micaLanguageDidChange = Notification.Name("micaLanguageDidChange")
}

@MainActor enum L10n {
    static let languages = ["en", "zh-Hans", "zh-Hant", "ja", "ko", "fr", "de", "es"]
    private static var bundle = languageBundle()

    private static func languageBundle() -> Bundle {
        let choice = AppConfig.shared.lang
        let preferences = choice == "auto" ? Locale.preferredLanguages : [choice]
        let language = Bundle.preferredLocalizations(from: languages, forPreferences: preferences).first ?? "en"
        return Bundle(url: AppBundle.bundle.url(forResource: language, withExtension: "lproj")!)!
    }

    static func reload() {
        bundle = languageBundle()
        NotificationCenter.default.post(name: .micaLanguageDidChange, object: nil)
    }

    static func tr(_ key: String) -> String {
        bundle.localizedString(forKey: key, value: nil, table: nil)
    }

    static func format(_ key: String, _ args: CVarArg...) -> String {
        String(format: tr(key), arguments: args)
    }
}
