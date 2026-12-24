import AppKit
import Carbon
import ImageIO
import UniformTypeIdentifiers

struct ProbeError: LocalizedError {
    let message: String
    init(_ message: String) { self.message = message }
    var errorDescription: String? { message }
}

struct Options {
    private var values = [String: String]()

    init() throws {
        var args = CommandLine.arguments.dropFirst().makeIterator()
        while let key = args.next() {
            if key == "--list-windows" || key == "--sample-ack" {
                values[key] = "true"
            } else {
                guard key.hasPrefix("--"), let value = args.next(), !value.hasPrefix("--")
                else { throw ProbeError("Missing value for \(key)") }
                values[key] = value
            }
        }
    }

    subscript(key: String) -> String? { values[key] }

    func positive(_ key: String, default fallback: Int) throws -> Int {
        guard let value = values[key] else { return fallback }
        guard let n = Int(value), n > 0 else { throw ProbeError("Expected positive integer for \(key)") }
        return n
    }

    // Launch Services does not preserve the terminal's working directory.
    static let directory = Bundle.main.bundleURL.deletingLastPathComponent()

    func output(_ key: String, default name: String) throws -> URL {
        let root = Self.directory.deletingLastPathComponent().deletingLastPathComponent()
        let result = values[key].map { URL(fileURLWithPath: $0, relativeTo: root).standardizedFileURL }
            ?? Self.directory.appendingPathComponent(name)
        let base = Self.directory.standardizedFileURL.path
        guard result.path == base || result.path.hasPrefix(base + "/") else {
            throw ProbeError("Keep probe output in \(base)")
        }
        return result
    }
}

func saveJSON(_ object: Any, to url: URL) throws {
    let data = try JSONSerialization.data(withJSONObject: object, options: [.prettyPrinted, .sortedKeys])
    try data.write(to: url, options: .atomic)
}

func savePNG(_ image: CGImage, to url: URL) throws {
    guard let target = CGImageDestinationCreateWithURL(url as CFURL, UTType.png.identifier as CFString, 1, nil)
    else { throw ProbeError("Cannot create \(url.path)") }
    CGImageDestinationAddImage(target, image, nil)
    guard CGImageDestinationFinalize(target) else { throw ProbeError("Cannot write \(url.path)") }
}

func milliseconds(_ start: UInt64, _ end: UInt64 = mach_continuous_time()) -> Double {
    var timebase = mach_timebase_info_data_t()
    mach_timebase_info(&timebase)
    return Double(end - start) * Double(timebase.numer) / Double(timebase.denom) / 1e6
}

@main @MainActor enum ProbeMain {
    private static var onPress: (() -> Void)?
    private static var hotKey: EventHotKeyRef?

    static func register(_ code: Int, action: @escaping () -> Void) throws {
        onPress = action
        var event = EventTypeSpec(eventClass: OSType(kEventClassKeyboard), eventKind: UInt32(kEventHotKeyPressed))
        let target = GetApplicationEventTarget()
        let installed = InstallEventHandler(target, { _, _, _ in
            MainActor.assumeIsolated { ProbeMain.onPress?() }
            return noErr
        }, 1, &event, nil, nil)
        guard installed == noErr else { throw ProbeError("InstallEventHandler: \(installed)") }
        let id = EventHotKeyID(signature: 0x4D494341, id: UInt32(code))
        let status = RegisterEventHotKey(UInt32(code), UInt32(controlKey | optionKey | shiftKey),
                                         id, target, 0, &hotKey)
        guard status == noErr else { throw ProbeError("RegisterEventHotKey: \(status)") }
    }

    static func fail(_ error: Error) -> Never {
        FileHandle.standardError.write(Data("MicaProbes: \(error.localizedDescription)\n".utf8))
        if NSApp != nil { NSAlert(error: error).runModal() }
        exit(1)
    }

    static func main() {
        do {
            let options = try Options()
            let probe = options["--probe"]
            switch probe {
            case "p5": try Probe5.run(options)
            case "p6": try Probe6.run(options)
            case "p1", "p2", "p3", "p4":
                let app = NSApplication.shared
                app.setActivationPolicy(.accessory)
                switch probe {
                case "p1": try Probe1.start(options)
                case "p2": try Probe2.start(options)
                case "p3": try Probe3.start(options)
                default:
                    Task {
                        do { try await Probe4.run(options); exit(0) }
                        catch { fail(error) }
                    }
                }
                app.run()
            default: throw ProbeError("Usage: MicaProbes --probe p1|p2|p3|p4|p5|p6")
            }
        } catch { fail(error) }
    }
}
