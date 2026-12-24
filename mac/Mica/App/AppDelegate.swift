import AppKit

@MainActor final class AppDelegate: NSObject, NSApplicationDelegate {
    private let item = NSStatusBar.system.statusItem(withLength: NSStatusItem.squareLength)

    func applicationDidFinishLaunching(_ notification: Notification) {
        item.button?.image = NSImage(systemSymbolName: "camera.viewfinder", accessibilityDescription: "Mica")
        let menu = NSMenu()
        menu.addItem(withTitle: "预览首个标注图形", action: #selector(preview), keyEquivalent: "").target = self
        menu.addItem(.separator())
        menu.addItem(withTitle: "退出", action: #selector(NSApplication.terminate(_:)), keyEquivalent: "q")
        item.menu = menu
        if CommandLine.arguments.contains("--s0-preview") { preview() }
    }

    @objc private func preview() {
        do { try S0AnnotationPreview.showWindow() }
        catch { NSApp.presentError(error) }
    }
}
