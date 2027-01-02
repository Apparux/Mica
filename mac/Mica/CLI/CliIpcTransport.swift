import CryptoKit
import Darwin
import Foundation

enum CliIpcTransport {
    struct Request: Codable {
        let arguments: [String]
        let cwd: String
        var mcpClient: String?
    }

    static func socketPath(suite: String? = nil) -> String {
        let name = suite.map {
            "mica." + SHA256.hash(data: Data($0.utf8)).prefix(10).map { String(format: "%02x", $0) }.joined()
        } ?? "io.github.dark-hxx.Mica.ipc.\(getuid())"
        return FileManager.default.temporaryDirectory.appendingPathComponent(name + ".sock").path
    }

    static func acceptsCurrentUser(_ descriptor: Int32) -> Bool {
        var user = uid_t.zero, group = gid_t.zero
        return getpeereid(descriptor, &user, &group) == 0 && user == getuid()
    }

    private static func endpoint(_ path: String, server: Bool) throws -> Int32 {
        var address = sockaddr_un()
        address.sun_family = sa_family_t(AF_UNIX)
        address.sun_len = UInt8(MemoryLayout<sockaddr_un>.size)
        guard path.utf8.count < MemoryLayout.size(ofValue: address.sun_path) else { throw POSIXError(.ENAMETOOLONG) }
        withUnsafeMutableBytes(of: &address.sun_path) { dest in
            dest.copyBytes(from: path.utf8)
        }
        let fd = socket(AF_UNIX, SOCK_STREAM, 0)
        guard fd >= 0 else { throw POSIXError(.EIO) }
        _ = fcntl(fd, F_SETFD, FD_CLOEXEC)
        let result = withUnsafePointer(to: &address) {
            $0.withMemoryRebound(to: sockaddr.self, capacity: 1) {
                let size = socklen_t(MemoryLayout<sockaddr_un>.size)
                return server ? bind(fd, $0, size) : connect(fd, $0, size)
            }
        }
        guard result == 0 else {
            let reason = POSIXErrorCode(rawValue: errno) ?? .EIO
            close(fd)
            throw POSIXError(reason)
        }
        return fd
    }

    static func listen(suite: String?) throws -> Int32 {
        let path = socketPath(suite: suite)
        if FileManager.default.fileExists(atPath: path) {
            do {
                close(try endpoint(path, server: false))
                throw POSIXError(.EADDRINUSE)
            } catch let error as POSIXError where error.code == .ECONNREFUSED {
                unlink(path)
            }
        }
        let fd = try endpoint(path, server: true)
        guard chmod(path, 0o600) == 0, Darwin.listen(fd, 16) == 0, fcntl(fd, F_SETFL, O_NONBLOCK) == 0 else {
            close(fd)
            unlink(path)
            throw POSIXError(.EIO)
        }
        return fd
    }

    private static func configure(_ fd: Int32, timeout: Int) {
        var one: Int32 = 1
        var interval = timeval(tv_sec: timeout, tv_usec: 0)
        setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &one, socklen_t(MemoryLayout<Int32>.size))
        for key in [SO_RCVTIMEO, SO_SNDTIMEO] {
            setsockopt(fd, SOL_SOCKET, key, &interval, socklen_t(MemoryLayout<timeval>.size))
        }
    }

    private static func send<T: Encodable>(_ object: T, to fd: Int32) throws {
        var data = try JSONEncoder().encode(object)
        data.append(10)
        try data.withUnsafeBytes { bytes in
            var offset = 0
            while offset < bytes.count {
                let size = Darwin.send(fd, bytes.baseAddress! + offset, bytes.count - offset, 0)
                guard size > 0 else { throw POSIXError(.EPIPE) }
                offset += size
            }
        }
    }

    private static func receive<T: Decodable>(_ type: T.Type, on fd: Int32, limit: Int) throws -> T {
        var data = Data()
        var buffer = [UInt8](repeating: 0, count: 8192)
        while data.last != 10 {
            let count = recv(fd, &buffer, buffer.count, 0)
            guard count > 0, data.count + count <= limit else { throw POSIXError(.EIO) }
            data.append(contentsOf: buffer.prefix(count))
        }
        return try JSONDecoder().decode(type, from: data)
    }

    static func request(_ command: CliCommand, suite: String?) throws -> CliReply? {
        let fd: Int32
        do { fd = try endpoint(socketPath(suite: suite), server: false) }
        catch let error as POSIXError where [.ENOENT,.ECONNREFUSED].contains(error.code) { return nil }
        defer { close(fd) }
        guard acceptsCurrentUser(fd) else { throw POSIXError(.EPERM) }
        configure(fd, timeout: 3750)
        try send(Request(arguments: command.argv, cwd: command.cwd, mcpClient: command.mcpClient), to: fd)
        return try receive(CliReply.self, on: fd, limit: 16 << 20)
    }

    @MainActor static func forward(_ command: CliCommand, suite: String?) async throws -> CliReply {
        func call() async throws -> CliReply? {
            try await Task.detached { try request(command, suite: suite) }.value
        }
        if let reply = try await call() { return reply }
        if command.name == "status" { return CliEntry.status(running: false) }
        if ["quit","exit"].contains(command.name) { throw CliReply.error(.notRunning, "not_running", "Mica is not running") }
        if command.name == "record", command.has("status") || command.has("stop") {
            throw CliReply.error(.nothing, "no_recording", "No recording")
        }
        let app = CliEntry.applicationBundlePath()
        let process = Process()
        process.executableURL = URL(fileURLWithPath: "/usr/bin/open")
        let extra = suite.map { ["--defaults-suite", $0] } ?? []
        process.arguments = ["-g","-a",app.path] + (suite == nil ? [] : ["-n"]) + ["--args"] + extra +
            (command.has("once") ? ["-mica-once"] : [])
        try process.run()
        process.waitUntilExit()
        guard process.terminationStatus == 0 else { throw CliReply.error(.failure, "spawn", "Cannot launch Mica") }
        let deadline = ContinuousClock.now + .seconds(8)
        repeat {
            try await Task.sleep(for: .milliseconds(50))
            if let reply = try await call() { return reply }
        } while ContinuousClock.now < deadline
        throw CliReply.error(.failure, "start_failed", "Mica did not start")
    }

    final class Server {
        let source: DispatchSourceRead
        let path: String

        init(suite: String?, afterReply: @escaping @MainActor (String) -> Void = { _ in },
             handle: @escaping @MainActor (CliCommand) async throws -> CliReply) throws {
            let fd = try listen(suite: suite)
            path = socketPath(suite: suite)
            source = DispatchSource.makeReadSource(fileDescriptor: fd, queue: .global())
            source.setCancelHandler { close(fd) }
            source.setEventHandler {
                let client = accept(fd, nil, nil)
                guard client >= 0 else { return }
                guard acceptsCurrentUser(client) else { close(client); return }
                _ = fcntl(client, F_SETFL, 0)
                _ = fcntl(client, F_SETFD, FD_CLOEXEC)
                Task.detached {
                    defer { close(client) }
                    configure(client, timeout: 5)
                    var commandName = ""
                    let result: CliReply
                    do {
                        let packet = try receive(Request.self, on: client, limit: 256 << 10)
                        var command = try CliCommand(packet.arguments, cwd: packet.cwd)
                        command.mcpClient = packet.mcpClient
                        commandName = command.name
                        result = try await handle(command)
                    } catch let reply as CliReply { result = reply }
                    catch { result = .error(.failure, "failed", error.localizedDescription) }
                    try? send(result, to: client)
                    await afterReply(commandName)
                }
            }
            source.resume()
        }

        deinit {
            source.cancel()
            unlink(path)
        }
    }
}
