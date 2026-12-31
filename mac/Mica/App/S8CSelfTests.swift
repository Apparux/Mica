#if MICA_SELF_TEST
import AppKit
import Darwin
import Foundation
import MicaCore

@MainActor func checkS8C1(suite: String) async throws {
    try requireAnnotation(CliExitCode.allCases.map(\.rawValue) == Array(0...8) &&
                          CliExitCode.hotkey.rawValue == 5 && CliExitCode.timeout.rawValue == 7, "CLI exit codes")
    for code in CliExitCode.allCases.dropFirst() {
        let reply = CliReply.error(code, "example", "blocked\n")
        let data = try JSONSerialization.jsonObject(with: Data(reply.json.utf8)) as! NSDictionary
        try requireAnnotation(data["ok"] as? Bool == false && data["code"] as? Int32 == code.rawValue &&
                              data["message"] as? String == "blocked" && data["error"] as? String == "example", "error schema")
    }
    try requireAnnotation(CliConfig.cliCapture, "CLI capture defaults to enabled in isolated suite")

    let ordinary = ["/Applications/Mica.app/Contents/MacOS/Mica", "status"]
    let launchInjected = ["/Applications/Mica.app/Contents/MacOS/Mica", "-psn_0_12345", "-AppleLanguages", "en"]
    let internalLaunch = ["/Applications/Mica.app/Contents/MacOS/Mica", "--defaults-suite", suite, "--self-test", "s8c1"]
    try requireAnnotation(CliEntry.arguments(ordinary) != nil, "CLI command dispatches before NSApplication")
    try requireAnnotation(CliEntry.arguments(launchInjected) == nil, "LaunchServices and AppKit arguments stay on GUI path")
    try requireAnnotation(CliEntry.arguments(internalLaunch) == nil, "test suite arguments stay on GUI path")
    try requireAnnotation(CliIpcTransport.socketPath(suite: suite) != CliIpcTransport.socketPath(),
                          "defaults suite isolates IPC socket")

    let temporary = FileManager.default.temporaryDirectory.appendingPathComponent("mica-s8c1-\(UUID().uuidString)")
    try FileManager.default.createDirectory(at: temporary, withIntermediateDirectories: true)
    defer { try? FileManager.default.removeItem(at: temporary) }
    let executableLink = temporary.appendingPathComponent("mica")
    try FileManager.default.createSymbolicLink(at: executableLink,
                                                withDestinationURL: URL(fileURLWithPath: CommandLine.arguments[0]))
    let resolved = CliEntry.applicationBundlePath(for: executableLink.path)
    let realBundle = CliEntry.applicationBundlePath(for: CommandLine.arguments[0])
    try requireAnnotation(resolved.standardizedFileURL == realBundle.standardizedFileURL,
                          "CLI symlink resolves to the actual app bundle")

    let sourcePath = temporary.appendingPathComponent("source.png")
    let outputPath = temporary.appendingPathComponent("annotated.png")
    guard let pixels = OwnedImg(width: 96, height: 72) else {
        throw AnnotationFailure(check: "S8C1 source image allocation")
    }
    DrawQueue.sync {
        pixels.withSurf { surface in
            for x in 0..<96 {
                d_fill(&surface, RECT(left: Int32(x), top: 0, right: Int32(x + 1), bottom: 72), UInt32(x * 2) * 0x010101)
            }
        }
    }
    let space = CGColorSpace(name: CGColorSpace.sRGB)!
    guard let base = MicaSurface.makeCGImage(from: pixels, colorSpace: space) else {
        throw AnnotationFailure(check: "S8C1 source image render")
    }
    try MicaSurface.writeImage(base, format: .png, to: sourcePath)
    let operations = #"[{"type":"rect","x":2,"y":2,"width":24,"height":18,"color":"red"},{"type":"ellipse","x":12,"y":12,"w":22,"h":20},{"type":"line","x1":2,"y1":45,"x2":30,"y2":52},{"type":"arrow","x1":15,"y1":45,"x2":40,"y2":58},{"type":"highlight","x":4,"y":5,"width":12,"height":8},{"type":"marker","points":[[2,20],[20,25],[40,20]]},{"type":"pen","points":[[3,60],[45,62]]},{"type":"mosaic","x":5,"y":5,"width":20,"height":20},{"type":"blur","x":25,"y":14,"width":18,"height":18},{"type":"spot","x":30,"y":25,"width":10,"height":10},{"type":"number","x":60,"y":28,"value":3,"text":"Step","card":true},{"type":"text","x":35,"y":50,"text":"Mica"}]"#
    for flag in ["-AppleLanguages", "-NSDocumentRevisionsDebugMode", "-NSFoo", "-hotkey", "-psn_0_1"] {
        try requireAnnotation(CliEntry.arguments(["mica",flag,"YES"]) == nil, "GUI launch: \(flag)")
    }
    func check(_ input: [String], _ code: CliExitCode, _ keys: [String]) async throws {
        let reply = try await CliApplication.execute(CliCommand(input + ["--json"]))
        let object = try JSONSerialization.jsonObject(with: Data(reply.json.utf8)) as! NSDictionary
        try requireAnnotation(reply.code == code && keys.allSatisfy { object[$0] != nil }, "CLI \(input[0]) \(reply.code)")
    }
    for name in CliCommand.usage.keys { try await check([name, "--help"], .success, ["help"]) }
    try await check(["status"], .notRunning, ["running","version","ocr_installed","cli_capture","exe"])
    try await check(["monitors"], .success, ["ok","monitors"])
    try await check(["windows","--filter","Mica"], .success, ["ok","windows"])
    try await check(["translate","--list"], .success, ["services"])
    try await check(["translate","--text",""], .nothing, ["error"])
    try await check(["translate","--text","a","--service","17"], .failure, ["error"])
    try await check(["annotate","--image",sourcePath.path,"--ops","{}"], .usage, ["error"])
    try await check(["ocr","--image",sourcePath.path], .nothing, ["blocks","width","height","read_ms"])
    try await check(["privacy","--image",sourcePath.path,"--out",outputPath.path], .success, ["boxes","masks","path"])
    let ops = try JSONSerialization.jsonObject(with: Data(operations.utf8)) as! [NSDictionary]
    for op in ops {
        let spec = try JSONSerialization.data(withJSONObject: [op])
        try await check(["annotate","--image",sourcePath.path,"--ops",String(decoding: spec, as: UTF8.self),
                         "--out",outputPath.path], .success, ["path","applied","width","height"])
        let actual = try CliCommand.load(outputPath).img
        let reference = try CliCommand.load(sourcePath).img
        let changed = withExtendedLifetime((actual, reference)) {
            memcmp(actual.raw.px, reference.raw.px, 96 * 72 * 4) != 0
        }
        try requireAnnotation(changed, "annotation pixels: \(op)")
    }
    try await check(["annotate","--image",sourcePath.path,"--ops",operations,"--beautify","ocean",
                     "--out",outputPath.path], .success, ["applied"])
    let result = try CliCommand.load(outputPath).img
    try requireAnnotation(result.raw.w > 96 && result.raw.h > 72, "beautify adds padding")
    print("PASS offline JSON, OCR, privacy, translation, 10 annotation types + aliases and beauty pixels")

    let listener = try CliIpcTransport.listen(suite: suite)
    let path = CliIpcTransport.socketPath(suite: suite)
    let permissions = try FileManager.default.attributesOfItem(atPath: path)[.posixPermissions] as? NSNumber
    try requireAnnotation(permissions?.intValue == 0o600, "Unix socket is user-private")
    close(listener)
    unlink(path)
    var pair = [Int32](repeating: -1, count: 2)
    let connected = pair.withUnsafeMutableBufferPointer { socketpair(AF_UNIX, SOCK_STREAM, 0, $0.baseAddress!) == 0 }
    try requireAnnotation(connected, "Unix socketpair creation")
    defer { close(pair[0]); close(pair[1]) }
    try requireAnnotation(CliIpcTransport.acceptsCurrentUser(pair[0]), "Unix peer UID matches current user")
}

@MainActor func checkS8C2(suite: String) async throws {
    let home = FileManager.default.temporaryDirectory.appendingPathComponent(UUID().uuidString)
    let fm = FileManager.default
    defer { try? fm.removeItem(at:home) }
    let install = AgentInstallation(home:home,localBin:home,path:"")
    try install.toggleLink()
    try requireAnnotation(install.linked(install.link), "CLI symlink")
    try install.toggleLink()
    try requireAnnotation(!fm.fileExists(atPath:install.link.path),"CLI uninstall")
    let all = Array(AgentInstallation.clients.indices)
    let skill = try Data(contentsOf:Bundle.main.bundleURL.appendingPathComponent("Contents/Resources/SKILL.md"))
    try install.sync(all,install:true)
    try Data().write(to:install.skill(1))
    try install.sync([1],install:true)
    for index in all {
        let bytes = try Data(contentsOf:install.skill(index))
        try requireAnnotation(bytes == skill,"Skill install \(index)")
    }
    try install.sync(all,install:false)
    try requireAnnotation(all.allSatisfy { !fm.fileExists(atPath:install.skill($0).path) },"Skill uninstall")

    let delegate = AppDelegate()
    let board = NSPasteboard.withUniqueName()
    delegate.cliBoard = board
    defer {
        board.releaseGlobally()
        delegate.cliServer = nil
        delegate.settings?.close()
        delegate.translateWindow?.close()
        delegate.ensurePinManager().closeAll(preservingEdits:false)
        AppConfig.shared.defaults.removeObject(forKey:"cli_capture")
    }
    delegate.cliServer = try CliIpcTransport.Server(suite:suite) { [weak delegate] cmd in
        guard let delegate else { throw CliReply.cancelled }
        return try await delegate.dispatchCli(cmd)
    }
    @discardableResult func send(_ input:[String], _ expected:CliExitCode = .success) async throws -> NSDictionary {
        let command = try CliCommand(input + ["--json"])
        guard let reply = try await Task.detached(operation:{ try CliIpcTransport.request(command,suite:suite) }).value else {
            throw AnnotationFailure(check:"IPC server unavailable")
        }
        try requireAnnotation(reply.code == expected,"IPC \(input) \(reply.json)")
        return try JSONSerialization.jsonObject(with:Data(reply.json.utf8)) as! NSDictionary
    }
    try await send(["start"])
    let status = try await send(["status"])
    try requireAnnotation(status["running"] as? Bool == true,"IPC status")
    try await send(["settings","agent"])
    try requireAnnotation(delegate.settings?.window?.contentView is AgentSettingsView,"agent page")
    delegate.settings?.close()
    try await send(["translate","--window"])
    delegate.translateWindow?.close()
    try await send(["ruler","--hide"])
    try await send(["ruler","--cross-hide"])
    try await send(["clipboard","--text"],.nothing)
    board.setString("hello",forType:.string)
    let text = try await send(["clipboard","--text"])
    try requireAnnotation(text["text"] as? String == "hello","clipboard IPC")
    let image = OwnedImg(width:72,height:64)!
    let picture = MicaSurface.makeCGImage(from:image,colorSpace:CGColorSpaceCreateDeviceRGB())!
    try MicaSurface.copyToPasteboard(picture,pointSize:CGSize(width:72,height:64),to:board)
    let url = home.appendingPathComponent("image.png")
    try await send(["clipboard","--save",url.path])
    var manual = false
    delegate.ensurePinManager().onManualClose = { _ in manual = true }
    let pin = try await send(["pin",url.path,"--pos","12,45"])
    let list = try await send(["pin","--list"])
    try requireAnnotation((list["pins"] as? [NSDictionary])?.first?["click_through"] != nil,"pin schema")
    try await send(["pin","--close",String(pin["id"] as! Int)])
    try await send(["pin"])
    try await send(["pin","--close","all"])
    try requireAnnotation(!manual && delegate.ensurePinManager().count == 0,"CLI close must bypass shelf")
    try await send(["record","--status"],.nothing)
    try await send(["record","--stop"],.nothing)
    CliConfig.cliCapture = false
    for name in ["capture","ocr","privacy","scroll","record"] {
        try await send([name,"--full"] + (name == "record" ? ["--start"] : []),.forbidden)
    }
    CliConfig.cliCapture = true
    if !PermissionState.accessibilityGranted {
        let error = try await send(["scroll","--rect","0,0,120,120"],.failure)
        try requireAnnotation(error["error"] as? String == "scroll_input_failed","AX boundary")
    }
    if PermissionState.granted {
        let area = ["--rect","0,0,128,96"]
        let shot = try await send(["capture"] + area + ["--out",url.path,"--max-width","64"])
        try requireAnnotation(shot["width"] as? Int == 64 && shot["saved"] as? Bool == true,"CLI capture output")
        try await send(["privacy"] + area + ["--out",url.path])
        try await send(["pick","--wait","--timeout","1"],.timeout)
        let cancel = Task { @MainActor in
            while delegate.coordinator.session.onSelectionOutput == nil { await Task.yield() }
            delegate.coordinator.session.teardown()
        }
        try await send(["capture","--wait","--timeout","5"],.cancelled)
        await cancel.value
        try await send(["record","--duration","1","--format","gif","--out",home.appendingPathComponent("short.gif").path] + area)
        try await send(["record","--start","--out",home.appendingPathComponent("short.mp4").path] + area)
        try await send(["record","--status"])
        try await Task.sleep(for:.seconds(1))
        try await send(["record","--stop"])
        print("PASS live capture, privacy, pick timeout, cancellation, synchronous GIF and async MP4")
    }
    if !PermissionState.granted { print("Screen recording permission unavailable, desktop paths require manual review") }
    try await send(["quit"])
    try await send(["exit"])
    print("PASS isolated Unix IPC, named pasteboard, pin close without shelf, 6 Skill installs and CLI link")
}
#endif
