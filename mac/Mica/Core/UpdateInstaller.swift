import AppKit
import CryptoKit
import Security

enum UpdateIdentity: Equatable {
    case adHoc
    case certificate(Data)
    case developer(String)
}

protocol SignatureVerifier {
    func current() throws -> UpdateIdentity
    func verify(_ app: URL, identity: UpdateIdentity) throws
}

struct MacSignatureVerifier: SignatureVerifier {
    static let canInstall: Bool = {
        guard let identity = try? MacSignatureVerifier().current() else { return false }
        return identity != .adHoc
    }()

    private static let bundle = "io.github.dark-hxx.Mica"

    private func identity(_ code: SecStaticCode, id: String) throws -> UpdateIdentity {
        var result: CFDictionary?
        let flags = SecCSFlags(rawValue: kSecCSSigningInformation)
        guard SecCodeCopySigningInformation(code, flags, &result) == errSecSuccess,
              let info = result as? [String: Any], info[kSecCodeInfoIdentifier as String] as? String == id else {
            throw URLError(.noPermissionsToReadFile)
        }
        guard let certs = info[kSecCodeInfoCertificates as String] as? [SecCertificate], let leaf = certs.first else { return .adHoc }
        if let team = info[kSecCodeInfoTeamIdentifier as String] as? String {
            let rule = "identifier \"\(id)\" and anchor apple generic and certificate leaf[field.1.2.840.113635.100.6.1.13] exists and certificate leaf[subject.OU] = \"\(team)\""
            var requirement: SecRequirement?
            guard team.utf8.count == 10, team.allSatisfy({ $0.isASCII && ($0.isUppercase || $0.isNumber) }),
                  SecRequirementCreateWithString(rule as CFString, [], &requirement) == errSecSuccess,
                  SecStaticCodeCheckValidity(code, [], requirement) == errSecSuccess else { throw URLError(.noPermissionsToReadFile) }
            return .developer(team)
        }
        return .certificate(Data(SHA256.hash(data: SecCertificateCopyData(leaf) as Data)))
    }

    func current() throws -> UpdateIdentity {
        var running: SecCode?
        var code: SecStaticCode?
        guard SecCodeCopySelf([], &running) == errSecSuccess, let running,
              SecCodeCopyStaticCode(running, [], &code) == errSecSuccess, let code else { throw URLError(.noPermissionsToReadFile) }
        return try identity(code, id: Self.bundle)
    }

    func verify(_ app: URL, identity expected: UpdateIdentity) throws {
        let xpc = app.appendingPathComponent("Contents/XPCServices/\(Self.bundle).OCRService.xpc")
        for (path, id) in [(app, Self.bundle), (xpc, Self.bundle + ".OCRService")] {
            var code: SecStaticCode?
            let strict = SecCSFlags(rawValue: kSecCSCheckNestedCode | kSecCSStrictValidate | kSecCSCheckAllArchitectures | kSecCSRestrictSymlinks)
            guard expected != .adHoc, path.resolvingSymlinksInPath().path == path.standardizedFileURL.path,
                  SecStaticCodeCreateWithPath(path as CFURL, [], &code) == errSecSuccess, let code,
                  SecStaticCodeCheckValidity(code, strict, nil) == errSecSuccess,
                  try identity(code, id: id) == expected else { throw URLError(.noPermissionsToReadFile) }
        }
        if case .developer = expected {
            var notarized: SecRequirement?
            var code: SecStaticCode?
            guard SecRequirementCreateWithString("notarized" as CFString, [], &notarized) == errSecSuccess,
                  SecStaticCodeCreateWithPath(app as CFURL, [], &code) == errSecSuccess, let code,
                  SecStaticCodeCheckValidity(code, [], notarized) == errSecSuccess else { throw URLError(.noPermissionsToReadFile) }
            try UpdateInstaller.run("/usr/sbin/spctl", ["--assess", "--type", "execute", "--ignore-cache", app.path])
        }
    }
}

struct UpdateInstaller {
    static let limit = 32 * 1024 * 1024
    let verifier: SignatureVerifier
    init(verifier: SignatureVerifier = MacSignatureVerifier()) { self.verifier = verifier }

    static func run(_ executable: String, _ args: [String]) throws {
        let process = Process()
        process.executableURL = URL(fileURLWithPath: executable)
        process.arguments = args
        process.standardOutput = FileHandle.nullDevice
        try process.run()
        process.waitUntilExit()
        guard process.terminationStatus == 0 else { throw CocoaError(.fileWriteUnknown) }
    }

    final class Redirect: NSObject, URLSessionTaskDelegate {
        func urlSession(_ session: URLSession, task: URLSessionTask, willPerformHTTPRedirection response: HTTPURLResponse,
                        newRequest request: URLRequest, completionHandler: @escaping (URLRequest?) -> Void) {
            completionHandler(request.url.flatMap { UpdateRelease.allowed($0) ? request : nil })
        }
    }

    static func download(_ url: URL, maximum: Int, configuration: URLSessionConfiguration = .ephemeral,
                         progress: (Int, Int) -> Void = { _, _ in }) async throws -> Data {
        guard UpdateRelease.allowed(url) else { throw URLError(.badURL) }
        configuration.httpCookieStorage = nil
        configuration.urlCredentialStorage = nil
        configuration.urlCache = nil
        configuration.timeoutIntervalForResource = 120
        let session = URLSession(configuration:configuration, delegate:Redirect(), delegateQueue:nil)
        defer { session.invalidateAndCancel() }
        let (bytes,response) = try await session.bytes(from:url)
        guard let http = response as? HTTPURLResponse, http.statusCode == 200,
              let final = http.url, UpdateRelease.allowed(final), http.expectedContentLength <= maximum else {
            throw URLError(.badServerResponse)
        }
        var data = Data()
        for try await byte in bytes {
            guard data.count < maximum else { throw URLError(.dataLengthExceedsMaximum) }
            data.append(byte)
            if data.count.isMultiple(of:65536) {
                try Task.checkCancellation()
                progress(data.count,Int(http.expectedContentLength))
            }
        }
        try Task.checkCancellation()
        guard !data.isEmpty else { throw URLError(.zeroByteResource) }
        progress(data.count,data.count)
        return data
    }

    static func verifyChecksum(_ bytes: Data, _ checksum: Data) throws {
        let hash = SHA256.hash(data:bytes).map { String(format:"%02x",$0) }.joined()
        guard let token = String(data:checksum,encoding:.utf8)?.split(whereSeparator:\.isWhitespace).first,
              token.lowercased() == hash else { throw URLError(.cannotDecodeContentData) }
    }

    func validate(_ candidate: URL, release: UpdateRelease, identity: UpdateIdentity) throws {
        guard identity != .adHoc, let current = UpdateVersion(UpdateChecker.current), release.version > current else {
            throw URLError(.noPermissionsToReadFile)
        }
        for (path, id, binary) in [("", "io.github.dark-hxx.Mica", "Mica"),
                                    ("Contents/XPCServices/io.github.dark-hxx.Mica.OCRService.xpc","io.github.dark-hxx.Mica.OCRService","MicaOCRService")] {
            let contents = candidate.appendingPathComponent(path).appendingPathComponent("Contents")
            let data = try Data(contentsOf:contents.appendingPathComponent("Info.plist"))
            guard let plist = try PropertyListSerialization.propertyList(from:data,format:nil) as? [String:Any],
                  plist["CFBundleIdentifier"] as? String == id, plist["CFBundleExecutable"] as? String == binary,
                  let version = plist["CFBundleShortVersionString"] as? String, UpdateVersion(version) == release.version,
                  FileManager.default.isExecutableFile(atPath:contents.appendingPathComponent("MacOS/" + binary).path) else {
                throw CocoaError(.fileReadCorruptFile)
            }
        }
        try verifier.verify(candidate, identity:identity)
    }

    static let replace = #"""
    set -eu
    pid=$1 target=$2 staged=$3 work=$4
    old="$target.old"
    cleanup() {
        /System/Library/Frameworks/CoreServices.framework/Frameworks/LaunchServices.framework/Support/lsregister -u "$staged" >/dev/null 2>&1 || :
        /bin/rm -rf "$work"
    }
    trap cleanup EXIT
    while kill -0 "$pid" 2>/dev/null; do /bin/sleep 0.25; done
    [ ! -e "$old" ] && /bin/mv "$target" "$old" || { /usr/bin/open -g "$target"; exit 1; }
    if /bin/mv "$staged" "$target" && /usr/bin/codesign --verify --strict --deep "$target" && /usr/bin/open -g "$target"; then
        /bin/rm -rf "$old"
        exit 0
    fi
    if [ -e "$target" ]; then /bin/mv "$target" "$staged"; fi
    /bin/mv "$old" "$target"
    /usr/bin/open -g "$target"
    exit 1
    """#

    func prepare(_ release: UpdateRelease, progress: (Int,Int) -> Void = { _,_ in }) async throws -> URL? {
        let identity = try verifier.current()
        guard identity != .adHoc, let dmg = release.dmg else { return nil }
        let bytes = try await Self.download(dmg, maximum:Self.limit, progress:progress)
        if let checksum = release.checksum {
            try Self.verifyChecksum(bytes, try await Self.download(checksum,maximum:4096))
        }
        let fm = FileManager.default
        let root = fm.temporaryDirectory.resolvingSymlinksInPath().appendingPathComponent("Mica-\(UUID().uuidString).noindex")
        let mount = root.appendingPathComponent("volume")
        let image = root.appendingPathComponent("Mica-macOS-arm64.dmg")
        try fm.createDirectory(at:mount,withIntermediateDirectories:true,attributes:[.posixPermissions:0o700])
        var mounted = false
        defer {
            if mounted {
                try? Self.run(Self.lsregister,["-u",mount.appendingPathComponent("Mica.app").path])
                try? Self.run("/usr/bin/hdiutil",["detach",mount.path])
            }
            try? fm.removeItem(at:root)
        }
        try bytes.write(to:image)
        try Task.checkCancellation()
        try Self.run("/usr/bin/hdiutil",["attach","-readonly","-nobrowse","-noautoopen","-mountpoint",mount.path,image.path])
        mounted = true
        let source = mount.appendingPathComponent("Mica.app")
        try validate(source,release:release,identity:identity)
        try Task.checkCancellation()
        let target = Bundle.main.bundleURL
        let directory = target.deletingLastPathComponent()
        guard fm.isWritableFile(atPath:directory.path), !fm.fileExists(atPath:target.path + ".old") else {
            let manual = fm.temporaryDirectory.appendingPathComponent("Mica-\(UUID().uuidString).dmg")
            try fm.moveItem(at:image,to:manual)
            return manual
        }
        let work = directory.appendingPathComponent(".mica-\(UUID().uuidString).noindex")
        let staged = work.appendingPathComponent("Mica.app")
        try fm.createDirectory(at:work,withIntermediateDirectories:false,attributes:[.posixPermissions:0o700])
        do {
            try Self.run("/usr/bin/ditto",[source.path,staged.path])
            try validate(staged,release:release,identity:identity)
            try Task.checkCancellation()
            return staged
        } catch {
            Self.discard(staged)
            throw error
        }
    }

    static let lsregister = "/System/Library/Frameworks/CoreServices.framework/Frameworks/LaunchServices.framework/Support/lsregister"
    static func discard(_ staged:URL) {
        if staged.pathExtension == "dmg" {
            try? FileManager.default.removeItem(at:staged)
            return
        }
        try? run(lsregister,["-u",staged.path])
        let work = staged.deletingLastPathComponent()
        if work.pathExtension == "noindex" { try? FileManager.default.removeItem(at:work) }
    }

    static func handoff(_ staged: URL) throws {
        let process = Process()
        process.executableURL = URL(fileURLWithPath:"/bin/bash")
        process.arguments = ["-c",replace,"mica-update",String(getpid()),Bundle.main.bundlePath,staged.path,staged.deletingLastPathComponent().path]
        process.standardInput = FileHandle.nullDevice
        process.standardOutput = FileHandle.nullDevice
        process.standardError = FileHandle.nullDevice
        try process.run()
    }
}
