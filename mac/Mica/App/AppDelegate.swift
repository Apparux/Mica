import AppKit
import os

@MainActor final class AppDelegate: NSObject, NSApplicationDelegate, NSMenuDelegate {
    private let item = NSStatusBar.system.statusItem(withLength: NSStatusItem.squareLength)
    private let permission = NSMenuItem()
    private let disable = NSMenuItem()
    private let quit = NSMenuItem()
    private let hotkeys = GlobalHotkeyManager()
    private let logger = Logger(subsystem: "io.github.dark-hxx.Mica", category: "Hotkeys")
    private lazy var guide = PermissionGuideWindowController { [weak self] in self?.restart() }

    func applicationDidFinishLaunching(_ notification: Notification) {
        let config = AppConfig.shared
        config.applyTheme()
        let icon = NSImage(systemSymbolName: "camera.viewfinder", accessibilityDescription: "Mica")
        icon?.isTemplate = true
        item.button?.image = icon

        let menu = NSMenu()
        menu.delegate = self
        permission.target = self
        permission.action = #selector(showGuide)
        disable.target = self
        disable.action = #selector(toggleHotkeys)
        quit.action = #selector(NSApplication.terminate(_:))
        quit.keyEquivalent = "q"
        menu.items = [permission, disable, .separator(), quit]
        item.menu = menu
        NotificationCenter.default.addObserver(self, selector: #selector(refreshMenu),
                                               name: .micaLanguageDidChange, object: nil)
        hotkeys.onTrigger = { [weak self] action in self?.handle(action) }
        hotkeys.onConflict = { [weak self] keys in self?.warn(keys) }
        hotkeys.registerHotkeys()
        refreshMenu()

        if CommandLine.arguments.contains("--s0-preview") {
            do { try S0AnnotationPreview.showWindow() }
            catch { NSApp.presentError(error) }
            return
        }
        if CommandLine.arguments.contains("--recheck") || (!config.onboardingShown && !PermissionState.granted) {
            showGuide()
        }
    }

    func menuNeedsUpdate(_ menu: NSMenu) { refreshMenu() }

    @objc private func refreshMenu() {
        permission.title = L10n.tr("MAC_PERM_MENU_WARN")
        permission.isHidden = PermissionState.granted
        disable.title = L10n.tr("M_DISABLE_HK")
        disable.state = hotkeys.isTemporarilyDisabled ? .on : .off
        quit.title = L10n.tr("M_EXIT")
    }

    @objc private func showGuide() {
        AppConfig.shared.onboardingShown = true
        guide.present()
    }

    private func restart() {
        let disabled = hotkeys.isTemporarilyDisabled
        hotkeys.isTemporarilyDisabled = true
        Task {
            do { try await PermissionState.restart() }
            catch {
                hotkeys.isTemporarilyDisabled = disabled
                NSApp.presentError(error)
            }
        }
    }

    @objc private func toggleHotkeys() {
        hotkeys.isTemporarilyDisabled.toggle()
        refreshMenu()
    }

    private func handle(_ action: HotkeyAction) {
        guard PermissionState.granted else {
            showGuide()
            return
        }
        logger.notice("Hotkey triggered: \(action.rawValue, privacy: .public)")
    }

    private func warn(_ keys: [String]) {
        let alert = NSAlert()
        alert.messageText = L10n.tr("HK_WARN_TITLE")
        alert.informativeText = L10n.tr("HK_WARN_HINT") + "\n\n" + keys.joined(separator: "\n")
        alert.addButton(withTitle: L10n.tr("OK_BTN"))
        NSApp.activate()
        alert.runModal()
    }
}
