import Foundation

struct FileNaming {
    static let templates = [
        "Mica_yyyy-MM-dd_HH-mm-ss", "Mica_yyyyMMdd_HHmmss",
        "Screenshot_yyyy-MM-dd_HH-mm-ss", "Screenshot_yyyyMMdd_HHmmss",
        "yyyy-MM-dd_HH-mm-ss", "yyyyMMdd_HHmmss", "yyyyMMddHHmmss"
    ]

    let baseName: String
    let savePath: String

    init(defaults: UserDefaults, window: WindowCandidate?, date: Date = Date()) {
        let prefix = window.flatMap { candidate -> String? in
            guard defaults.bool(forKey: "app_name") else { return nil }
            let useTitle = defaults.integer(forKey: "app_title") != 0 && !candidate.title.isEmpty
            return Self.sanitizeAppPrefix(useTitle ? candidate.title : candidate.ownerName)
        } ?? ""
        let template = defaults.string(forKey: "file_name")
        let name = Self.templates.first { $0 == template } ?? Self.templates[0]
        let formatter = DateFormatter()
        formatter.locale = Locale(identifier: "en_US_POSIX")
        formatter.dateFormat = name.replacingOccurrences(of: "Mica", with: "'Mica'")
            .replacingOccurrences(of: "Screenshot", with: "'Screenshot'")
        baseName = (prefix.isEmpty ? "" : prefix + "_") + formatter.string(from: date)
        savePath = defaults.string(forKey: "save_dir")!
    }

    static func sanitizeAppPrefix(_ raw: String) -> String {
        let trimmed = raw.trimmingCharacters(in: .whitespacesAndNewlines)
        let strip = [".app", ".exe"].contains(trimmed.suffix(4).lowercased())
        let forbidden = CharacterSet(charactersIn: "<>:\"/\\|?*")
        var result = ""
        var gap = false
        for scalar in trimmed.dropLast(strip ? 4 : 0).unicodeScalars {
            if scalar.value < 32 || forbidden.contains(scalar) { continue }
            if scalar.properties.isWhitespace {
                gap = !result.isEmpty
                continue
            }
            if result.isEmpty && scalar == "." { continue }
            if result.utf16.count + (gap ? 1 : 0) + scalar.utf16.count > 40 { break }
            if gap { result.append(" ") }
            gap = false
            result.unicodeScalars.append(scalar)
        }
        return result.trimmingCharacters(in: CharacterSet(charactersIn: ". "))
    }

    func directory(lastPath: String = "") throws -> URL {
        let manager = FileManager.default
        if !lastPath.isEmpty, (try? URL(filePath: lastPath).resourceValues(forKeys: [.isDirectoryKey]))?.isDirectory == true {
            return URL(filePath: lastPath, directoryHint: .isDirectory)
        }
        if !savePath.isEmpty {
            let dir = URL(filePath: savePath, directoryHint: .isDirectory)
            try manager.createDirectory(at: dir, withIntermediateDirectories: true)
            return dir
        }
        let dir = URL.downloadsDirectory.appending(path: "Mica/Screenshots", directoryHint: .isDirectory)
        do {
            try manager.createDirectory(at: dir, withIntermediateDirectories: true)
            return dir
        } catch {
            return .picturesDirectory
        }
    }

    @MainActor func recordingDirectory() -> URL {
        let path = [RecordConfig.current.directory, savePath].first { !$0.isEmpty }
        let directory = path.map { URL(filePath: $0, directoryHint: .isDirectory) }
            ?? URL.downloadsDirectory.appending(path: "Mica/Recordings", directoryHint: .isDirectory)
        do {
            try FileManager.default.createDirectory(at: directory, withIntermediateDirectories: true)
            return FileManager.default.isWritableFile(atPath: directory.path) ? directory : .moviesDirectory
        } catch {
            return .moviesDirectory
        }
    }

    static func resolveUniqueFileURL(dir: URL, baseName: String, ext: String) throws -> URL {
        for index in 1...99 {
            let name = index == 1 ? baseName : "\(baseName)_\(index)"
            let url = dir.appendingPathComponent(name).appendingPathExtension(ext)
            if !FileManager.default.fileExists(atPath: url.path) { return url }
        }
        throw CocoaError(.fileWriteFileExists, userInfo: [NSURLErrorKey: dir])
    }
}
