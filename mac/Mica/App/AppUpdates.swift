import AppKit

extension CliApplication {
    static func checkUpdate(host: AppDelegate? = nil, checker: UpdateChecker = UpdateChecker()) async throws -> CliReply {
        let result = await checker.check()
        guard result != .failed else { throw CliReply.error(.failure, "update_check", L10n.tr("U_NET_FAILED")) }
        var fields: [String: Any] = ["version": UpdateChecker.current, "available": result.release != nil, "installing": false]
        guard let release = result.release else {
            return CliReply(fields, text: L10n.tr(result == .unpublished ? "U_NONE" : "U_LATEST"))
        }
        fields["tag"] = release.tag
        fields["url"] = release.url.absoluteString
        if let host {
            guard !host.captureBusy, !host.editingPin else { throw CliReply.error(.failure,"busy","Mica is busy") }
            fields["installing"] = host.scheduleUpdate(release, automatic:false)
        }
        return CliReply(fields, text: release.tag + " " + release.url.absoluteString)
    }
}

extension AppDelegate {
    @objc func cancelInstallation() {
        installationGeneration += 1
        installation?.cancel()
        installation = nil
    }

    @objc func installUpdate(_ notification: Notification) {
        guard let release = notification.object as? UpdateRelease, !captureBusy, !editingPin else { return }
        scheduleUpdate(release, automatic:false)
    }

    private var readyForUpgrade: Bool {
        guard !captureBusy, !editingPin, settings == nil, translateWindow == nil, translatePictureCard == nil,
              !frontIsFullscreen() else { return false }
        let events: [CGEventType] = [.keyDown, .flagsChanged, .mouseMoved, .scrollWheel, .leftMouseDown,
                                     .rightMouseDown, .leftMouseDragged, .rightMouseDragged, .otherMouseDown]
        return events.allSatisfy { CGEventSource.secondsSinceLastEventType(.combinedSessionState, eventType:$0) >= 10 }
    }

    @discardableResult
    func scheduleUpdate(_ release: UpdateRelease, automatic: Bool) -> Bool {
        cancelInstallation()
        guard release.dmg != nil, MacSignatureVerifier.canInstall else {
            if !automatic { NSWorkspace.shared.open(release.url) }
            return false
        }
        let generation = installationGeneration
        installation = Task { [weak self] in
            defer {
                if self?.installationGeneration == generation { self?.installation = nil }
            }
            do {
                while automatic && self?.readyForUpgrade == false {
                    try await Task.sleep(for:.seconds(2))
                }
                try Task.checkCancellation()
                guard self != nil, !automatic || (UpdateConfig.shared.autoUpdate && UpdateConfig.shared.autoInstall &&
                    UpdateConfig.shared.skipUpdate != release.tag) else { return }
                guard let staged = try await UpdateInstaller().prepare(release) else { return }
                if staged.pathExtension == "dmg" {
                    if automatic || Task.isCancelled || self?.installationGeneration != generation {
                        UpdateInstaller.discard(staged)
                        guard automatic, !Task.isCancelled, let self,
                              self.installationGeneration == generation,
                              UpdateConfig.shared.autoUpdate, UpdateConfig.shared.skipUpdate != release.tag,
                              !self.captureBusy, !self.frontIsFullscreen() else { return }
                        self.showUpdate(release)
                        return
                    }
                    NSWorkspace.shared.open(staged)
                    return
                }
                var handedOff = false
                defer { if !handedOff { UpdateInstaller.discard(staged) } }
                while automatic && self?.readyForUpgrade == false {
                    try await Task.sleep(for:.seconds(2))
                }
                try Task.checkCancellation()
                guard let self, self.installationGeneration == generation, !self.captureBusy, !self.editingPin else { return }
                try UpdateInstaller.handoff(staged)
                handedOff = true
                NSApp.terminate(nil)
            } catch {
                guard !Task.isCancelled, self?.installationGeneration == generation else { return }
                if automatic { self?.showUpdate(release); return }
                NSWorkspace.shared.open(release.url)
            }
        }
        return true
    }
}
