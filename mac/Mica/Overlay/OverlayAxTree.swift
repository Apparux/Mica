import AppKit
import ApplicationServices

final class OverlayAxTree {
    struct Box: Equatable {
        let id: Int
        let rect: CGRect
        let container: Bool
    }

    private struct Node {
        let element: AXUIElement
        let role: String
        let rect: CGRect
        var expanded = false
        var retries = 0
        var retryAt: TimeInterval = 0
    }

    private struct Request {
        let window: WindowCandidate
        let point: CGPoint
        let receive: @MainActor ([Box]) -> Void
    }

    private let queue = DispatchQueue(label: "io.github.dark-hxx.Mica.ax", qos: .userInitiated)
    private let lock = NSLock()
    private var latest: Request?
    private var busy = false
    private var stopped = false

    // Only the AX queue touches the cache or waits for another process.
    private var target: CGWindowID?
    private var nodes = [Node]()
    private var retry: DispatchWorkItem?
    private static let containers: Set<String> = [
        "AXGroup", "AXScrollArea", "AXSplitGroup", "AXWebArea", "AXLayoutArea", "AXUnknown"
    ]
    private static let ignored: Set<String> = ["AXStaticText", "AXHelpTag", "AXSplitter"]

    func ask(_ window: WindowCandidate, at point: CGPoint, receive: @escaping @MainActor ([Box]) -> Void) {
        lock.withLock {
            latest = Request(window: window, point: point, receive: receive)
            schedule()
        }
    }

    private func schedule() {
        guard !busy, !stopped else { return }
        busy = true
        queue.async { [weak self] in self?.scan() }
    }

    func stop() {
        lock.withLock {
            stopped = true
            latest = nil
        }
    }

    private func read(_ element: AXUIElement) -> Node? {
        AXUIElementSetMessagingTimeout(element, 0.2)
        let attributes = [kAXRoleAttribute, kAXPositionAttribute, kAXSizeAttribute] as CFArray
        var values: CFArray?
        guard AXUIElementCopyMultipleAttributeValues(element, attributes, [], &values) == .success,
              let parts = values as? [AnyObject], let role = parts[0] as? String,
              !Self.ignored.contains(role) else { return nil }
        var origin = CGPoint.zero
        var size = CGSize.zero
        if CFGetTypeID(parts[1]) == AXValueGetTypeID(), CFGetTypeID(parts[2]) == AXValueGetTypeID(),
           AXValueGetValue(parts[1] as! AXValue, .cgPoint, &origin),
           AXValueGetValue(parts[2] as! AXValue, .cgSize, &size),
           origin.x.isFinite, origin.y.isFinite, size.width > 0, size.height > 0 {
            return Node(element: element, role: role, rect: CGRect(origin: origin, size: size))
        }
        guard Self.containers.contains(role) else { return nil }
        return Node(element: element, role: role, rect: .null)
    }

    private func root(_ window: WindowCandidate) -> Node? {
        let app = AXUIElementCreateApplication(window.ownerPID)
        AXUIElementSetMessagingTimeout(app, 0.2)
        let name = window.ownerName.lowercased()
        let bundle = NSRunningApplication(processIdentifier: window.ownerPID)?.bundleURL
        let electron = bundle?.appending(path: "Contents/Frameworks/Electron Framework.framework")
        if ["google chrome", "chromium", "microsoft edge", "brave browser", "arc"].contains(name) ||
            electron.map({ FileManager.default.fileExists(atPath: $0.path) }) == true {
            AXUIElementSetAttributeValue(app, "AXManualAccessibility" as CFString, kCFBooleanTrue)
        }
        var value: CFTypeRef?
        guard AXUIElementCopyAttributeValue(app, kAXWindowsAttribute as CFString, &value) == .success,
              let windows = value as? [AXUIElement] else { return nil }
        let bounds = window.quartzBounds
        for element in windows {
            guard let node = read(element) else { continue }
            if abs(node.rect.minX - bounds.minX) <= 3, abs(node.rect.minY - bounds.minY) <= 3,
               abs(node.rect.maxX - bounds.maxX) <= 3, abs(node.rect.maxY - bounds.maxY) <= 3 { return node }
        }
        return nil
    }

    private func scan() {
        guard let request = lock.withLock({ latest }) else { return }
        let window = request.window
        if target != window.windowID {
            target = window.windowID
            nodes.removeAll()
            if let node = root(window) { nodes.append(node) }
        }
        retry?.cancel()
        retry = nil
        var nextRetry = TimeInterval.infinity
        var index = 0
        while index < nodes.count && nodes.count < 4096 {
            defer { index += 1 }
            let node = nodes[index]
            guard !node.expanded, node.rect.isEmpty || node.rect.contains(request.point) else { continue }
            if lock.withLock({ latest?.window.windowID != target || latest?.point != request.point }) { break }
            if node.retryAt > ProcessInfo.processInfo.systemUptime {
                nextRetry = min(nextRetry, node.retryAt)
                continue
            }
            var result: CFArray?
            AXUIElementCopyAttributeValues(node.element, kAXChildrenAttribute as CFString, 0, 4096 - nodes.count, &result)
            let children = result as? [AXUIElement] ?? []
            if node.role == "AXWebArea", children.isEmpty, node.retries < 12 {
                nodes[index].retries += 1
                nodes[index].retryAt = ProcessInfo.processInfo.systemUptime + 0.15
                nextRetry = min(nextRetry, nodes[index].retryAt)
                continue
            }
            nodes[index].expanded = true
            for child in children {
                if lock.withLock({ latest?.window.windowID != target }) { break }
                if let item = read(child) { nodes.append(item) }
            }
        }
        if nextRetry.isFinite {
            let work = DispatchWorkItem { [weak self] in
                guard let self, self.target == window.windowID else { return }
                self.lock.withLock { self.schedule() }
            }
            retry = work
            queue.asyncAfter(deadline: .now() + max(0, nextRetry - ProcessInfo.processInfo.systemUptime), execute: work)
        }
        var boxes = [Box]()
        for underPointer in [true, false] {
            for (id, node) in nodes.enumerated().dropFirst() where !node.rect.isEmpty && node.rect.contains(request.point) == underPointer {
                if boxes.count == 512 { break }
                let rect = node.rect.intersection(window.quartzBounds)
                if !rect.isEmpty {
                    boxes.append(Box(id: id, rect: rect, container: Self.containers.contains(node.role)))
                }
            }
        }
        let result = boxes
        DispatchQueue.main.async { request.receive(result) }
        lock.withLock {
            busy = false
            if latest?.window.windowID != target || latest?.point != request.point { schedule() }
        }
    }
}
