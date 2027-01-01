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

@MainActor func checkS9A2() async throws {
    let original = AppConfig.shared.lang
    let guide = PermissionGuideWindowController {}
    defer {
        guide.close()
        PermissionState.simulated = nil
        AppConfig.shared.lang = original
    }
    try requireAnnotation(!PermissionState.isAppReplaced, "launch stat identity")
    var issues = [String]()
    for lang in L10n.languages {
        AppConfig.shared.lang = lang
        for mask in 0..<8 {
            PermissionState.simulated = (mask & 1 != 0, mask & 2 != 0, mask & 4 != 0 ? .authorized : .denied, false, false)
            guide.refresh()
            for (index, row) in guide.rows.enumerated() {
                let off = index == 2 ? "MAC_PERM_REFUSED" : "MAC_PERM_OFF"
                let key = mask & (1 << index) != 0 ? "MAC_PERM_STATUS_OK" : off
                try requireAnnotation(row.status.stringValue == L10n.tr(key) && row.action.isEnabled &&
                                      row.action.accessibilityLabel()?.contains(row.heading.stringValue) == true &&
                                      row.action.nextKeyView != nil, "permission row \(lang) \(mask) \(index)")
            }
            checkS7LocalizedView(guide.window!.contentView!, path: "\(lang)/permissions/\(mask)", issues: &issues)
        }
        for replaced in [true, false] {
            PermissionState.simulated = (true, true, .notDetermined, !replaced, replaced)
            guide.refresh()
            try requireAnnotation(!guide.warning.isHidden &&
                guide.warning.stringValue == L10n.tr(replaced ? "MAC_PERM_CHANGED" : "MAC_PERM_TEMP") &&
                guide.rows.allSatisfy { !$0.action.isEnabled }, "deployment state \(lang)")
            checkS7LocalizedView(guide.window!.contentView!, path: "\(lang)/install", issues: &issues)
        }
        for kind in GuidePermission.allCases {
            let panel = PermissionDockPanel(kind) {}
            checkS7LocalizedView(panel.contentView!, path: "\(lang)/dock/\(kind)", issues: &issues)
            panel.testStart()
            try requireAnnotation(panel.polling, "dock poll")
            panel.close()
            try requireAnnotation(!panel.polling, "dock close")
        }
    }
    try requireAnnotation(issues.isEmpty, issues.prefix(8).joined(separator: "\n"))
    let visible = CGRect(x: -1440, y: 25, width: 1440, height: 850)
    let size = CGSize(width: 200, height: 210)
    for (x, expected) in [(-1280, -550), (-760, -970)] {
        let settings = CGRect(x: x, y: 100, width: 720, height: 700)
        let pt = PermissionDockPanel.origin(settings: settings, visible: visible, size: size)
        try requireAnnotation(pt.x == CGFloat(expected) && visible.contains(CGRect(origin: pt, size: size)), "dock side")
    }
    let narrow = PermissionDockPanel.origin(settings: visible, visible: visible, size: size)
    try requireAnnotation(narrow.x == visible.minX, "narrow sidebar")
    var refreshed = 0
    let panel = PermissionDockPanel(.screen) { refreshed += 1 }
    panel.testStart()
    panel.testComplete()
    try requireAnnotation(panel.polling && refreshed == 1, "green success state")
    try await Task.sleep(for: .seconds(1))
    try requireAnnotation(!panel.polling, "automatic timer release")
    print("S9A2 languages=8 permission_states=64 deployment=16 dock_layouts=24 sides=right,left,sidebar timers=0")
}
#endif
