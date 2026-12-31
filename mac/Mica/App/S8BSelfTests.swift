#if MICA_SELF_TEST
import AppKit
import Carbon
import CryptoKit
import Foundation

private final class TranslateURLProtocol: URLProtocol {
    struct Reply {
        var status: Int
        var body: Data
        var redirect: URL?
        var delay: TimeInterval
    }

    private static let lock = NSLock()
    private static var responder: ((URLRequest) -> Reply) = { _ in Reply(status: 500, body: Data(), redirect: nil, delay: 0) }
    private(set) static var lastRequest: URLRequest?
    private(set) static var lastBody = ""
    private let stateLock = NSLock()
    private var cancelled = false

    static func configure(_ next: @escaping (URLRequest) -> Reply) {
        lock.lock()
        responder = next
        lock.unlock()
    }

    override class func canInit(with request: URLRequest) -> Bool { request.url != nil }
    override class func canonicalRequest(for request: URLRequest) -> URLRequest { request }

    override func startLoading() {
        let body = Self.readBody(request)
        Self.lock.lock()
        Self.lastRequest = request
        Self.lastBody = body
        let reply = Self.responder(request)
        Self.lock.unlock()
        let deliver = { [weak self] in
            guard let self else { return }
            self.stateLock.lock()
            let cancelled = self.cancelled
            self.stateLock.unlock()
            guard !cancelled, let url = self.request.url,
                  let response = HTTPURLResponse(url: url, statusCode: reply.status,
                                                 httpVersion: "HTTP/1.1", headerFields: ["Content-Type": "application/json"]) else { return }
            if let redirect = reply.redirect {
                self.client?.urlProtocol(self, wasRedirectedTo: URLRequest(url: redirect), redirectResponse: response)
                return
            }
            self.client?.urlProtocol(self, didReceive: response, cacheStoragePolicy: .notAllowed)
            self.client?.urlProtocol(self, didLoad: reply.body)
            self.client?.urlProtocolDidFinishLoading(self)
        }
        if reply.delay == 0 { deliver(); return }
        DispatchQueue.global().asyncAfter(deadline: .now() + reply.delay, execute: deliver)
    }

    override func stopLoading() {
        stateLock.lock()
        cancelled = true
        stateLock.unlock()
    }

    private static func readBody(_ request: URLRequest) -> String {
        if let body = request.httpBody { return String(decoding: body, as: UTF8.self) }
        guard let stream = request.httpBodyStream else { return "" }
        stream.open()
        defer { stream.close() }
        var data = Data()
        var bytes = [UInt8](repeating: 0, count: 4096)
        while stream.hasBytesAvailable {
            let count = stream.read(&bytes, maxLength: bytes.count)
            if count <= 0 { break }
            data.append(contentsOf: bytes[..<count])
        }
        return String(decoding: data, as: UTF8.self)
    }
}

private final class TranslateRequestCounter {
    private let lock = NSLock()
    private var count = 0

    func increment() {
        lock.lock()
        count += 1
        lock.unlock()
    }

    var value: Int {
        lock.lock()
        defer { lock.unlock() }
        return count
    }
}

@MainActor func checkS8B1(suite: String) async throws {
    let oldProtocol = TranslateClient.testProtocolClass
    defer { TranslateClient.testProtocolClass = oldProtocol }
    TranslateClient.testProtocolClass = TranslateURLProtocol.self
    let defaults = AppConfig.shared.defaults
    let oldDomain = defaults.persistentDomain(forName: suite)
    defaults.removePersistentDomain(forName: suite)
    defer {
        defaults.removePersistentDomain(forName: suite)
        if let oldDomain { defaults.setPersistentDomain(oldDomain, forName: suite) }
    }

    try requireAnnotation(TranslateServiceID.builtInOrder == [18, 0, 19, 20, 21] &&
                          TranslateServiceID.custom == 1...16 &&
                          TranslateErrorCode.layout.rawValue == 9 && TranslateErrorCode.offlineInstall.rawValue == 13 &&
                          TranslateErrorCode.paragraph.rawValue == 14 && TranslateKeychain.usesIsolatedMemory,
                          "translation IDs and error codes")
    try requireAnnotation(TranslateKeychain.save("s8b1-youdao-secret", serviceID: 19) &&
                          TranslateKeychain.save("s8b1-baidu-secret", serviceID: 20) &&
                          TranslateKeychain.save("s8b1-azure-secret", serviceID: 21) &&
                          TranslateKeychain.save("s8b1-custom-secret", serviceID: 1) &&
                          TranslateKeychain.save("s8b1-custom-secret", serviceID: 2) &&
                          TranslateKeychain.load(serviceID: 19) == "s8b1-youdao-secret",
                          "suite-isolated Keychain save and load")
    let store = TranslateStore()
    try store.setDefault(serviceID: 18, source: "auto", target: "zh-CN")
    let storePath = URL(fileURLWithPath: NSTemporaryDirectory()).appendingPathComponent("mica-s8b-tests", isDirectory: true)
        .appendingPathComponent(suite, isDirectory: true).appendingPathComponent("translate.json")
    let storedText = String(data: try Data(contentsOf: storePath), encoding: .utf8) ?? ""
    try requireAnnotation(!storedText.contains("s8b1-") && !storedText.contains("secret"), "no secret in translation JSON")
    try store.delete(18)
    try requireAnnotation(store.preferences.defaultServiceID == -1 &&
                          store.service(0)?.kind == .google,
                          "deleting default does not select Google")

    let youdao = TranslateService(id: 19, kind: .youdao, name: "Youdao", endpoint: "https://openapi.youdao.com/api",
                                  model: "", account: "app-key", authHeader: "", optionsJSON: "{}", timeout: 3)
    let baidu = TranslateService(id: 20, kind: .baidu, name: "Baidu", endpoint: "https://fanyi-api.baidu.com/api/trans/vip/translate",
                                 model: "", account: "app-id", authHeader: "", optionsJSON: "{}", timeout: 3)
    let azure = TranslateService(id: 21, kind: .microsoft, name: "Azure", endpoint: "https://api.cognitive.microsofttranslator.com/translate?api-version=3.0",
                                 model: "", account: "westus", authHeader: "", optionsJSON: "{}", timeout: 3)
    let customChat = TranslateService(id: 1, kind: .chatCompletions, name: "Chat", endpoint: "https://chat.test/v1/chat/completions",
                                      model: "test-model", account: "", authHeader: "X-Test-Key",
                                      optionsJSON: "{\"prompt\":\"Translate ${source} to ${target}.\"}", timeout: 3)
    let customHTTP = TranslateService(id: 2, kind: .httpJSON, name: "JSON", endpoint: "http://127.0.0.1:8123/translate",
                                      model: "", account: "", authHeader: "X-Test-Key",
                                      optionsJSON: "{\"body\":{\"q\":\"${text}\",\"source\":\"${source}\",\"target\":\"${target}\"},\"result\":\"/translatedText\",\"headers\":{\"X-Mode\":\"offline\"}}", timeout: 3)
    let services = [
        TranslateService(id: 18, kind: .index, name: "Index", endpoint: "https://index-translate.bilibili.com/v1/chat/completions", model: "Index-Translate-2B", account: "", authHeader: "", optionsJSON: "{}", timeout: 3),
        TranslateService(id: 0, kind: .google, name: "Google", endpoint: "https://translate.googleapis.com/translate_a/single", model: "", account: "", authHeader: "", optionsJSON: "{}", timeout: 3),
        youdao, baidu, azure, customChat, customHTTP
    ]
    let translatedJSON = Data("{\"choices\":[{\"message\":{\"content\":\"translated\"}}]}".utf8)
    for service in services {
        TranslateURLProtocol.configure { request in
            let body = TranslateURLProtocol.lastBody
            if service.kind == .index {
                guard request.url?.host == "index-translate.bilibili.com" else {
                    return .init(status: 500, body: Data(), redirect: nil, delay: 0)
                }
                return .init(status: 200, body: translatedJSON, redirect: nil, delay: 0)
            }
            if service.kind == .google {
                guard request.httpMethod == "GET", request.url?.query?.contains("q=Hello") == true else {
                    return .init(status: 500, body: Data(), redirect: nil, delay: 0)
                }
                return .init(status: 200, body: Data("[[[\"translated\",\"Hello\"]]]".utf8), redirect: nil, delay: 0)
            }
            if service.kind == .youdao {
                let fields = URLComponents(string: "https://local/?\(body)")?.queryItems ?? []
                let values = Dictionary(uniqueKeysWithValues: fields.map { ($0.name, $0.value ?? "") })
                let material = values["appKey"]! + "Hello" + values["salt"]! + values["curtime"]! + "s8b1-youdao-secret"
                let signature = SHA256.hash(data: Data(material.utf8)).map { String(format: "%02x", $0) }.joined()
                guard values["sign"] == signature, values["signType"] == "v3" else {
                    return .init(status: 500, body: Data(), redirect: nil, delay: 0)
                }
                return .init(status: 200, body: Data("{\"errorCode\":\"0\",\"translation\":[\"translated\"]}".utf8), redirect: nil, delay: 0)
            }
            if service.kind == .baidu {
                let fields = URLComponents(string: "https://local/?\(body)")?.queryItems ?? []
                let values = Dictionary(uniqueKeysWithValues: fields.map { ($0.name, $0.value ?? "") })
                let material = values["appid"]! + "Hello" + values["salt"]! + "s8b1-baidu-secret"
                let signature = Insecure.MD5.hash(data: Data(material.utf8)).map { String(format: "%02x", $0) }.joined()
                guard values["sign"] == signature else { return .init(status: 500, body: Data(), redirect: nil, delay: 0) }
                return .init(status: 200, body: Data("{\"trans_result\":[{\"dst\":\"translated\"}]}".utf8), redirect: nil, delay: 0)
            }
            if service.kind == .microsoft {
                guard request.value(forHTTPHeaderField: "Ocp-Apim-Subscription-Key") == "s8b1-azure-secret",
                      request.value(forHTTPHeaderField: "Ocp-Apim-Subscription-Region") == "westus",
                      body.contains("Hello") else { return .init(status: 500, body: Data(), redirect: nil, delay: 0) }
                return .init(status: 200, body: Data("[{\"translations\":[{\"text\":\"translated\"}]}]".utf8), redirect: nil, delay: 0)
            }
            if service.kind == .chatCompletions {
                guard request.value(forHTTPHeaderField: "X-Test-Key") == "s8b1-custom-secret",
                      body.contains("test-model") && body.contains("Hello") else { return .init(status: 500, body: Data(), redirect: nil, delay: 0) }
                return .init(status: 200, body: translatedJSON, redirect: nil, delay: 0)
            }
            guard request.value(forHTTPHeaderField: "X-Test-Key") == "s8b1-custom-secret",
                  request.value(forHTTPHeaderField: "X-Mode") == "offline", body.contains("Hello") else {
                return .init(status: 500, body: Data(), redirect: nil, delay: 0)
            }
            return .init(status: 200, body: Data("{\"translatedText\":\"translated\"}".utf8), redirect: nil, delay: 0)
        }
        let result = await TranslateClient.translate("Hello", service: service, source: "auto", target: "zh-CN")
        try requireAnnotation(result.code == .ok && result.text == "translated" && result.detectedSource == "en",
                              "offline request, signature and parse for \(service.kind): code=\(result.code) text=\(result.text) detected=\(result.detectedSource)")
        if service.kind == .index {
            let body = TranslateURLProtocol.lastBody
            try requireAnnotation(body.contains("enable_thinking") && body.contains("temperature") && body.contains("Index-Translate-2B"),
                                  "Index request payload: \(body)")
        }
    }

    TranslateURLProtocol.configure { _ in
        .init(status: 200, body: Data("{\"errorCode\":\"202\",\"msg\":\"invalid appKey\"}".utf8), redirect: nil, delay: 0)
    }
    let providerFailure = await TranslateClient.translate("Hello", service: youdao, source: "en", target: "zh-CN")
    try requireAnnotation(providerFailure.code == .status && providerFailure.retryServiceID == nil,
                          "provider-level status error without automatic forwarding")

    TranslateURLProtocol.configure { request in
        .init(status: 302, body: Data(), redirect: URL(string: "https://redirected.test/secret")!, delay: 0)
    }
    let redirectResult = await TranslateClient.translate("Hello", service: services[0], source: "en", target: "zh-CN")
    try requireAnnotation(redirectResult.code == .status && redirectResult.retryServiceID == TranslateServiceID.google &&
                          TranslateURLProtocol.lastRequest?.url?.host != "redirected.test",
                          "3xx rejected without following redirect: code=\(redirectResult.code) host=\(TranslateURLProtocol.lastRequest?.url?.host ?? "nil")")

    let googleLimit = await TranslateClient.translate(String(repeating: "a", count: 4_001), service: services[1], source: "en", target: "zh-CN")
    try requireAnnotation(googleLimit.code == .limit && googleLimit.retryServiceID == TranslateServiceID.index,
                          "Google UTF-16 request cap and Index retry")
    let customLimit = await TranslateClient.translate(String(repeating: "a", count: 16_001), service: services[0], source: "en", target: "zh-CN")
    try requireAnnotation(customLimit.code == .limit && customLimit.retryServiceID == nil,
                          "general UTF-16 request cap without fallback")

    TranslateURLProtocol.configure { _ in
        .init(status: 200, body: Data(repeating: 65, count: 2 * 1024 * 1024 + 1), redirect: nil, delay: 0)
    }
    let largeResult = await TranslateClient.translate("Hello", service: services[0], source: "en", target: "zh-CN")
    try requireAnnotation(largeResult.code == .limit, "response body limit")

    TranslateURLProtocol.configure { _ in .init(status: 200, body: translatedJSON, redirect: nil, delay: 0.4) }
    let pending = Task { await TranslateClient.translate("Hello", service: services[0], source: "en", target: "zh-CN") }
    try await Task.sleep(for: .milliseconds(20))
    pending.cancel()
    let cancelled = await pending.value
    try requireAnnotation(cancelled.code == .cancel, "translation cancellation")
    try await Task.sleep(for: .milliseconds(200))
    try requireAnnotation(TranslateClient.observedSession == nil, "URLSession released after finish")

    try requireAnnotation(TranslateKeychain.delete(serviceID: 19) && TranslateKeychain.load(serviceID: 19) == nil,
                          "suite-isolated Keychain delete")
    print("S8B1_SELF_TEST_OK: 7 protocol variants, signatures, parse, cancellation, 3xx, response cap, Keychain isolation")
}

@MainActor private func waitForTranslation(_ controller: TranslateWindowController) async throws {
    let deadline = ContinuousClock.now + .seconds(5)
    while controller.isTranslating {
        try requireAnnotation(.now < deadline, "translation UI completion")
        try await Task.sleep(for: .milliseconds(20))
    }
}

@MainActor func checkS8B2(suite: String) async throws {
    let oldProtocol = TranslateClient.testProtocolClass
    defer { TranslateClient.testProtocolClass = oldProtocol }
    TranslateClient.testProtocolClass = TranslateURLProtocol.self
    let config = AppConfig.shared
    let previousLanguage = config.lang
    let root = URL(fileURLWithPath: NSTemporaryDirectory()).appendingPathComponent("mica-s8b-tests", isDirectory: true)
        .appendingPathComponent("settings-\(suite)", isDirectory: true)
    try? FileManager.default.removeItem(at: root)
    defer {
        config.lang = previousLanguage
        try? FileManager.default.removeItem(at: root)
    }
    let store = TranslateStore(root: root)
    try requireAnnotation(TranslateKeychain.usesIsolatedMemory && store.preferences.defaultServiceID == 18,
                          "S8B2 isolated settings store and Keychain")

    let settings = TranslateSettingsView(store: store, onHotkeys: {})
    try settings.createService(kind: .httpJSON)
    let customID = store.preferences.services.first { $0.kind == .httpJSON }?.id
    try requireAnnotation(customID != nil && store.service(customID!)?.name == "HTTP JSON", "HTTP service creation")
    try store.saveKey("s8b2-secret", serviceID: customID!, clear: false)
    settings.selectService(customID!)
    try settings.saveCurrent()
    try requireAnnotation(store.hasSavedKey(serviceID: customID!), "blank key retains stored secret")
    try settings.duplicateCurrent()
    let copiedID = store.preferences.services.first { $0.id != customID! && TranslateServiceID.custom.contains($0.id) }?.id
    try requireAnnotation(copiedID != nil && !store.hasSavedKey(serviceID: copiedID!), "duplicate omits saved key")
    try store.saveKey("s8b2-delete-secret", serviceID: copiedID!, clear: false)
    settings.selectService(copiedID!)
    try settings.deleteCurrent()
    try requireAnnotation(store.service(copiedID!) == nil && !store.hasSavedKey(serviceID: copiedID!), "delete removes service and key")
    settings.selectService(18)
    try settings.setDefaultCurrent()
    try requireAnnotation(store.preferences.defaultServiceID == 18, "default service selection")

    TranslateURLProtocol.configure { request in
        .init(status: 200, body: Data("{\"translatedText\":\"你好\"}".utf8), redirect: nil, delay: 0)
    }
    settings.selectService(customID!)
    let tested = try await settings.testCurrent()
    try requireAnnotation(tested?.code == .ok && tested?.text == "你好" &&
                          TranslateURLProtocol.lastBody.contains("Hello, world!") &&
                          TranslateURLProtocol.lastBody.contains("en") && TranslateURLProtocol.lastBody.contains("zh-CN"),
                          "service test sends Hello, world! en to zh-CN")

    let controller = TranslateWindowController(store: store)
    defer { controller.close() }
    try requireAnnotation(controller.selectedServiceID == 18 && controller.serviceIDs == [18, 0, 19, 20, 21, customID!],
                          "service ordering and default selection")
    TranslateURLProtocol.configure { _ in
        .init(status: 200, body: Data("{\"choices\":[{\"message\":{\"content\":\"late result\"}}]}".utf8),
              redirect: nil, delay: 0.3)
    }
    controller.setOriginalText("first input")
    controller.setLanguage(source: "en", target: "zh-CN")
    controller.translateNow()
    try await Task.sleep(for: .milliseconds(25))
    controller.setOriginalText("edited input")
    try requireAnnotation(!controller.isTranslating && controller.resultText.isEmpty, "input edit cancels and clears")
    try await Task.sleep(for: .milliseconds(350))
    try requireAnnotation(controller.resultText.isEmpty, "cancelled result cannot overwrite edited input")

    controller.translateNow()
    try await Task.sleep(for: .milliseconds(25))
    controller.setLanguage(source: "ja", target: "en")
    try requireAnnotation(!controller.isTranslating && controller.resultText.isEmpty, "language edit cancels and clears")
    try await Task.sleep(for: .milliseconds(350))
    try requireAnnotation(controller.resultText.isEmpty, "cancelled result cannot overwrite changed languages")

    controller.setOriginalText("cancel button")
    TranslateURLProtocol.configure { _ in
        .init(status: 200, body: Data("{\"choices\":[{\"message\":{\"content\":\"late result\"}}]}".utf8),
              redirect: nil, delay: 0.3)
    }
    controller.translateNow()
    try await Task.sleep(for: .milliseconds(25))
    controller.cancelTranslation()
    try requireAnnotation(!controller.isTranslating && controller.resultText.isEmpty, "cancel button stops request")
    try await Task.sleep(for: .milliseconds(350))
    try requireAnnotation(controller.resultText.isEmpty, "cancelled request cannot restore a result")

    let requestCount = TranslateRequestCounter()
    TranslateURLProtocol.configure { request in
        requestCount.increment()
        if request.url?.host == "index-translate.bilibili.com" {
            return .init(status: 503, body: Data(), redirect: nil, delay: 0)
        }
        return .init(status: 200, body: Data("[[[\"translated\",\"Hello\"]]]".utf8), redirect: nil, delay: 0)
    }
    controller.setOriginalText("Hello")
    controller.setLanguage(source: "en", target: "zh-CN")
    controller.selectService(18)
    controller.translateNow()
    try await waitForTranslation(controller)
    let failedRequests = requestCount.value
    try requireAnnotation(failedRequests == 1 && controller.resultText.isEmpty &&
                          controller.selectedServiceID == 18 && controller.retryServiceID == 0,
                          "failed translation remains visible and offers explicit retry")
    controller.retryWithSuggestedService()
    try await waitForTranslation(controller)
    let retriedRequests = requestCount.value
    try requireAnnotation(retriedRequests == 2 && controller.selectedServiceID == 0 &&
                          controller.resultText == "translated", "one-click Index to Google retry")

    TranslateURLProtocol.configure { _ in
        .init(status: 200, body: Data("{\"choices\":[{\"message\":{\"content\":\"keyboard result\"}}]}".utf8),
              redirect: nil, delay: 0)
    }
    controller.setOriginalText("keyboard submit")
    controller.selectService(18)
    let commandReturn = qualityKey(controller.window!, kVK_Return, .command)
    try requireAnnotation(controller.window!.performKeyEquivalent(with: commandReturn) && controller.isTranslating,
                          "Command Return submits a translation")
    try await waitForTranslation(controller)
    try requireAnnotation(controller.resultText == "keyboard result", "Command Return result")

    try requireAnnotation([HotkeyAction.translate, .translateClipboard, .translateCapture].allSatisfy {
        config[$0] == "none"
    }, "translation hotkeys default to none")
    let delegate = AppDelegate()
    delegate.menuNeedsUpdate(delegate.statusMenu)
    for key in ["TR_TRANSLATE", "TR_CLIPBOARD", "TR_CAPTURE"] {
        guard let item = delegate.statusMenu.items.first(where: { $0.title == L10n.tr(key) }) else {
            throw AnnotationFailure(check: "translation menu entry \(key)")
        }
        try requireAnnotation(item.target === delegate && item.action != nil, "translation menu action \(key)")
    }

    let settingsWindow = SettingsWindowController()
    settingsWindow.translateStore = store
    defer { settingsWindow.close() }
    settingsWindow.present(.translate)
    let window = settingsWindow.window!
    for language in L10n.languages {
        config.lang = language
        settingsWindow.select(.translate)
        window.layoutIfNeeded()
        try checkSidebar(settingsWindow)
        guard let page = window.contentView as? TranslateSettingsView else {
            throw AnnotationFailure(check: "translate settings page \(language)")
        }
        func verifyBounds(_ view: NSView) throws {
            guard !view.isHidden else { return }
            if view !== page {
                try requireAnnotation(page.bounds.insetBy(dx: -1.5, dy: -1.5).contains(view.convert(view.bounds, to: page)),
                                      "translate page overflow \(language) \(type(of: view))")
            }
            if let field = view as? NSTextField, field.usesSingleLineMode || field.maximumNumberOfLines == 1 {
                let font = field.font ?? .systemFont(ofSize: 13)
                let needed = ceil((field.stringValue as NSString).size(withAttributes: [.font: font]).width)
                try requireAnnotation(field.bounds.width + 4 >= needed, "translate label clipped \(language) \(field.stringValue)")
            }
            if let button = view as? NSButton, !button.title.isEmpty {
                let font = button.font ?? .systemFont(ofSize: 13)
                let needed = ceil((button.title as NSString).size(withAttributes: [.font: font]).width)
                try requireAnnotation(button.bounds.width + 4 >= needed, "translate button clipped \(language) \(button.title)")
            }
            for child in view.subviews { try verifyBounds(child) }
        }
        try verifyBounds(page)
        try requireAnnotation(window.title == L10n.tr("TR_TRANSLATE") && settingsWindow.sidebar.numberOfRows == 10,
                              "localized translate tab \(language)")
        print("PASS 10 preference pages, translation controls fit \(language)")
    }
    try store.delete(18)
    try requireAnnotation(store.preferences.defaultServiceID == -1, "deleting selected default leaves no default")
    print("S8B2_SELF_TEST_OK: window cancellation, explicit retry, CRUD, Keychain isolation, 10 pages x 8 languages")
}
#endif
