import AppKit

@MainActor final class AppDelegate: NSObject, NSApplicationDelegate, NSMenuDelegate {
    private let item = NSStatusBar.system.statusItem(withLength: NSStatusItem.squareLength)
    private let screenshot = NSMenuItem()
    private let quick = NSMenuItem()
    private let delay = NSMenuItem()
    private let picker = NSMenuItem()
    private let permission = NSMenuItem()
    private let disable = NSMenuItem()
    private let quit = NSMenuItem()
    private let hotkeys = GlobalHotkeyManager()
    private let coordinator = CaptureCoordinator()
    private lazy var guide = PermissionGuideWindowController { [weak self] in self?.restart() }

    func applicationDidFinishLaunching(_ notification: Notification) {
        let config = AppConfig.shared
        config.applyTheme()
        let icon = NSImage(systemSymbolName: "camera.viewfinder", accessibilityDescription: "Mica")
        icon?.isTemplate = true
        item.button?.image = icon

        let menu = NSMenu()
        menu.delegate = self
        for (entry, action) in [(screenshot, HotkeyAction.capture), (quick, .quickCapture), (picker, .colorPicker)] {
            entry.target = self
            entry.action = #selector(menuCapture(_:))
            entry.representedObject = action
        }
        delay.target = self
        coordinator.countdown.onChange = { [weak self] in self?.refreshDelay() }
        permission.target = self
        permission.action = #selector(showGuide)
        disable.target = self
        disable.action = #selector(toggleHotkeys)
        quit.action = #selector(NSApplication.terminate(_:))
        quit.keyEquivalent = "q"
        menu.items = [screenshot, quick, delay, picker, .separator(), permission, disable, .separator(), quit]
        item.menu = menu
        NotificationCenter.default.addObserver(self, selector: #selector(refreshMenu),
                                               name: .micaLanguageDidChange, object: nil)
        hotkeys.onTrigger = { [weak self] action in self?.handle(action) }
        hotkeys.onConflict = { [weak self] keys in self?.warn(keys) }
        hotkeys.registerHotkeys()
        refreshMenu()

        if CommandLine.arguments.contains("--recheck") || (!config.onboardingShown && !PermissionState.granted) {
            showGuide()
        }
    }

    func menuNeedsUpdate(_ menu: NSMenu) { refreshMenu() }

    private func title(_ key: String, for action: HotkeyAction) -> String {
        let binding = HotkeyBinding(AppConfig.shared[action])?.displayString ?? ""
        let name = L10n.tr(key).trimmingCharacters(in: CharacterSet(charactersIn: " :"))
        return name + (binding.isEmpty ? "" : "    " + binding)
    }

    private func refreshDelay() {
        let remaining = coordinator.countdown.secondsRemaining
        if remaining > 0 {
            delay.submenu = nil
            delay.action = #selector(cancelDelay)
            delay.title = L10n.format("M_DELAY_CANCEL", remaining)
            return
        }
        delay.title = title("M_DELAY_CAPTURE", for: .delayedCapture)
        delay.action = nil
        let choices = NSMenu()
        let seconds = AppConfig.shared.defaults.integer(forKey: "capture_delay")
        let presets = [3, 5, 10]
        for value in presets.contains(seconds) ? presets : [seconds] + presets {
            let entry = choices.addItem(withTitle: L10n.format("C_DELAY_SEC", value),
                                        action: #selector(menuCapture(_:)), keyEquivalent: "")
            entry.target = self
            entry.representedObject = HotkeyAction.delayedCapture
            entry.tag = value
        }
        delay.submenu = choices
    }

    @objc private func refreshMenu() {
        screenshot.title = title("M_CAPTURE", for: .capture)
        quick.title = title("H_QUICK", for: .quickCapture)
        picker.title = title("P_PICKER", for: .colorPicker)
        refreshDelay()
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

    @objc private func cancelDelay() {
        coordinator.countdown.cancel()
    }

    @objc private func menuCapture(_ sender: NSMenuItem) {
        let action = sender.representedObject as! HotkeyAction
        let seconds = sender.tag
        DispatchQueue.main.asyncAfter(deadline: .now() + .milliseconds(180)) { self.handle(action, seconds: seconds) }
    }

    private func handle(_ action: HotkeyAction, seconds: Int? = nil) {
        guard PermissionState.granted else {
            showGuide()
            return
        }
        switch action {
        case .capture: coordinator.startCapture()
        case .captureAndCopy: coordinator.startCapture(mode: .copyOnSelect)
        case .quickCapture: coordinator.quickCapture()
        case .delayedCapture:
            coordinator.startCountdown(seconds: seconds ?? AppConfig.shared.defaults.integer(forKey: "capture_delay"))
        case .colorPicker: coordinator.startCapture(mode: .colorPicker)
        }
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
