#if MICA_SELF_TEST
import AppKit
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
#endif
