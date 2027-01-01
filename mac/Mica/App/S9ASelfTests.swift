#if MICA_SELF_TEST
import AppKit

@MainActor func checkS9A1() throws {
    let release = AppBundle.bundleURL.deletingLastPathComponent().deletingLastPathComponent()
        .appendingPathComponent("Mica.app/Contents")
    for path in ["Info.plist", "XPCServices/io.github.dark-hxx.Mica.OCRService.xpc/Contents/Info.plist"] {
        let data = try Data(contentsOf: release.appendingPathComponent(path))
        let info = try PropertyListSerialization.propertyList(from: data, format: nil) as! [String: Any]
        let environment = info["LSEnvironment"] as? [String: String]
        try requireAnnotation(environment?["MallocLargeCache"] == "0", path)
    }
    for lang in L10n.languages {
        let folder = release.appendingPathComponent("Resources/\(lang).lproj")
        let data = try Data(contentsOf: folder.appendingPathComponent("InfoPlist.strings"))
        let table = try PropertyListSerialization.propertyList(from: data, format: nil) as! [String: String]
        let localized = Bundle(url: folder)!
        for (key, source) in [("NSMicrophoneUsageDescription", "MAC_PLIST_MIC_USAGE"),
                              ("NSLocalNetworkUsageDescription", "MAC_PLIST_LOCAL_NET_USAGE")] {
            let value = localized.localizedString(forKey: source, value: nil, table: nil)
            try requireAnnotation(!value.isEmpty && value != source && table[key] == value, "\(lang) \(key)")
        }
    }
    let binary = try Data(contentsOf: release.appendingPathComponent("MacOS/Mica"))
    for marker in ["SelfTests", "SELF_TEST_OK", "DESKTOP_OK", "--self-test", "--measure-s", "measureEditing", "checkS9A"] {
        try requireAnnotation(binary.range(of: Data(marker.utf8)) == nil, "Release leaked \(marker)")
    }
    print("S9A1 release MallocLargeCache=0 main+XPC languages=8 privacy=16 markers=0")
}
#endif
