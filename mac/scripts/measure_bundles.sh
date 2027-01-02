# Sourced by measure_s*.sh before creating either temporary bundle.
lsregister=/System/Library/Frameworks/CoreServices.framework/Frameworks/LaunchServices.framework/Support/lsregister
blank_dir="$dir/app.noindex"
blank="$blank_dir/BlankMenuApp.app/Contents"
cleanup_bundles() {
    "$lsregister" -u "$blank_dir/BlankMenuApp.app" >/dev/null 2>&1 || true
    "$lsregister" -u build/mac/selftest.noindex/Mica.app >/dev/null 2>&1 || true
    rm -rf "$blank_dir" build/mac/selftest.noindex
}
trap cleanup_bundles EXIT
bash mac/scripts/build_app.sh --selftest

build_blank_menu() {
mkdir -p "$blank/MacOS"
cat > "$blank_dir/BlankMenuApp.swift" <<'SWIFT'
import AppKit
@MainActor final class Delegate: NSObject, NSApplicationDelegate {
    private let item = NSStatusBar.system.statusItem(withLength: NSStatusItem.squareLength)
    func applicationDidFinishLaunching(_ notification: Notification) {
        let icon = NSImage(systemSymbolName: "camera.viewfinder", accessibilityDescription: "Blank")
        icon?.isTemplate = true
        item.button?.image = icon
    }
}
MainActor.assumeIsolated {
    let app = NSApplication.shared
    app.setActivationPolicy(.accessory)
    let delegate = Delegate()
    app.delegate = delegate
    withExtendedLifetime(delegate) { app.run() }
}
SWIFT
cat > "$blank/Info.plist" <<'PLIST'
<plist version="1.0"><dict>
<key>CFBundleExecutable</key><string>BlankMenuApp</string><key>CFBundleIdentifier</key><string>io.github.dark-hxx.Mica.BlankMenuApp</string>
<key>CFBundlePackageType</key><string>APPL</string><key>LSUIElement</key><true/>
</dict></plist>
PLIST
swiftc -O -swift-version 5 -target arm64-apple-macos14.0 "$blank_dir/BlankMenuApp.swift" -o "$blank/MacOS/BlankMenuApp"
codesign --force --sign - "$blank_dir/BlankMenuApp.app"
}
