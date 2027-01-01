#if MICA_SELF_TEST
import AppKit
import Carbon
import CoreText
import CryptoKit
import Darwin
import Foundation
import MicaCore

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
    private static var pending = Set<ObjectIdentifier>()
    private(set) static var peak = 0
    private static var capturedBodies = [String]()
    static var bodies: [String] {
        lock.lock()
        defer { lock.unlock() }
        return capturedBodies
    }
    private let stateLock = NSLock()
    private var cancelled = false

    static func configure(_ next: @escaping (URLRequest) -> Reply) {
        lock.lock()
        capturedBodies.removeAll()
        peak = 0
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
        Self.capturedBodies.append(body)
        Self.pending.insert(ObjectIdentifier(self))
        Self.peak = max(Self.peak, Self.pending.count)
        let reply = Self.responder(request)
        Self.lock.unlock()
        let deliver = { [weak self] in
            guard let self else { return }
            self.endTracking()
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

    private func endTracking() {
        Self.lock.lock()
        Self.pending.remove(ObjectIdentifier(self))
        Self.lock.unlock()
    }

    override func stopLoading() {
        endTracking()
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

@MainActor private func checkTranslationLoopback(_ service: TranslateService) async throws {
    let listener = socket(AF_INET, SOCK_STREAM, 0)
    guard listener >= 0 else { throw AnnotationFailure(check: "open loopback socket") }
    defer { close(listener) }
    var address = sockaddr_in()
    address.sin_len = UInt8(MemoryLayout<sockaddr_in>.size)
    address.sin_family = sa_family_t(AF_INET)
    address.sin_addr.s_addr = inet_addr("127.0.0.1")
    var size = socklen_t(address.sin_len)
    let bound = withUnsafeMutablePointer(to: &address) { pointer in
        pointer.withMemoryRebound(to: sockaddr.self, capacity: 1) {
            Darwin.bind(listener, $0, size) == 0 && getsockname(listener, $0, &size) == 0
        }
    }
    guard bound, listen(listener, 4) == 0 else { throw AnnotationFailure(check: "listen on loopback") }
    let base = "http://127.0.0.1:\(UInt16(bigEndian: address.sin_port))"
    let server = Task.detached { () throws -> [String] in
        var paths = [String]()
        var pollState = pollfd(fd: listener, events: Int16(POLLIN), revents: 0)
        while paths.count < 6 && poll(&pollState, 1, 5000) > 0 {
            let socket = accept(listener, nil, nil)
            guard socket >= 0 else { throw AnnotationFailure(check: "accept loopback connection") }
            defer { close(socket) }
            var timeout = timeval(tv_sec: 3, tv_usec: 0)
            setsockopt(socket, SOL_SOCKET, SO_RCVTIMEO, &timeout, socklen_t(MemoryLayout<timeval>.size))
            var suppressPipeSignal: Int32 = 1
            setsockopt(socket, SOL_SOCKET, SO_NOSIGPIPE, &suppressPipeSignal, socklen_t(MemoryLayout<Int32>.size))
            var data = Data()
            var buffer = [UInt8](repeating: 0, count: 4096)
            while data.count < 8192 {
                let count = recv(socket, &buffer, buffer.count, 0)
                guard count > 0 else { break }
                data.append(contentsOf: buffer[..<count])
                if let header = data.range(of: Data("\r\n\r\n".utf8)) {
                    let fields = String(decoding: data[..<header.lowerBound], as: UTF8.self).lowercased()
                    let length = fields.components(separatedBy: "\r\n").first { $0.hasPrefix("content-length: ") }
                    if data.count - header.upperBound >= (Int(length?.dropFirst("content-length: ".count) ?? "") ?? 0) { break }
                }
            }
            let request = String(decoding: data, as: UTF8.self)
            guard let path = request.split(separator: " ").dropFirst().first else {
                throw AnnotationFailure(check: "loopback request line")
            }
            paths.append(String(path))
            let response: String
            switch path {
            case "/redirect":
                response = "307 Temporary Redirect\r\nLocation: \(base)/forbidden\r\nContent-Length: 0\r\n\r\n"
            case "/oversize":
                response = "200 OK\r\nContent-Length: 2097153\r\n\r\n"
            default:
                let payload = #"{"translatedText":"loopback result"}"#
                response = "200 OK\r\nContent-Type: application/json\r\nContent-Length: \(payload.utf8.count)\r\n\r\n\(payload)"
            }
            let reply = "HTTP/1.1 " + response.replacingOccurrences(of: "\r\n\r\n", with: "\r\nConnection: close\r\n\r\n")
            let sent = reply.withCString { send(socket, $0, reply.utf8.count, 0) }
            if sent != reply.utf8.count { throw AnnotationFailure(check: "loopback response") }
            if path == "/oversize" {
                let block = [UInt8](repeating: 65, count: 16_384)
                var remaining = 2 * 1024 * 1024 + 1
                while remaining > 0 {
                    let count = send(socket, block, min(remaining, block.count), 0)
                    if count <= 0 { break }
                    remaining -= count
                }
            }
            if path == "/translate" { break }
        }
        return paths
    }
    TranslateClient.testProtocolClass = nil
    defer { TranslateClient.testProtocolClass = TranslateURLProtocol.self }
    var results = [TranslateResult]()
    let paths = ["/redirect", "/oversize", "/translate"]
    for path in paths {
        var custom = service
        custom.endpoint = base + path
        custom.authHeader = ""
        results.append(await TranslateClient.translate("Hello", service: custom, source: "en", target: "zh-CN"))
    }
    let received = try await server.value
    let codes = results.map(\.code)
    try requireAnnotation(received == paths && codes == [.status, .limit, .ok] && results.last?.text == "loopback result",
                          "HTTP loopback received \(received), codes \(codes)")
    print("PASS loopback HTTP 307, Content-Length, POST received=\(received) codes=\(codes.map(\.rawValue))")
}

@MainActor func checkS8B1(suite: String) async throws {
    let oldProtocol = TranslateClient.testProtocolClass
    defer { TranslateClient.testProtocolClass = oldProtocol }
    TranslateClient.testProtocolClass = TranslateURLProtocol.self
    var sessions = [WeakUpdateSession]()
    var ephemeral = true
    TranslateClient.observeSession = { session in
        let config = session.configuration
        ephemeral = ephemeral && config.urlCache == nil && config.httpCookieStorage == nil &&
            config.urlCredentialStorage == nil && !config.httpShouldSetCookies &&
            config.requestCachePolicy == .reloadIgnoringLocalCacheData
        sessions.append(WeakUpdateSession(session))
    }
    defer {
        TranslateClient.observeSession = nil
        for id in [1, 2, 19, 20, 21] { _ = TranslateKeychain.delete(serviceID: id) }
    }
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
    defer { try? FileManager.default.removeItem(at: TranslateConfig.directory) }
    let store = TranslateStore()
    try store.setDefault(serviceID: 18, source: "auto", target: "zh-CN")
    let storePath = TranslateConfig.directory.appendingPathComponent("translate.json")
    try requireAnnotation(storePath.deletingLastPathComponent().deletingLastPathComponent().standardizedFileURL.path ==
                          FileManager.default.temporaryDirectory.standardizedFileURL.path, "isolated translation store")
    let storedText = String(data: try Data(contentsOf: storePath), encoding: .utf8) ?? ""
    try requireAnnotation(!storedText.contains("s8b1-") && !storedText.contains("secret"), "no secret in translation JSON")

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
    let builtInIDs = [18, 0, 19, 20, 21]
    for id in builtInIDs {
        do {
            try store.delete(id)
            throw AnnotationFailure(check: "store deleted built-in service \(id)")
        } catch let error as TranslateErrorCode {
            try requireAnnotation(error == .config && store.service(id) != nil,
                                  "store preserves built-in service \(id)")
        }
    }
    var customDeleteService = customHTTP
    customDeleteService.id = 3
    customDeleteService.name = "Custom delete"
    try store.save(customDeleteService, key: "", clear: true)
    try store.setDefault(serviceID: customDeleteService.id, source: "auto", target: "zh-CN")
    try store.delete(customDeleteService.id)
    try requireAnnotation(store.preferences.defaultServiceID == -1 &&
                          builtInIDs.allSatisfy { store.service($0) != nil } &&
                          store.service(0)?.kind == .google && store.service(18)?.kind == .index,
                          "deleting default custom service preserves built-ins and selects no fallback")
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
            let payload = try JSONSerialization.jsonObject(with: Data(TranslateURLProtocol.lastBody.utf8)) as! [String: Any]
            let kwargs = payload["chat_template_kwargs"] as? [String: Bool]
            try requireAnnotation(kwargs?["enable_thinking"] == false && payload["temperature"] as? Int == 0 &&
                                  payload["model"] as? String == "Index-Translate-2B" && payload["stream"] as? Bool == false,
                                  "Index model, deterministic decoding and disabled thinking")
        }
        print("PASS offline service id=\(service.id) kind=\(service.kind) code=\(result.code.rawValue)")
    }

    TranslateURLProtocol.configure { _ in
        .init(status: 200, body: Data(#"{"errorCode":"0","translation":["one","two"]}"#.utf8), redirect: nil, delay: 0)
    }
    let longInput = "123456789🌍" + "abc+" + "😀987654321"
    let signed = await TranslateClient.translate(longInput, service: youdao, source: "zh-CN", target: "zh-TW")
    let fields = URLComponents(string: "https://local/?" + TranslateURLProtocol.lastBody)!.queryItems!
    let values = Dictionary(uniqueKeysWithValues: fields.map { ($0.name, $0.value!) })
    let material = "app-key123456789🌍24😀987654321" + values["salt"]! + values["curtime"]! + "s8b1-youdao-secret"
    let signature = SHA256.hash(data: Data(material.utf8)).map { String(format: "%02x", $0) }.joined()
    try requireAnnotation(values["sign"] == signature && values["q"] == longInput &&
                          values["from"] == "zh-CHS" && values["to"] == "zh-CHT" &&
                          TranslateURLProtocol.lastBody.contains("%2B") && signed.text == "one\ntwo",
                          "Youdao V3 counts Unicode scalars and encodes literal plus")
    TranslateURLProtocol.configure { _ in
        .init(status: 200, body: Data(#"{"trans_result":[{"dst":"first"},{"dst":"second"}]}"#.utf8), redirect: nil, delay: 0)
    }
    let multi = await TranslateClient.translate("Hello", service: baidu, source: "en", target: "ja")
    let tooLong = await TranslateClient.translate(String(repeating: "界", count: 2_001), service: baidu, source: "en", target: "ja")
    try requireAnnotation(multi.text == "first\nsecond" && TranslateURLProtocol.lastBody.contains("to=jp") &&
                          tooLong.code == .limit && TranslateURLProtocol.bodies.count == 1, "Baidu multiline and 6000-byte limit")

    var baseChat = customChat
    baseChat.authHeader = "Authorization"
    baseChat.endpoint = "https://chat.test/v1/"
    baseChat.optionsJSON = #"{"path":"/chat/completions?api-version=example","prompt":"${source} to ${target}"}"#
    TranslateURLProtocol.configure { _ in .init(status: 200, body: translatedJSON, redirect: nil, delay: 0) }
    let flipped = await TranslateClient.translate("中文翻译", service: baseChat, source: "auto", target: "zh-CN")
    try requireAnnotation(flipped.code == .ok && flipped.effectiveSource == "zh-CN" && flipped.effectiveTarget == "en" &&
                          TranslateURLProtocol.lastRequest?.url?.absoluteString == "https://chat.test/v1/chat/completions?api-version=example" &&
                          TranslateURLProtocol.lastRequest?.value(forHTTPHeaderField: "Authorization") == "Bearer s8b1-custom-secret" &&
                          TranslateURLProtocol.lastBody.contains("zh-CN to en"), "language flip, path and Bearer")
    var mapped = customHTTP
    mapped.optionsJSON = #"{"body":{"q":"${text}","lang":"${target}"},"languages":{"zh-CN":"zh"},"result":"/data/a~1b~0/0","error":"/error"}"#
    TranslateURLProtocol.configure { _ in
        .init(status: 200, body: Data(#"{"data":{"a/b~":["mapped"]}}"#.utf8), redirect: nil, delay: 0)
    }
    let escaped = "quote \" + \n and \\ 中文 🌍"
    let decoded = await TranslateClient.translate(escaped, service: mapped, source: "en", target: "zh-CN")
    let sent = try JSONDecoder().decode([String: String].self, from: Data(TranslateURLProtocol.lastBody.utf8))
    try requireAnnotation(decoded.text == "mapped" && sent == ["q": escaped, "lang": "zh"],
                          "JSON template escaping, language map and RFC 6901 escaped array pointer")
    TranslateURLProtocol.configure { _ in
        .init(status: 200, body: Data(#"{"error":"do not echo","data":{"a/b~":["invalid"]}}"#.utf8), redirect: nil, delay: 0)
    }
    let remoteError = await TranslateClient.translate("Hello", service: mapped, source: "en", target: "zh-CN")
    try requireAnnotation(remoteError.code == .status && remoteError.text.isEmpty && remoteError.retryServiceID == nil,
                          "custom error path hides provider body")
    for options in [#"{"headers":{"Host":"forbidden"}}"#, #"{"headers":{"X-Mode":"line\r\nbreak"}}"#,
                    #"{"headers":{"Authorization":"hidden"}}"#, #"{"body":{"api_key":"hidden"}}"#,
                    #"{"secret":"hidden"}"#, #"{"prompt":"${unknown}"}"#] {
        var invalid = baseChat
        invalid.optionsJSON = options
        try requireAnnotation(!TranslateClient.validSettings(invalid), "reject unsafe options")
    }
    baseChat.endpoint = "https://chat.test/v1/?access_token=hidden"
    try requireAnnotation(!TranslateClient.validSettings(baseChat), "reject query credentials")

    TranslateURLProtocol.configure { _ in
        let messages = (try! JSONSerialization.jsonObject(with: Data(TranslateURLProtocol.lastBody.utf8)) as! [String: Any])["messages"] as! [[String: String]]
        let value = messages[1]["content"]!
        let data = try! JSONSerialization.data(withJSONObject: ["choices": [["message": ["content": value]]]])
        return .init(status: 200, body: data, redirect: nil, delay: value == "first" ? 0.15 : 0.04)
    }
    let ordered = ["first", "second", "third", "last"]
    let outputs = try await TranslateClient.translateParagraphs(ordered, service: services[0], source: "en", target: "zh-CN")
    try requireAnnotation(outputs == ordered && TranslateURLProtocol.peak == 2, "Index two concurrent, ordered results")
    print("PASS Index picture requests=\(outputs.count) peak=\(TranslateURLProtocol.peak) preserved order")
    TranslateURLProtocol.configure { _ in
        let texts = try! JSONDecoder().decode([[String: String]].self, from: Data(TranslateURLProtocol.lastBody.utf8))
        let data = try! JSONSerialization.data(withJSONObject: texts.map { ["translations": [["text": $0["Text"]!]]] })
        return .init(status: 200, body: data, redirect: nil, delay: 0)
    }
    let texts = (0..<26).map { String($0) } + [String(repeating: "a", count: 4_998), "z"]
    let batch = try await TranslateClient.translateParagraphs(texts, service: azure, source: "en", target: "zh-CN")
    let batches = try TranslateURLProtocol.bodies.map {
        try JSONDecoder().decode([[String: String]].self, from: Data($0.utf8)).map { $0["Text"]! }
    }
    let counts = batches.map(\.count)
    let sizes = batches.map { $0.joined().utf16.count }
    try requireAnnotation(batch == texts && counts == [25, 2, 1] && sizes[1] == 5_000 &&
                          TranslateURLProtocol.lastRequest?.url?.query?.contains("to=zh-Hans") == true,
                          "Azure 25 paragraphs and 5000 units, preserved order")
    print("PASS Azure batches=\(counts) UTF16=\(sizes) preserved order")
    TranslateURLProtocol.configure { _ in .init(status: 200, body: Data("{}".utf8), redirect: nil, delay: 0) }
    let malformed = await TranslateClient.translate("Hello", service: services[1], source: "en", target: "zh-CN")
    try requireAnnotation(malformed.code == .json && malformed.retryServiceID == 18 &&
                          TranslateURLProtocol.bodies.count == 1, "Google JSON failure only offers Index")
    let empty = await TranslateClient.translate(" ", service: services[1], source: "auto", target: "en")
    try requireAnnotation(empty.code == .empty && TranslateURLProtocol.bodies.count == 1, "blank input sends nothing")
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
                          TranslateURLProtocol.bodies.count == 1 && TranslateURLProtocol.lastRequest?.url?.host == "index-translate.bilibili.com",
                          "3xx rejected without following redirect: code=\(redirectResult.code) host=\(TranslateURLProtocol.lastRequest?.url?.host ?? "nil")")

    print("PASS URLProtocol wasRedirectedTo status=\(redirectResult.code) original requests=\(TranslateURLProtocol.bodies.count)")
    try await checkTranslationLoopback(customHTTP)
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
    let invalidated = sessions.filter { $0.value?.delegate == nil }.count
    try requireAnnotation(invalidated == sessions.count && ephemeral, "sessions invalidated \(invalidated)/\(sessions.count)")
    let started = ContinuousClock.now
    while sessions.contains(where: { $0.value != nil }) && started.duration(to: .now) < .seconds(30) {
        try await Task.sleep(for: .milliseconds(200))
    }
    let released = sessions.filter { $0.value == nil }.count
    try requireAnnotation(sessions.count >= 7 && released == sessions.count,
                          "ephemeral sessions released after finish \(released)/\(sessions.count)")
    print("PASS ephemeral sessions invalidated=\(invalidated) released=\(released)/\(sessions.count) wait=\(started.duration(to: .now)) cache/cookies/credentials disabled")

    try requireAnnotation(TranslateKeychain.delete(serviceID: 19) && TranslateKeychain.load(serviceID: 19) == nil,
                          "suite-isolated Keychain delete")
    print("PASS S8B1 7 protocol variants, signatures, parse, cancellation, 3xx, response cap, Keychain isolation")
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
    let oldObserveSession = TranslateClient.observeSession
    var settingsSessions = [WeakUpdateSession]()
    TranslateClient.observeSession = { settingsSessions.append(WeakUpdateSession($0)) }
    defer { TranslateClient.testProtocolClass = oldProtocol }
    defer { TranslateClient.observeSession = oldObserveSession }
    TranslateClient.testProtocolClass = TranslateURLProtocol.self
    let config = AppConfig.shared
    let previousLanguage = config.lang
    let root = FileManager.default.temporaryDirectory.appendingPathComponent(UUID().uuidString)
    defer {
        config.lang = previousLanguage
        _ = TranslateKeychain.delete(serviceID: 1)
        try? FileManager.default.removeItem(at: root)
    }
    let store = TranslateStore(root: root)
    try requireAnnotation(TranslateKeychain.usesIsolatedMemory && store.preferences.defaultServiceID == 18,
                          "S8B2 isolated settings store and Keychain")

    let settings = TranslateSettingsView(store: store, onHotkeys: {})
    try settings.createService(kind: .httpJSON)
    let customID = store.preferences.services.first { $0.kind == .httpJSON }?.id
    try requireAnnotation(customID != nil && store.service(customID!)?.name == "HTTP JSON", "HTTP service creation")
    for id in [18, 0, 19, 20, 21] {
        settings.selectService(id)
        try requireAnnotation(!settings.s8bDeleteEnabled, "UI disables deletion of built-in service \(id)")
        do {
            try store.delete(id)
            throw AnnotationFailure(check: "store deleted built-in service \(id)")
        } catch let error as TranslateErrorCode {
            try requireAnnotation(error == .config && store.service(id) != nil,
                                  "store preserves built-in service \(id)")
        }
    }
    settings.selectService(customID!)
    try requireAnnotation(settings.s8bDeleteEnabled, "UI enables deletion of custom service")
    guard let auth = settings.focusControls.compactMap({ $0 as? NSPopUpButton }).first(where: { $0.itemTitles.contains("Bearer") }) else {
        throw AnnotationFailure(check: "custom service authentication picker")
    }
    try requireAnnotation(!settings.keyField.isEnabled, "no-auth service does not request key")
    auth.selectItem(at: 2)
    try requireAnnotation(auth.sendAction(auth.action, to: auth.target) && settings.keyField.isEnabled, "API key header enables secret")
    settings.keyField.stringValue = "s8b2-secret"
    try settings.saveCurrent()
    try requireAnnotation(settings.keyField.stringValue.isEmpty && store.hasSavedKey(serviceID: customID!), "save never refills key")
    try settings.saveCurrent()
    try requireAnnotation(store.hasSavedKey(serviceID: customID!), "blank key retains stored secret")
    settings.clearKey.state = .on
    try settings.saveCurrent()
    try requireAnnotation(!store.hasSavedKey(serviceID: customID!) && settings.clearKey.state == .off, "checked clear erases key")
    settings.keyField.stringValue = "s8b2-secret"
    try settings.saveCurrent()
    let savedJSON = try Data(contentsOf: root.appendingPathComponent("translate.json"))
    let domain = config.defaults.persistentDomain(forName: suite) ?? [:]
    try requireAnnotation(!String(decoding: savedJSON, as: UTF8.self).contains("s8b2-secret") &&
                          !String(describing: domain).contains("s8b2-secret"), "credentials absent from JSON and preferences")
    try settings.duplicateCurrent()
    let copiedID = store.preferences.services.first { $0.id != customID! && TranslateServiceID.custom.contains($0.id) }?.id
    try requireAnnotation(copiedID != nil && !store.hasSavedKey(serviceID: copiedID!), "duplicate omits saved key")
    try store.save(store.service(copiedID!)!, key: "s8b2-delete-secret")
    settings.selectService(copiedID!)
    try settings.setDefaultCurrent()
    try settings.deleteCurrent()
    try requireAnnotation(store.service(copiedID!) == nil && !store.hasSavedKey(serviceID: copiedID!) &&
                          store.preferences.defaultServiceID == -1 &&
                          [18, 0, 19, 20, 21].allSatisfy { store.service($0) != nil },
                          "delete default custom service removes its key and does not select a built-in")
    settings.selectService(18)
    try settings.setDefaultCurrent()
    try requireAnnotation(store.preferences.defaultServiceID == 18, "default service selection")

    TranslateURLProtocol.configure { request in
        .init(status: 200, body: Data("{\"translatedText\":\"你好\"}".utf8), redirect: nil, delay: 0)
    }
    settings.selectService(customID!)
    let tested = try await settings.testCurrent()
    try requireAnnotation(tested?.code == .ok && tested?.text == "你好" &&
                          TranslateURLProtocol.lastRequest?.value(forHTTPHeaderField: "X-API-Key") == "s8b2-secret" &&
                          TranslateURLProtocol.lastBody.contains("Hello, world!") &&
                          TranslateURLProtocol.lastBody.contains("en") && TranslateURLProtocol.lastBody.contains("zh-CN"),
                          "service test sends Hello, world! en to zh-CN")
    auth.selectItem(at: 1)
    auth.sendAction(auth.action, to: auth.target)
    try settings.saveCurrent()
    let bearerTest = try await settings.testCurrent()
    try requireAnnotation(bearerTest?.code == .ok &&
                          TranslateURLProtocol.lastRequest?.value(forHTTPHeaderField: "Authorization") == "Bearer s8b2-secret",
                          "changed authentication retains key without refilling text field")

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
    guard let menuCaptureIndex = delegate.statusMenu.items.firstIndex(where: {
        $0.title == L10n.tr("TR_CAPTURE")
    }) else { throw AnnotationFailure(check: "capture translation menu item") }
    let menuCapture = delegate.statusMenu.items[menuCaptureIndex]
    try requireAnnotation(menuCapture.action == AppDelegate.s8bMenuCaptureSelector &&
                          (menuCapture.representedObject as? HotkeyAction) == .translateCapture,
                          "screenshot translation menu uses delayed capture dispatch")
    var dispatchedAction: HotkeyAction?
    var dispatchedAfter: Duration?
    let menuStarted = ContinuousClock.now
    delegate.s8bMenuCaptureObserver = { action, _ in
        dispatchedAction = action
        dispatchedAfter = menuStarted.duration(to: .now)
    }
    delegate.statusMenu.performActionForItem(at: menuCaptureIndex)
    try await Task.sleep(for: .milliseconds(100))
    try requireAnnotation(dispatchedAction == nil, "screenshot translation menu waits for menu dismissal")
    try await Task.sleep(for: .milliseconds(140))
    try requireAnnotation(dispatchedAction == .translateCapture &&
                          dispatchedAfter.map { $0 >= .milliseconds(180) } == true,
                          "screenshot translation menu dispatches after 180 ms")

    let board = NSPasteboard.withUniqueName()
    defer {
        board.releaseGlobally()
        delegate.translateWindow?.close()
        delegate.s8bMenuCaptureObserver = nil
        NSStatusBar.system.removeStatusItem(delegate.item)
    }
    board.setString("snapshot only", forType: .string)
    let initialChange = board.changeCount
    TranslateURLProtocol.configure { _ in
        .init(status: 200, body: Data(#"{"choices":[{"message":{"content":"clipboard translation"}}]}"#.utf8),
              redirect: nil, delay: 0.07)
    }
    delegate.translateClipboardText(from: board)
    guard let clipboardWindow = delegate.translateWindow else { throw AnnotationFailure(check: "clipboard window") }
    try requireAnnotation(clipboardWindow.isTranslating && board.changeCount == initialChange, "clipboard submit without write")
    board.clearContents()
    board.setString("subsequent copy", forType: .string)
    let followingChange = board.changeCount
    try await waitForTranslation(clipboardWindow)
    try requireAnnotation(TranslateURLProtocol.bodies.count == 1 && TranslateURLProtocol.lastBody.contains("snapshot only") &&
                          clipboardWindow.resultText == "clipboard translation" && board.changeCount == followingChange &&
                          board.string(forType: .string) == "subsequent copy", "one read, no monitoring or write back")
    board.clearContents()
    delegate.translateClipboardText(from: board)
    try requireAnnotation(TranslateURLProtocol.bodies.count == 1 && !clipboardWindow.isTranslating &&
                          clipboardWindow.resultText.isEmpty, "empty clipboard sends nothing")
    print("PASS clipboard initial snapshot only, requests=\(TranslateURLProtocol.bodies.count) subsequent copy unchanged")
    let settingsWindow = SettingsWindowController()
    settingsWindow.translateStore = store
    defer { settingsWindow.close() }
    settingsWindow.present(.translate)
    let window = settingsWindow.window!
    var issues = [String]()
    for language in L10n.languages {
        config.lang = language
        let localized = TranslateWindowController(store: store)
        defer { localized.close() }
        let translationWindow = localized.window!
        translationWindow.setContentSize(translationWindow.contentMinSize)
        translationWindow.layoutIfNeeded()
        guard let content = translationWindow.contentView,
              let stack = content.subviews.first as? NSStackView,
              let columns = stack.arrangedSubviews.compactMap({ $0 as? NSStackView }).first(where: {
                  $0.arrangedSubviews.allSatisfy { $0 is NSStackView }
              }) else { throw AnnotationFailure(check: "translation window columns") }
        checkS7LocalizedView(content, path: "\(language)/text-window", issues: &issues)
        let textFrames = columns.arrangedSubviews.compactMap { ($0 as? NSStackView)?.arrangedSubviews.last as? NSScrollView }.map(\.frame)
        try requireAnnotation(textFrames.count == 2 && textFrames.allSatisfy { $0.width >= 250 && $0.height >= 160 },
                              "text window \(language) editors \(textFrames)")
        for tab in SettingsWindowController.Tab.allCases {
            settingsWindow.select(tab)
            window.layoutIfNeeded()
            try checkSidebar(settingsWindow)
            guard let page = window.contentView as? SettingsPage else {
                throw AnnotationFailure(check: "settings page \(language) \(tab)")
            }
            checkS7LocalizedView(page, path: "\(language)/\(tab)", issues: &issues)
            try requireAnnotation(window.title == tab.label, "localized settings tab \(language) \(tab)")
            if let translation = page as? TranslateSettingsView {
                let focus = Set(translation.focusControls.map(ObjectIdentifier.init))
                for service in store.preferences.services {
                    translation.selectService(service.id)
                    window.layoutIfNeeded()
                    checkS7LocalizedView(page, path: "\(language)/translate/\(service.id)", issues: &issues)
                    for control in translation.focusControls where control.canBecomeKeyView {
                        try requireAnnotation(focus.contains(ObjectIdentifier(control)), "dynamic service focus \(service.id)")
                    }
                }
            }
        }
        print("LAYOUT language=\(language) pages=\(SettingsWindowController.Tab.allCases.count) cumulative issues=\(issues.count)")
    }
    for issue in issues { print("LAYOUT ISSUE \(issue)") }
    try requireAnnotation(issues.isEmpty, "settings localization issues=\(issues.count)")
    settingsWindow.select(.translate)
    guard let cancellationView = window.contentView as? TranslateSettingsView else {
        throw AnnotationFailure(check: "settings test-service page")
    }
    let testButton = cancellationView.s8bTestButton
    cancellationView.selectService(customID!)
    TranslateURLProtocol.configure { _ in
        .init(status: 200, body: Data("{\"choices\":[{\"message\":{\"content\":\"too late\"}}]}".utf8),
              redirect: nil, delay: 5)
    }
    var sessionStart = settingsSessions.count
    testButton.performClick(nil)
    try await waitForText("settings service test request") {
        settingsSessions.count > sessionStart && !TranslateURLProtocol.bodies.isEmpty
    }
    guard let switchedSession = settingsSessions.last else {
        throw AnnotationFailure(check: "missing settings test URLSession")
    }
    cancellationView.selectService(0)
    let switchedStatus = cancellationView.s8bStatusText
    try requireAnnotation(!cancellationView.s8bTestRunning && cancellationView.s8bTestEnabled &&
                          switchedStatus == L10n.tr("TR_READY"),
                          "service switch cancels old test and enables new service")
    try await waitForText("switched settings test session release") { switchedSession.value == nil }
    try await Task.sleep(for: .milliseconds(200))
    try requireAnnotation(cancellationView.s8bStatusText == switchedStatus &&
                          TranslateURLProtocol.bodies.count == 1,
                          "cancelled service test cannot overwrite new service status")

    cancellationView.selectService(customID!)
    TranslateURLProtocol.configure { _ in
        .init(status: 200, body: Data("{\"choices\":[{\"message\":{\"content\":\"too late\"}}]}".utf8),
              redirect: nil, delay: 5)
    }
    sessionStart = settingsSessions.count
    testButton.performClick(nil)
    try await waitForText("closing settings test request") {
        settingsSessions.count > sessionStart && !TranslateURLProtocol.bodies.isEmpty
    }
    guard let closedSession = settingsSessions.last else {
        throw AnnotationFailure(check: "missing closing settings URLSession")
    }
    settingsWindow.close()
    let closedStatus = cancellationView.s8bStatusText
    try requireAnnotation(!cancellationView.s8bTestRunning, "closing settings window cancels test task")
    try await waitForText("closed settings test session release") { closedSession.value == nil }
    try await Task.sleep(for: .milliseconds(200))
    try requireAnnotation(cancellationView.s8bStatusText == closedStatus &&
                          TranslateURLProtocol.bodies.count == 1,
                          "closed settings test cannot update stale status")
    print("PASS settings test cancels on service switch and close, URLSession releases, stale callbacks ignored")

    settings.selectService(customID!)
    try settings.setDefaultCurrent()
    try settings.deleteCurrent()
    let reopened = TranslateStore(root: root)
    let noDefault = TranslateWindowController(store: reopened)
    defer { noDefault.close() }
    noDefault.setOriginalText("do not send")
    noDefault.translateNow()
    try requireAnnotation(reopened.preferences.defaultServiceID == -1 && noDefault.selectedServiceID == nil &&
                          !noDefault.isTranslating && noDefault.serviceIDs.contains(0) &&
                          noDefault.serviceIDs.contains(18) &&
                          TranslateURLProtocol.bodies.count == 1, "deletion persists and no Google fallback")
    print("PASS service CRUD, blank/clear/deleted credentials, copy omits key, config reload default=\(reopened.preferences.defaultServiceID)")
    print("PASS S8B2 window cancellation, explicit retry, CRUD, Keychain isolation, 11 pages x 8 languages")
}

private struct S8BVisionSample {
    var image: CGImage
    var expected: String
    var groups: [[CGPoint]]
}

private func makeS8BVisionSample(language: String, scenario: String) throws -> S8BVisionSample {
    let width = 1800
    let height = 1200
    guard let space = CGColorSpace(name: CGColorSpace.displayP3),
          let context = CGContext(data: nil, width: width, height: height, bitsPerComponent: 8,
                                  bytesPerRow: width * 4, space: space,
                                  bitmapInfo: CGImageAlphaInfo.premultipliedLast.rawValue |
                                    CGBitmapInfo.byteOrder32Big.rawValue) else {
        throw AnnotationFailure(check: "Vision sample bitmap \(language) \(scenario)")
    }
    context.setFillColor(CGColor(gray: 0.96, alpha: 1))
    context.fill(CGRect(x: 0, y: 0, width: CGFloat(width), height: CGFloat(height)))
    context.translateBy(x: 0, y: CGFloat(height))
    context.scaleBy(x: 1, y: -1)
    context.textMatrix = CGAffineTransform(scaleX: 1, y: -1)
    let fontName = language == "en" ? "Helvetica Neue" : language == "ja" ? "Hiragino Sans" : "PingFang SC"
    var groups = [[CGPoint]]()
    func draw(_ text: String, x: CGFloat, y: CGFloat, size: CGFloat = 34, angle: CGFloat = 0, group: Int? = nil) {
        let font = CTFontCreateWithName(fontName as CFString, size, nil)
        let attributed = NSAttributedString(string: text, attributes: [
            NSAttributedString.Key(kCTFontAttributeName as String): font,
            NSAttributedString.Key(kCTForegroundColorAttributeName as String): CGColor(gray: 0.08, alpha: 1)
        ])
        let line = CTLineCreateWithAttributedString(attributed)
        let bounds = CTLineGetBoundsWithOptions(line, .useGlyphPathBounds)
        if !bounds.isEmpty {
            let point = CGPoint(x: bounds.midX, y: -bounds.midY)
                .applying(CGAffineTransform(translationX: x, y: y).rotated(by: -angle))
            let index = group ?? groups.count
            if index == groups.count { groups.append([]) }
            groups[index].append(point)
        }
        context.saveGState()
        context.translateBy(x: x, y: y)
        context.rotate(by: -angle)
        context.textPosition = .zero
        CTLineDraw(line, context)
        context.restoreGState()
    }
    func cells(_ values: [String]) -> String { values.joined(separator: "") }
    let expected: String
    switch scenario {
    case "horizontal":
        let rows = language == "en"
            ? ["Mica preserves each paragraph.", "Geometry keeps lines in order.", "Wide color remains in the image."]
            : language == "ja"
                ? ["段落をそのまま保ちます。", "行の順序を維持します。", "画像の色域を保ちます。"]
                : ["保留每个原有段落。", "保持文字行的顺序。", "保留图片色域数据。"]
        for (index, row) in rows.enumerated() { draw(row, x: 130, y: CGFloat(180 + index * 180)) }
        expected = cells(rows)
    case "vertical":
        let value = language == "en" ? "VERTICAL TEXT TOP TO BOTTOM" : language == "ja"
            ? "縦書きの文字は上から下へ読みます" : "竖排文字保持从上到下的阅读顺序"
        for (index, character) in value.enumerated() {
            draw(String(character), x: 820, y: CGFloat(100 + index * (language == "en" ? 39 : 48)),
                 size: language == "en" ? 26 : 34, group: 0)
        }
        expected = value
    case "slanted":
        let rows = language == "en"
            ? ["Slanted baseline stays readable.", "Text follows the source angle."]
            : language == "ja"
                ? ["斜めの文字も読み取れます。", "元の角度に沿って並びます。"]
                : ["斜排文字仍然清晰。", "译文保留文字方向。"]
        for (index, row) in rows.enumerated() { draw(row, x: 130, y: CGFloat(260 + index * 230), angle: .pi / 14) }
        expected = cells(rows)
    case "table":
        let rows = language == "en"
            ? [["Name", "Value"], ["Mica", "42"], ["Status", "Ready"]]
            : language == "ja"
                ? [["項目", "値"], ["Mica", "42"], ["状態", "準備完了"]]
                : [["项目", "数值"], ["Mica", "42"], ["状态", "就绪"]]
        context.setStrokeColor(CGColor(gray: 0.48, alpha: 1))
        context.setLineWidth(2)
        for row in 0...rows.count {
            let y = CGFloat(170 + row * 96)
            context.move(to: CGPoint(x: 100, y: y))
            context.addLine(to: CGPoint(x: 1500, y: y))
        }
        context.strokePath()
        for (rowIndex, row) in rows.enumerated() {
            draw(row[0], x: 150, y: CGFloat(230 + rowIndex * 96))
            draw(row[1], x: 850, y: CGFloat(230 + rowIndex * 96))
        }
        expected = rows.flatMap { $0 }.joined()
    case "double-column":
        let left = language == "en"
            ? ["Left column", "First paragraph", "continues here"]
            : language == "ja"
                ? ["左の段", "最初の文章", "続きの行です"]
                : ["左侧栏", "第一段文字", "接下来的行"]
        let right = language == "en"
            ? ["Right column", "Second paragraph", "ends over here"]
            : language == "ja"
                ? ["右の段", "二番目の文", "こちらで終わります"]
                : ["右侧栏", "第二段文字", "在此结束"]
        for index in left.indices {
            draw(left[index], x: 100, y: CGFloat(240 + index * 92), group: 0)
            draw(right[index], x: 1040, y: CGFloat(240 + index * 92), group: 1)
        }
        expected = left.indices.map { left[$0] + right[$0] }.joined()
    default:
        let messages = language == "en"
            ? [("Alice", "Can you review the draft?"), ("Bob", "Yes, I will check it today.")]
            : language == "ja"
                ? [("Aki", "原稿を確認できますか？"), ("Ren", "はい、今日確認します。")]
                : [("小林", "可以帮忙看一下草稿吗？"), ("林", "可以，我今天会检查。")]
        for (index, message) in messages.enumerated() {
            let rect = CGRect(x: index == 0 ? 90 : 740, y: CGFloat(180 + index * 230),
                              width: 920, height: 130)
            context.setFillColor(CGColor(red: index == 0 ? 0.82 : 0.72, green: 0.88, blue: 0.96, alpha: 1))
            context.fill(rect)
            draw(message.0 + ": " + message.1, x: rect.minX + 24, y: rect.minY + 78, size: 30)
        }
        expected = messages.map { $0.0 + $0.1 }.joined()
    }
    guard let image = context.makeImage() else { throw AnnotationFailure(check: "Vision sample image \(language) \(scenario)") }
    return S8BVisionSample(image: image, expected: expected, groups: groups)
}

private func normalizedVisionScalars(_ text: String) -> [UInt32] {
    Array(text.lowercased().unicodeScalars.filter { CharacterSet.alphanumerics.contains($0) }.map(\.value))
}

private func visionEditDistance(_ expected: [UInt32], _ actual: [UInt32]) -> Int {
    var previous = Array(0...actual.count)
    for (row, left) in expected.enumerated() {
        var current = [row + 1]
        for (column, right) in actual.enumerated() {
            current.append(min(current[column] + 1, previous[column + 1] + 1,
                               previous[column] + (left == right ? 0 : 1)))
        }
        previous = current
    }
    return previous.last!
}

@MainActor private func waitForPictureTranslation(_ card: TranslatePictureCardController) async throws {
    let deadline = ContinuousClock.now + .seconds(8)
    while card.isTranslating {
        try requireAnnotation(ContinuousClock.now < deadline, "picture translation completion")
        try await Task.sleep(for: .milliseconds(20))
    }
}

private func checkPicturePixels() throws {
    let width = 520
    let height = 420
    let upper = CGRect(x: 50, y: 48, width: 420, height: 98)
    let lower = upper.offsetBy(dx: 0, dy: 220)
    let angle = -CGFloat.pi / 16
    let rotate = CGAffineTransform(translationX: lower.midX, y: lower.midY)
        .rotated(by: angle).translatedBy(x: -lower.midX, y: -lower.midY)
    let inverse = rotate.inverted()
    guard let input = OwnedImg(width: width, height: height),
          let space = CGColorSpace(name: CGColorSpace.displayP3) else { throw AnnotationFailure(check: "pixel input") }
    for y in 0..<height {
        for x in 0..<width {
            let point = CGPoint(x: x, y: y)
            let foreground = upper.insetBy(dx: 8, dy: 8).contains(point) ||
                lower.insetBy(dx: 8, dy: 8).contains(point.applying(inverse))
            let background: UInt32 = y < height / 2 ? 0xfff0f0f0 : 0xff171717
            input.raw.px[y * width + x] = foreground ? 0xffff0000 : background
        }
    }
    guard let source = MicaSurface.makeCGImage(from: input, colorSpace: space) else {
        throw AnnotationFailure(check: "pixel source")
    }
    let rendered = try TranslatePictureRenderer().render(source, paragraphs: [
        TranslateParagraph(text: "Light", bounds: upper, lineIndices: [0]),
        TranslateParagraph(text: "Dark", bounds: lower, lineIndices: [1], angle: angle)
    ], translations: ["MMMMMMMMMM", "MMMMMMMMMM"])
    guard let output = MicaSurface.copyToOwnedImg(rendered) else { throw AnnotationFailure(check: "pixel output") }
    try requireAnnotation(output.colorSpace.name == CGColorSpace.displayP3 && rendered.width == width &&
                          rendered.height == height, "Display P3 dimensions")
    var exteriorChanges = 0
    var remainingRed = 0
    var darkInk = 0
    var lightInk = 0
    var left = (y: 0, count: 0)
    var right = (y: 0, count: 0)
    let upperMargin = upper.insetBy(dx: -2, dy: -2)
    let lowerMargin = lower.insetBy(dx: -2, dy: -2)
    for y in 0..<height {
        for x in 0..<width {
            let i = y * width + x
            let point = CGPoint(x: x, y: y)
            let pixel = output.img.raw.px[i]
            if pixel == 0xffff0000 { remainingRed += 1 }
            if upperMargin.contains(point) {
                if pixel & 0xff < 70 { darkInk += 1 }
                continue
            }
            if lowerMargin.contains(point.applying(inverse)) {
                if pixel & 0xff > 185 {
                    lightInk += 1
                    if x < width / 2 - 50 { left.y += y; left.count += 1 }
                    if x > width / 2 + 50 { right.y += y; right.count += 1 }
                }
                continue
            }
            if input.raw.px[i] != pixel { exteriorChanges += 1 }
        }
    }
    try requireAnnotation(exteriorChanges == 0 && remainingRed == 0 && min(darkInk, lightInk) > 100 &&
                          min(left.count, right.count) > 20 && left.y / left.count - right.y / right.count > 30,
                          "background coverage, contrast and angle: changed=\(exteriorChanges) red=\(remainingRed) ink=\(darkInk)/\(lightInk) left=\(left) right=\(right)")
    print("PASS Display P3 pixels=\(width * height) exterior_changes=\(exteriorChanges) red_remaining=\(remainingRed) dark/light ink=\(darkInk)/\(lightInk) tilted_y_delta=\(left.y / left.count - right.y / right.count)")
}

@MainActor private func checkPictureCard() async throws {
    let previousProtocol = TranslateClient.testProtocolClass
    defer { TranslateClient.testProtocolClass = previousProtocol }
    TranslateClient.testProtocolClass = TranslateURLProtocol.self
    TranslateURLProtocol.configure { _ in
        .init(status: 200, body: Data("{\"choices\":[{\"message\":{\"content\":\"translated paragraph\"}}]}".utf8),
              redirect: nil, delay: 0.15)
    }
    let root = FileManager.default.temporaryDirectory.appendingPathComponent(UUID().uuidString)
    defer { try? FileManager.default.removeItem(at: root) }
    let store = TranslateStore(root: root)
    let sample = try makeS8BVisionSample(language: "en", scenario: "horizontal")
    var pinned = 0
    let card = TranslatePictureCardController(store: store, ocr: OcrXpcClient.shared) { image in
        pinned += image.width > 0 ? 1 : 0
    }
    let board = NSPasteboard.withUniqueName()
    card.pasteboard = board
    defer { card.close(); board.releaseGlobally() }
    card.present(sample.image,
                 lines: [TranslateOcrLine(text: "source paragraph", bounds: CGRect(x: 100, y: 100, width: 680, height: 90), angle: 0, confidence: 1)],
                 beside: CGRect(x: 100, y: 100, width: 320, height: 220))
    try requireAnnotation(card.isCollapsed && !card.window.collectionBehavior.contains(.fullScreenAuxiliary), "picture card starts folded without fullscreen auxiliary")
    card.collapse()
    try await waitForPictureTranslation(card)
    try requireAnnotation(card.resultText == "translated paragraph" && card.hasRenderedImage && card.isCollapsed,
                          "collapsed card continues translation and renders image")
    card.expand()
    card.window.layoutIfNeeded()
    guard let stack = card.window.contentView?.subviews.compactMap({ $0 as? NSStackView }).first,
          let scroll = stack.arrangedSubviews.compactMap({ $0 as? NSScrollView }).first,
          let text = scroll.documentView as? NSTextView else { throw AnnotationFailure(check: "picture card text") }
    let frames = stack.arrangedSubviews.map(\.frame)
    try requireAnnotation(!card.isCollapsed && frames.allSatisfy { !$0.isEmpty } &&
                          text.frame.width > 100 && text.frame.height > 10 && text.string == card.resultText,
                          "expanded layout \(frames), text \(text.frame)")
    card.pinShownImage()
    try requireAnnotation(pinned == 1, "pin callback receives currently shown image")
    card.selectionWillChange()
    try requireAnnotation(!card.hasRenderedImage && card.resultText.isEmpty, "selection drag hides old translation")
    let area = CGRect(x: 100, y: 100, width: 320, height: 220)
    let lines = [TranslateOcrLine(text: "rescan paragraph", bounds: CGRect(x: 100, y: 100, width: 680, height: 90),
                                  angle: 0, confidence: 1)]
    card.present(sample.image, lines: lines, beside: area)
    try await waitForPictureTranslation(card)
    try requireAnnotation(card.hasRenderedImage && card.resultText == "translated paragraph", "mouse-up rescan rerenders translation")
    var exports = 0
    card.onCopy = { exports += 1 }
    card.onSave = { exports += 1 }
    let tooLong = String(repeating: "Long translation. ", count: 400)
    let payload = try JSONSerialization.data(withJSONObject: ["choices": [["message": ["content": tooLong]]]])
    TranslateURLProtocol.configure { _ in .init(status: 200, body: payload, redirect: nil, delay: 0) }
    card.present(sample.image, lines: lines, beside: area)
    try await waitForPictureTranslation(card)
    card.showResult(true)
    card.saveShownImage()
    card.copyShownImage()
    card.pinShownImage()
    card.copyTranslation()
    try requireAnnotation(card.failure == .layout && !card.canExport && !card.hasRenderedImage && !card.isShowingResult &&
                          card.retryServiceID == nil && exports == 0 && pinned == 1 && card.resultText == tooLong &&
                          text.string == tooLong && board.string(forType: .string) == tooLong, "TR_LAYOUT retains full text, blocks exports")
    print("PASS \(card.failure!.messageKey) retained UTF16=\(card.resultText.utf16.count) image exports=\(exports + pinned - 1)")
    TranslateURLProtocol.configure { _ in .init(status: 200, body: payload, redirect: nil, delay: 0.25) }
    card.present(sample.image, lines: lines, beside: area)
    try await waitForText("old picture request started") { !TranslateURLProtocol.bodies.isEmpty }
    card.selectionWillChange()
    TranslateURLProtocol.configure { request in
        if request.url?.host == "index-translate.bilibili.com" {
            return .init(status: 503, body: Data(), redirect: nil, delay: 0)
        }
        return .init(status: 200, body: Data(#"[[["retry result","rescan paragraph"]]]"#.utf8), redirect: nil, delay: 0)
    }
    card.present(sample.image, lines: lines, beside: area)
    try await waitForPictureTranslation(card)
    try requireAnnotation(card.failure == .status && card.retryServiceID == 0 &&
                          TranslateURLProtocol.bodies.count == 1, "no automatic picture fallback")
    card.retryWithSuggestedService()
    try await waitForPictureTranslation(card)
    try await Task.sleep(for: .milliseconds(300))
    try requireAnnotation(TranslateURLProtocol.bodies.count == 2 && card.resultText == "retry result" &&
                          card.failure == nil && card.isShowingResult && card.canExport, "explicit picture retry wins cancellation race")
}

@MainActor private func checkIndependentOcrTranslation() async throws {
    let oldProtocol = TranslateClient.testProtocolClass
    defer { TranslateClient.testProtocolClass = oldProtocol }
    TranslateClient.testProtocolClass = TranslateURLProtocol.self
    TranslateURLProtocol.configure { _ in
        .init(status: 200, body: Data("{\"choices\":[{\"message\":{\"content\":\"independent translation\"}}]}".utf8),
              redirect: nil, delay: 0)
    }
    let sample = try makeS8BVisionSample(language: "en", scenario: "horizontal")
    guard let owned = MicaSurface.copyToOwnedImg(sample.image) else {
        throw AnnotationFailure(check: "standalone OCR panel fixture image")
    }
    let delegate = AppDelegate()
    let manager = delegate.ensurePinManager()
    guard let hostedEditor = manager.makeEditor?(owned.img, owned.colorSpace, 1) as? AnnotationSession,
          let hostedPanel = hostedEditor.makeOcrPanel?() as? OcrPanelController else {
        throw AnnotationFailure(check: "hosted standalone OCR panel")
    }
    let board = NSPasteboard.withUniqueName()
    defer {
        hostedPanel.close()
        delegate.applicationWillTerminate(Notification(name: NSApplication.willTerminateNotification))
        board.releaseGlobally()
        NSStatusBar.system.removeStatusItem(delegate.item)
    }
    hostedPanel.show(owned.img, space: owned.colorSpace,
                     beside: CGRect(x: 100, y: 100, width: 320, height: 220),
                     pasteboard: board, direct: false)
    try await waitForText("standalone OCR panel translation button") { hostedPanel.translateButton.isEnabled }
    try requireAnnotation(hostedPanel.isVisible && !hostedPanel.translateButton.isHidden,
                          "standalone OCR panel is visible before handoff")
    hostedPanel.translateButton.performClick(nil)
    guard let card = delegate.translatePictureCard else {
        throw AnnotationFailure(check: "standalone OCR panel did not present picture card")
    }
    try await waitForPictureTranslation(card)
    try requireAnnotation(!hostedPanel.isVisible && card.window.isVisible && card.isCollapsed &&
                          card.resultText.contains("independent translation"),
                          "standalone OCR handoff closes source before folded card panel=\(hostedPanel.isVisible) card=\(card.window.isVisible) collapsed=\(card.isCollapsed) result=\(card.resultText) failure=\(String(describing: card.failure))")
    card.expand()
    try requireAnnotation(card.window.isVisible && !card.isCollapsed,
                          "standalone OCR translation card expands after handoff")
    print("PASS standalone OCR panel closes before visible, expandable picture card")
}

@MainActor func checkS8B3() async throws {
    let languages = ["en", "zh", "ja"]
    let scenarios = ["horizontal", "vertical", "slanted", "table", "double-column", "chat-privacy"]
    let grouper = TranslateParagraphGrouper()
    var totalExpected = 0
    var totalErrors = 0
    var geometryHits = 0
    for language in languages {
        for scenario in scenarios {
            let sample = try makeS8BVisionSample(language: language, scenario: scenario)
            guard let owned = MicaSurface.copyToOwnedImg(sample.image) else {
                throw AnnotationFailure(check: "Vision sample conversion \(language) \(scenario)")
            }
            let (recognized, output) = try await OcrXpcClient.shared.recognize(owned.img, space: owned.colorSpace, background: true)
            let lines = OcrXpcClient.translationLines(recognized.raw)
            let paragraphs = try grouper.group(lines)
            let expected = normalizedVisionScalars(sample.expected)
            let actual = normalizedVisionScalars(output.plain)
            let errors = visionEditDistance(expected, actual)
            let accuracy = expected.isEmpty ? 0 : max(0, 1 - Double(errors) / Double(expected.count))
            let gutterClear = scenario != "double-column" || !paragraphs.contains {
                $0.bounds.minX < 900 && $0.bounds.maxX > 900
            }
            let owners = sample.groups.map { points in
                points.map { point -> Int in
                    let matches = paragraphs.indices.filter { index in
                        paragraphs[index].lineIndices.contains { lines[$0].bounds.contains(point) }
                    }
                    return matches.count == 1 ? matches[0] : -1
                }
            }
            let covered = owners.flatMap { $0 }.filter { $0 >= 0 }
            let geometryHit = gutterClear && paragraphs.count == sample.groups.count &&
                owners.allSatisfy { !$0.contains(-1) && Set($0).count == 1 } &&
                Set(covered).count == paragraphs.count
            let layout: String
            do {
                let image = try TranslatePictureRenderer().render(sample.image, paragraphs: paragraphs,
                                                                  translations: paragraphs.map(\.text))
                try requireAnnotation(image.colorSpace?.name == sample.image.colorSpace?.name, "sample color space")
                layout = paragraphs.isEmpty ? "empty" : "ok"
            } catch TranslateErrorCode.layout {
                layout = "TR_LAYOUT"
            }
            totalExpected += expected.count
            totalErrors += errors
            geometryHits += geometryHit ? 1 : 0
            if scenario == "double-column" && !paragraphs.isEmpty {
                try requireAnnotation(!paragraphs.contains { $0.bounds.minX < 900 && $0.bounds.maxX > 900 },
                                      "two-column paragraph crosses center gutter \(language)")
            }
            print(String(format: "VISION_GAP language=%@ scenario=%@ expected=%d recognized=%d edits=%d accuracy=%.3f lines=%d groups=%d/%d anchors=%d/%d geometry_hit=%d layout=%@",
                         language, scenario, expected.count, actual.count, errors, accuracy, lines.count,
                         paragraphs.count, sample.groups.count, covered.count, sample.groups.flatMap { $0 }.count,
                         geometryHit ? 1 : 0, layout))
            print("VISION_GAP_GEOMETRY groups=\(paragraphs.map(\.lineIndices)) owners=\(owners)")
            print("VISION_GAP_TEXT expected=\(sample.expected.debugDescription) recognized=\(output.plain.debugDescription)")
        }
    }
    let aggregate = totalExpected == 0 ? 0 : max(0, 1 - Double(totalErrors) / Double(totalExpected))
    let samples = languages.count * scenarios.count
    print(String(format: "VISION_GAP_TOTAL samples=%d expected=%d edits=%d character_accuracy=%.3f geometry_hits=%d/%d",
                 samples, totalExpected, totalErrors, aggregate, geometryHits, samples))

    let regularLines = [
        TranslateOcrLine(text: "Left line", bounds: CGRect(x: 80, y: 80, width: 360, height: 20), angle: 0, confidence: 0.9),
        TranslateOcrLine(text: "Left continuation", bounds: CGRect(x: 80, y: 110, width: 420, height: 20), angle: 0, confidence: 0.9)
    ]
    let regular = try grouper.group(regularLines)
    try requireAnnotation(regular.count == 1 && regular[0].text == "Left line Left continuation", "paragraph soft-wrap grouping")
    let columns = [
        TranslateOcrLine(text: "Left one", bounds: CGRect(x: 100, y: 100, width: 360, height: 22), angle: 0, confidence: 1),
        TranslateOcrLine(text: "Right one", bounds: CGRect(x: 1000, y: 100, width: 360, height: 22), angle: 0, confidence: 1),
        TranslateOcrLine(text: "Left two", bounds: CGRect(x: 100, y: 132, width: 360, height: 22), angle: 0, confidence: 1),
        TranslateOcrLine(text: "Right two", bounds: CGRect(x: 1000, y: 132, width: 360, height: 22), angle: 0, confidence: 1)
    ]
    let separated = try grouper.group(columns)
    try requireAnnotation(separated.map(\.lineIndices) == [[0, 2], [1, 3]], "paragraph grouping keeps two columns separate")
    let centered = try grouper.group([
        TranslateOcrLine(text: "中文", bounds: CGRect(x: 140, y: 20, width: 120, height: 24), angle: 0, confidence: 1),
        TranslateOcrLine(text: "接续", bounds: CGRect(x: 80, y: 52, width: 240, height: 24), angle: 0, confidence: 1),
        TranslateOcrLine(text: "• 项目", bounds: CGRect(x: 80, y: 84, width: 90, height: 24), angle: 0, confidence: 1)
    ])
    try requireAnnotation(centered.map(\.text) == ["中文接续\n• 项目"], "center alignment, CJK join and bullet newline")
    var mixed = regularLines
    mixed[1].angle = -.pi / 12
    let fallback = try grouper.group(mixed)
    try requireAnnotation(fallback.map(\.lineIndices) == [[0], [1]] && fallback.last?.angle == -.pi / 12,
                          "mixed rotations preserve individual line angles and indices")
    let vertical = try grouper.group([
        TranslateOcrLine(text: "A", bounds: CGRect(x: 20, y: 20, width: 20, height: 80), angle: .pi / 2, confidence: 1),
        TranslateOcrLine(text: "B", bounds: CGRect(x: 45, y: 20, width: 20, height: 80), angle: .pi / 2, confidence: 1)
    ])
    try requireAnnotation(vertical.count == 2, "vertical geometry safely falls back line by line")
    do {
        _ = try grouper.group((0..<257).map {
            TranslateOcrLine(text: "line", bounds: CGRect(x: 0, y: CGFloat($0 * 20), width: 80, height: 16), angle: 0, confidence: 1)
        })
        throw AnnotationFailure(check: "257 OCR lines must report paragraph limit")
    } catch TranslateErrorCode.paragraph {}

    let wide = try makeS8BVisionSample(language: "en", scenario: "horizontal")
    try checkPicturePixels()
    do {
        _ = try TranslatePictureRenderer().render(
            wide.image,
            paragraphs: [TranslateParagraph(text: String(repeating: "overflow ", count: 60),
                                            bounds: CGRect(x: 100, y: 100, width: 40, height: 12),
                                            lineIndices: [0], angle: 0)],
            translations: [String(repeating: "overflow ", count: 60)]
        )
        throw AnnotationFailure(check: "overflow must reject partial picture")
    } catch TranslateErrorCode.layout {}
    try await checkPictureCard()
    try await checkIndependentOcrTranslation()
    print("PASS S8B3 real Vision fixtures, geometry grouping, color-space renderer, strict overflow, card state")
}

@MainActor private func checkS8BDesktop(suite: String) async throws {
    let screens = NSScreen.screens
    try requireAnnotation(PermissionState.granted && !screens.isEmpty, "desktop screen recording access")
    let config = AppConfig.shared
    let saved = config.defaults.persistentDomain(forName: suite)
    let oldProtocol = TranslateClient.testProtocolClass
    let board = NSPasteboard.withUniqueName()
    let directory = FileManager.default.temporaryDirectory.appendingPathComponent(UUID().uuidString)
    try FileManager.default.createDirectory(at: directory, withIntermediateDirectories: true)
    defer {
        TranslateClient.testProtocolClass = oldProtocol
        board.releaseGlobally()
        try? FileManager.default.removeItem(at: directory)
        config.defaults.removePersistentDomain(forName: suite)
        if let saved { config.defaults.setPersistentDomain(saved, forName: suite) }
    }
    TranslateClient.testProtocolClass = TranslateURLProtocol.self
    TranslateURLProtocol.configure { request in
        guard request.url?.host == "index-translate.bilibili.com",
              TranslateURLProtocol.lastBody.contains("Welcome") else {
            return .init(status: 400, body: Data(), redirect: nil, delay: 0)
        }
        return .init(status: 200, body: Data(#"{"choices":[{"message":{"content":"Bonjour"}}]}"#.utf8),
                     redirect: nil, delay: 0.06)
    }
    config[.capture] = "none"
    config[.pin] = "none"
    config[.translateCapture] = "Ctrl+Alt+Shift+8"
    OcrConfig.shared.captureLiveText = false
    OcrConfig.shared.pinLiveText = false
    OcrConfig.shared.qrDetect = false
    let delegate = AppDelegate()
    delegate.applicationDidFinishLaunching(Notification(name: NSApplication.didFinishLaunchingNotification))
    let menu = delegate.statusMenu
    delegate.menuNeedsUpdate(menu)
    guard let capture = menu.items.firstIndex(where: { $0.title.hasPrefix(L10n.tr("TR_CAPTURE")) }) else {
        throw AnnotationFailure(check: "capture translation menu")
    }
    let manager = delegate.ensurePinManager()
    manager.pasteboard = board
    let session = delegate.coordinator.session
    defer {
        session.teardown()
        manager.closeAll(preservingEdits: false)
        delegate.applicationWillTerminate(Notification(name: NSApplication.willTerminateNotification))
        NSStatusBar.system.removeStatusItem(delegate.item)
    }
    for screen in screens {
        let scale = screen.backingScaleFactor
        let space = CGColorSpace(name: CGColorSpace.displayP3)!
        let image = try ocrImage(width: 720, height: 360, space: space, lines: [("Welcome to Mica", 90, 170)])
        let frame = CGRect(x: screen.frame.midX - 360, y: screen.frame.midY - 180, width: 720, height: 360)
        guard let pin = manager.addCapturePin(img: image, colorSpace: space, originScale: 1, frame: frame) else {
            throw AnnotationFailure(check: "create desktop sample pin")
        }
        defer { manager.closeAll(preservingEdits: false) }
        pin.panel.displayIfNeeded()
        CATransaction.flush()
        try await Task.sleep(for: .milliseconds(250))
        let area = frame.offsetBy(dx: -screen.frame.minX, dy: -screen.frame.minY).insetBy(dx: 22, dy: 22)
        func select() async throws -> EditCheck {
            try await waitForText("translation capture ready") {
                NSApp.windows.compactMap { $0 as? OverlayPanel }.filter(\.isVisible).count == screens.count
            }
            guard let window = NSApp.windows.compactMap({ $0 as? OverlayPanel }).first(where: { $0.isVisible && $0.screen == screen })
            else { throw AnnotationFailure(check: "translation overlay") }
            return try selectLiveArea(window, area: area, board: board)
        }
        func translated(_ driver: EditCheck) async throws -> TranslatePictureCardController {
            guard let card = session.translationCard as? TranslatePictureCardController else {
                throw AnnotationFailure(check: "translation card not presented")
            }
            try await waitForPictureTranslation(card)
            let layer = driver.panel.canvas.translationLayer
            try requireAnnotation(card.isShowingResult && card.resultText == "Bonjour" && card.window.isVisible &&
                                  card.window.level.rawValue > driver.panel.level.rawValue && card.window.screen == screen &&
                                  screen.visibleFrame.contains(card.window.frame) && layer?.contents != nil &&
                                  layer?.frame.size == driver.editor.history.selection.size,
                                  "in-place result scale=\(scale) failure=\(String(describing: card.failure)) card=\(card.window.frame) layer=\(String(describing: layer?.frame))")
            return card
        }

        menu.performActionForItem(at: capture)
        let driver = try await select()
        let card = try await translated(driver)
        try requireAnnotation(card.isCollapsed && driver.editor.toolbar.snapshot.more.contains(.translatePicture),
                              "capture menu starts folded")
        guard let capsule = card.window.contentView?.subviews.compactMap({ $0 as? NSButton }).first else {
            throw AnnotationFailure(check: "translation capsule")
        }
        try press(capsule)
        card.window.layoutIfNeeded()
        try requireAnnotation(!card.isCollapsed && screen.visibleFrame.contains(card.window.frame), "expanded card fits display")
        card.showResult(false)
        try requireAnnotation(driver.panel.canvas.translationLayer == nil && !card.isShowingResult, "show original")
        card.showResult(true)
        try requireAnnotation(driver.panel.canvas.translationLayer?.contents != nil, "restore translated preview")
        card.copyTranslation()
        try requireAnnotation(board.string(forType: .string) == "Bonjour", "copy picture text to isolated clipboard")
        card.collapse()
        let corner = CGPoint(x: area.width, y: area.height / 2)
        let resized = CGPoint(x: corner.x - 24, y: corner.y)
        let beforeResize = await OcrXpcClient.shared.nextRequestID
        driver.mouse(.leftMouseDown, corner)
        driver.mouse(.leftMouseDragged, resized)
        try requireAnnotation(session.isDraggingSelection && !card.window.isVisible && card.shownImage == nil &&
                              driver.panel.canvas.translationLayer == nil, "drag suspends translation and hides preview")
        driver.mouse(.leftMouseUp, resized)
        let rescanned = try await translated(driver)
        let afterResize = await OcrXpcClient.shared.nextRequestID
        try requireAnnotation(rescanned === card && afterResize > beforeResize &&
                              card.shownImage?.width == Int((area.width - 24) * scale), "resize triggers new OCR and render")
        try pressToolbar(driver.editor.toolbar, .translatePicture)
        try requireAnnotation(session.translationCard == nil && card.shownImage == nil &&
                              driver.panel.canvas.translationLayer == nil, "second toolbar click clears card and pixels")
        try pressToolbar(driver.editor.toolbar, .translatePicture)
        let toolbar = try await translated(driver)
        let savedFile = directory.appendingPathComponent("display-\(screen.displayID).png")
        session.onSave = { image, _ in
            try MicaSurface.writeImage(image, format: .png, to: savedFile)
            return false
        }
        toolbar.saveShownImage()
        let fileData = try Data(contentsOf: savedFile)
        guard let savedImage = NSBitmapImageRep(data: fileData)?.cgImage, let displayed = toolbar.shownImage,
              let expected = MicaSurface.copyToOwnedImg(displayed)?.img,
              let savedPixels = MicaSurface.copyToOwnedImg(savedImage)?.img else {
            throw AnnotationFailure(check: "decode saved picture")
        }
        let bytes = displayed.width * displayed.height * 4
        try requireAnnotation(displayed.width == savedImage.width && displayed.height == savedImage.height &&
                              memcmp(expected.raw.px, savedPixels.raw.px, bytes) == 0, "saved PNG matches displayed pixels")
        toolbar.copyShownImage()
        guard let png = board.data(forType: .png), let copied = NSBitmapImageRep(data: png)?.cgImage,
              let copiedPixels = MicaSurface.copyToOwnedImg(copied)?.img else {
            throw AnnotationFailure(check: "copied translation PNG")
        }
        try requireAnnotation(copied.width == displayed.width && copied.height == displayed.height &&
                              memcmp(expected.raw.px, copiedPixels.raw.px, bytes) == 0 &&
                              !driver.panel.isVisible && !toolbar.window.isVisible && toolbar.shownImage == nil &&
                              session.translationCard == nil, "copy matches displayed pixels, capture teardown releases card")
        print("PASS desktop scale=\(scale) menu, toolbar, capsule, original/result, resize OCR=\(afterResize - beforeResize) save/copy pixel bytes=\(bytes)")

        try sendTestHotkey(.translateCapture, to: delegate)
        let next = try await select()
        let automatic = try await translated(next)
        session.escape()
        try requireAnnotation(session.translationCard == nil && automatic.shownImage == nil && next.panel.isVisible,
                              "escape translation without discarding selection")
        try pressToolbar(next.editor.toolbar, .ocr)
        let panel = try await readyPanel(next.editor)
        try requireAnnotation(panel.translateButton.isEnabled && !panel.translateButton.isHidden &&
                              panel.editor.string.contains("Welcome"), "OCR translation action enabled")
        panel.editor.insertText("Edited", replacementRange: NSRange(location: 0, length: 0))
        try requireAnnotation(!panel.translateButton.isEnabled, "edited OCR text disables image translation")
        next.drag(CGPoint(x: 260, y: 240), CGPoint(x: 268, y: 246), .option)
        let refreshed = try await readyPanel(next.editor)
        try requireAnnotation(refreshed.translateButton.isEnabled && !refreshed.editor.string.contains("Edited"),
                              "moving selection rescans and re-enables OCR translation")
        let beforeHandoff = await OcrXpcClient.shared.nextRequestID
        try press(refreshed.translateButton)
        let handedOff = try await translated(next)
        let afterHandoff = await OcrXpcClient.shared.nextRequestID
        try requireAnnotation(next.editor.ocrPanel == nil && beforeHandoff == afterHandoff, "reuse OCR lines without another request")
        let count = manager.count
        let picture = MicaSurface.copyToOwnedImg(handedOff.shownImage!)!.img
        handedOff.pinShownImage()
        guard let result = manager.pins.last else { throw AnnotationFailure(check: "missing translated pin") }
        try requireAnnotation(manager.count == count + 1 && result.img.raw.w == picture.raw.w &&
                              result.img.raw.h == picture.raw.h &&
                              memcmp(result.img.raw.px, picture.raw.px, Int(picture.raw.w * picture.raw.h) * 4) == 0 &&
                              session.translationCard == nil && !handedOff.window.isVisible, "pin shown image and close capture")
        print("PASS desktop scale=\(scale) Carbon capture, Escape, OCR edit disabled, move rescan, OCR handoff requests=\(afterHandoff - beforeHandoff), pinned exact pixels")
    }
}

@MainActor func checkS8B(suite: String, desktop: Bool) async throws {
    try await checkS8B1(suite: suite)
    try await checkS8B2(suite: suite)
    try await checkS8B3()
    if desktop { try await checkS8BDesktop(suite: suite) }
}

@MainActor func measureS8Round() async throws {
    try await checkS7MockUpdateForMeasure()
    let service = TranslateService(id:18, kind:.index, name:"Index", endpoint:"https://index-translate.bilibili.com/v1/chat/completions",
                                   model:"Index-Translate-2B", account:"", authHeader:"", optionsJSON:"{}", timeout:3)
    let reply = Data(#"{"choices":[{"message":{"content":"translated"}}]}"#.utf8)
    TranslateURLProtocol.configure { _ in .init(status:200,body:reply,redirect:nil,delay:0) }
    TranslateClient.testProtocolClass = TranslateURLProtocol.self
    var session: WeakUpdateSession?
    TranslateClient.observeSession = { session = WeakUpdateSession($0) }
    defer {
        TranslateClient.observeSession = nil
        TranslateClient.testProtocolClass = nil
    }
    let translation = await TranslateClient.translate("Hello",service:service,source:"en",target:"zh-CN")
    try requireAnnotation(translation.text == "translated" && session != nil,"offline translation")
    try autoreleasepool {
        let folder = FileManager.default.temporaryDirectory.appendingPathComponent(UUID().uuidString)
        defer { try? FileManager.default.removeItem(at:folder) }
        let store = ShelfStore(directory:folder,defaults:AppConfig.shared.defaults,maximum:{ 24 })
        let image = MicaSurface.makeCGImage(from:OwnedImg(width:96,height:72)!,colorSpace:CGColorSpaceCreateDeviceRGB())!
        guard let item = store.add(image) else { throw AnnotationFailure(check:"shelf write") }
        let output = folder.appendingPathComponent("annotated.png")
        let annotation = ["annotate","--image",item.url.path,"--ops",#"[{"type":"rect","x":3,"y":5,"w":10,"h":9}]"#,
                          "--out",output.path]
        for arguments in [annotation, ["monitors"], ["windows"]] {
            let process = Process()
            process.executableURL = Bundle.main.executableURL
            process.arguments = ["--defaults-suite", AppConfig.defaultsSuite!] + arguments + ["--json"]
            let pipe = Pipe()
            process.standardOutput = pipe
            try process.run()
            let data = pipe.fileHandleForReading.readDataToEndOfFile()
            process.waitUntilExit()
            let json = try JSONSerialization.jsonObject(with: data) as? NSDictionary
            try requireAnnotation(process.terminationStatus == 0 && json?["ok"] as? Bool == true, "CLI stress \(arguments[0])")
        }
        try requireAnnotation(FileManager.default.fileExists(atPath:output.path), "CLI annotation output")
        store.clear()
        try requireAnnotation(store.count == 0,"shelf clear")
        let ruler = EdgeRulerController()
        ruler.close()
    }
    try await Task.sleep(for:.milliseconds(40))
    try requireAnnotation(session?.value == nil,"translation URLSession retained")
    print("S8_ROUND settings=11 translation=offline URLSession_released=YES shelf=clear edges=closed CLI=annotate,monitors,windows")
}

@MainActor func measureS8CPU() async throws {
    func sample(_ phase: String) async throws {
        print("PHASE=\(phase) pid=\(getpid())")
        fflush(stdout)
        let ack = await withCheckedContinuation { continuation in
            DispatchQueue.global().async { continuation.resume(returning:readLine()) }
        }
        try requireAnnotation(ack == "sampled","M5 handshake")
    }
    // Match S7's startup interval before the five-second closed-window idle period.
    let registrationEnd = ContinuousClock.now + .seconds(15)
    autoreleasepool {
        let settings = SettingsWindowController()
        settings.present(.agent)
        settings.close()
    }
    try await Task.sleep(until: registrationEnd, clock: .continuous)
    try await Task.sleep(for: .seconds(5))
    try await sample("CPU_START")
    try await Task.sleep(for:.seconds(10))
    try await sample("CPU_END")
    let directory = FileManager.default.temporaryDirectory.appendingPathComponent(UUID().uuidString)
    defer { try? FileManager.default.removeItem(at:directory) }
    let edges = EdgeRulerController()
    let cross = CrosshairOverlayController(rgb:0xff0000)
    let store = ShelfStore(directory:directory, defaults:AppConfig.shared.defaults, maximum:{ 24 })
    let shelf = ShelfPanelController(config:.shared,store:store,isBusy:{false},fullscreen:{false},onPinImage:{ _ in false },onOCRImage:{ _ in })
    defer { shelf.close(); cross.close(); edges.close() }
    let image = MicaSurface.makeCGImage(from:OwnedImg(width:128,height:64)!,colorSpace:CGColorSpaceCreateDeviceRGB())!
    try requireAnnotation(shelf.add(image,reveal:false) && shelf.triggerIsActive,"M5 shelf trigger")
    try await Task.sleep(for:.seconds(5))
    let point = NSEvent.mouseLocation
    try await sample("OVERLAY_START")
    try await Task.sleep(for:.seconds(10))
    try await sample("OVERLAY_END")
    try requireAnnotation(point == NSEvent.mouseLocation && shelf.triggerIsActive,"M5 pointer or trigger changed")
}
#endif
