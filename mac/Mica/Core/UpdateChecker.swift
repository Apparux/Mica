import Foundation

@MainActor final class UpdateConfig {
    static let shared = UpdateConfig()
    private let defaults = AppConfig.shared.defaults

    var autoInstall: Bool {
        get { defaults.object(forKey: "auto_install") as? Bool ?? true }
        set {
            defaults.set(newValue, forKey: "auto_install")
            if !newValue { NotificationCenter.default.post(name: Self.cancelInstall, object: nil) }
        }
    }

    static let cancelInstall = Notification.Name("MicaCancelInstall")
    static let install = Notification.Name("MicaInstallUpdate")

    var autoUpdate: Bool {
        get { defaults.object(forKey: "auto_update") as? Bool ?? true }
        set {
            defaults.set(newValue, forKey: "auto_update")
            if !newValue { NotificationCenter.default.post(name: Self.cancelInstall, object: nil) }
        }
    }

    var skipUpdate: String {
        get { defaults.string(forKey: "skip_update") ?? "" }
        set {
            if !newValue.isEmpty { NotificationCenter.default.post(name: Self.cancelInstall, object: nil) }
            let bytes = newValue.utf8.filter(UpdateVersion.tagCharacter).prefix(31)
            defaults.set(String(decoding: bytes, as: UTF8.self), forKey: "skip_update")
        }
    }
}

struct UpdateVersion: Comparable {
    private let parts: [Int]
    let standard: Bool

    static func tagCharacter(_ byte: UInt8) -> Bool {
        switch byte {
        case 48...57, 65...90, 97...122, 45, 46, 95: return true
        default: return false
        }
    }

    init?(_ tag: String) {
        guard tag.utf8.count <= 31, tag.utf8.allSatisfy(Self.tagCharacter) else { return nil }
        var text = tag.lowercased()
        let macPrefix = text.hasPrefix("mac-")
        if macPrefix { text.removeFirst(4) }
        let prefixed = text.hasPrefix("v")
        if prefixed { text.removeFirst() }
        let suffix = text.range(of: "-mac.")
        if let suffix { text.replaceSubrange(suffix, with: ".") }
        let values = text.split(separator: ".", omittingEmptySubsequences: false)
        let hotfix = macPrefix || suffix != nil
        guard !(macPrefix && suffix != nil), values.count == (hotfix ? 4 : 3),
              values.allSatisfy({ !$0.isEmpty && $0.utf8.allSatisfy { (48...57).contains($0) } }) else { return nil }
        let numbers = values.compactMap { Int($0) }
        guard numbers.count == values.count else { return nil }
        parts = hotfix ? numbers : numbers + [0]
        standard = prefixed && !hotfix
    }

    static func == (lhs: Self, rhs: Self) -> Bool { lhs.parts == rhs.parts }
    static func < (lhs: Self, rhs: Self) -> Bool { lhs.parts.lexicographicallyPrecedes(rhs.parts) }
}

struct UpdateRelease: Equatable {
    static let project = "https://github.com/dark-hxx/Mica"
    static let tagRoot = project + "/releases/tag/"
    let tag: String
    let version: UpdateVersion
    let url: URL
    let dmg: URL?
    let checksum: URL?

    static func allowed(_ url: URL) -> Bool {
        url.scheme == "https" && url.user == nil && url.password == nil && url.port == nil &&
            ["github.com", "objects.githubusercontent.com", "release-assets.githubusercontent.com"].contains(url.host ?? "")
    }

    init?(tag: String, link: String, dmg: URL? = nil, checksum: URL? = nil) {
        guard let version = UpdateVersion(tag), link == Self.tagRoot + tag, let url = URL(string: link) else { return nil }
        self.tag = tag
        self.version = version
        self.url = url
        guard [dmg,checksum].compactMap({ $0 }).allSatisfy(Self.allowed) else { return nil }
        self.dmg = dmg
        self.checksum = checksum
    }
}

enum UpdateState: Equatable {
    case idle, checking, latest, unpublished, failed, newer(UpdateRelease)

    var release: UpdateRelease? {
        if case .newer(let result) = self { return result }
        return nil
    }
}

struct UpdateChecker {
    static let current = AppBundle.bundle.object(forInfoDictionaryKey: "CFBundleShortVersionString") as? String ?? "0.0.0"
    private struct Entry: Decodable {
        struct Asset: Decodable {
            let name: String
            let browser_download_url: String?
        }
        let tag_name: String
        let html_url: String
        let draft: Bool
        let prerelease: Bool
        let assets: [Asset]?

        var release: UpdateRelease? {
            let filename = "Mica-macOS-arm64.dmg"
            let image = assets?.first { $0.name == filename }
            let digest = assets?.first { $0.name == filename + ".sha256" }
            let dmg = image?.browser_download_url.flatMap { URL(string: $0) }
            let checksum = digest?.browser_download_url.flatMap { URL(string: $0) }
            guard !draft, !prerelease, digest == nil || checksum != nil,
                  let value = UpdateRelease(tag: tag_name, link: html_url, dmg: dmg, checksum: checksum),
                  value.version.standard || image != nil else { return nil }
            return value
        }
    }

    private final class NoRedirect: NSObject, URLSessionTaskDelegate, @unchecked Sendable {
        private(set) var redirect: HTTPURLResponse?

        func urlSession(_ session: URLSession, task: URLSessionTask, willPerformHTTPRedirection response: HTTPURLResponse,
                        newRequest request: URLRequest, completionHandler: @escaping (URLRequest?) -> Void) {
            redirect = response
            completionHandler(nil)
            task.cancel()
        }
    }

    var configuration: URLSessionConfiguration?
    var observeSession: ((URLSession) -> Void)?

    private func fetch(latest: Bool) async throws -> (Data, HTTPURLResponse) {
        try Task.checkCancellation()
        let endpoint = latest ? UpdateRelease.project + "/releases/latest"
                              : "https://api.github.com/repos/dark-hxx/Mica/releases?per_page=10"
        var request = URLRequest(url: URL(string: endpoint)!)
        request.setValue("Mica/\(Self.current) (macOS)", forHTTPHeaderField: "User-Agent")
        if !latest { request.setValue("application/vnd.github+json", forHTTPHeaderField: "Accept") }
        let options = URLSessionConfiguration.ephemeral
        if let configuration { options.protocolClasses = configuration.protocolClasses }
        options.urlCache = nil
        options.httpCookieStorage = nil
        options.httpShouldSetCookies = false
        options.urlCredentialStorage = nil
        options.timeoutIntervalForRequest = 8
        options.timeoutIntervalForResource = 12
        let delegate = NoRedirect()
        let session = URLSession(configuration: options, delegate: delegate, delegateQueue: nil)
        defer { session.finishTasksAndInvalidate() }
        observeSession?(session)
        do {
            let (data, response) = try await session.data(for: request)
            guard let http = response as? HTTPURLResponse, http.url == request.url else { throw URLError(.badServerResponse) }
            return (data, http)
        } catch {
            try Task.checkCancellation()
            guard let redirect = delegate.redirect, redirect.url == request.url else { throw error }
            return (Data(), redirect)
        }
    }

    func check(current: String = Self.current) async -> UpdateState {
        guard let installed = UpdateVersion(current) else { return .failed }
        func compare(_ release: UpdateRelease) -> UpdateState {
            release.version > installed ? .newer(release) : .latest
        }
        do {
            let (data, response) = try await fetch(latest: false)
            if response.statusCode == 404 { return .unpublished }
            if response.statusCode == 200, let entries = try? JSONDecoder().decode([Entry].self, from: data) {
                let best = entries.compactMap(\.release).max { $0.version < $1.version }
                return best.map(compare) ?? .unpublished
            }
            guard [200, 403, 429].contains(response.statusCode) else { return .failed }
            let (_, latest) = try await fetch(latest: true)
            if latest.statusCode == 404 { return .unpublished }
            guard (300..<400).contains(latest.statusCode),
                  let link = latest.value(forHTTPHeaderField: "Location"), link.hasPrefix(UpdateRelease.tagRoot),
                  let release = UpdateRelease(tag: String(link.dropFirst(UpdateRelease.tagRoot.count)), link: link)
            else { return .failed }
            return compare(release)
        } catch {
            return .failed
        }
    }
}
