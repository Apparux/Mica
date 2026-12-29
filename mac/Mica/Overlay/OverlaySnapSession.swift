import AppKit
import MicaCore

@MainActor final class OverlaySnapSession {
    private static let maxChain = 16
    private let panelQueue = DispatchQueue(label: "io.github.dark-hxx.Mica.panels", qos: .userInitiated)
    private var detectors = [CGDirectDisplayID: OverlayPanelDetector]()
    private var panels = [CGDirectDisplayID: OverlayPanelDetector.Panels]()
    private let ax: OverlayAxTree?
    private let mode: CaptureDetectMode
    private let desktop: CGRect
    private var target: CGWindowID?
    private var lastRequest: CGPoint?
    private var boxes = [OverlayAxTree.Box]()
    private var cuts = [CGDirectDisplayID: [Int: Bool]]()
    private var covers = [CGRect]()
    private var selected: CGRect?
    private var arrived = false
    private var delta: CGFloat = 0
    private var level = 0
    private(set) var chain = [CGRect]()
    var windows: [WindowCandidate]
    var onUpdate: (() -> Void)?
    var usesAX: Bool { ax != nil }
    var detectedScreens: Int { panels.count }
    var elementCount: Int { boxes.count }

    init(desktop: CGRect, windows: [WindowCandidate], mode: CaptureDetectMode, accessibilityGranted: Bool) {
        self.desktop = desktop
        self.windows = windows
        self.mode = mode
        ax = mode == .elements && accessibilityGranted ? OverlayAxTree() : nil
    }

    func add(_ snapshot: DisplaySnapshot) {
        guard mode == .elements else { return }
        let id = snapshot.displayID
        detectors[id]?.stop()
        panels[id] = nil
        cuts[id] = nil
        let detector = OverlayPanelDetector(frame: snapshot.quartzFrame, scale: snapshot.scale)
        detectors[id] = detector
        panelQueue.async { [weak self, weak detector, weak image = snapshot.cgImage] in
            guard let detector, let image, let result = detector.detect(image) else { return }
            DispatchQueue.main.async { [weak self] in
                guard let self, self.detectors[id] === detector else { return }
                self.panels[id] = result
                self.arrived = true
                self.onUpdate?()
            }
        }
    }

    func stop() {
        onUpdate = nil
        ax?.stop()
        for detector in detectors.values { detector.stop() }
        detectors.removeAll()
        panels.removeAll()
        MemoryReclaim.flushDeferred()
    }

    func follow(_ point: CGPoint) {
        let candidate = windows.first { $0.quartzBounds.contains(point) }
        if candidate?.windowID != target {
            target = candidate?.windowID
            boxes.removeAll()
            cuts.removeAll()
            covers = windows.prefix { $0.windowID != target }.map(\.quartzBounds)
            lastRequest = nil
            resetChoice()
        }
        guard let ax, let candidate, candidate.ownerPID != getpid(), lastRequest != point else { return }
        lastRequest = point
        ax.ask(candidate, at: point) { [weak self] result in
            guard let self, self.target == candidate.windowID, self.boxes != result else { return }
            self.boxes = result
            self.arrived = true
            self.onUpdate?()
        }
    }

    private static func holds(_ outer: CGRect, _ inner: CGRect, scale: CGFloat) -> Bool {
        var a = MicaSurface.pixelRect(outer, scale: scale)
        var b = MicaSurface.pixelRect(inner, scale: scale)
        return rect_holds(&a, &b)
    }

    static func mergeRects(_ rects: [CGRect], window: CGRect, display: CGRect, scale: CGFloat) -> [CGRect] {
        let sorted = rects.sorted { $0.width * $0.height < $1.width * $1.height }
        var result = [CGRect]()
        for rect in sorted.prefix(48) where rect != window && rect != display {
            if result.count == maxChain - 2 { break }
            if let last = result.last, last == rect || !holds(rect, last, scale: scale) { continue }
            result.append(rect)
        }
        if !window.isEmpty { result.append(window) }
        if window != display { result.append(display) }
        return result
    }

    static func mergePanels(_ list: OverlayPanelDetector.Panels, into result: inout [CGRect],
                            window: CGRect, point: CGPoint, scale: CGFloat) {
        let margin = -4 / scale
        var grouped = false
        for (index, box) in list.boxes.enumerated() {
            if result.count == maxChain || (grouped && index >= list.rowStart) { break }
            guard box.contains(point), holds(window, box, scale: scale),
                  let at = result.firstIndex(where: { !holds(box, $0, scale: scale) }),
                  holds(result[at], box, scale: scale),
                  !holds(box.insetBy(dx: margin, dy: margin), result[at], scale: scale) else { continue }
            if at > 0, holds(result[at - 1].insetBy(dx: margin, dy: margin), box, scale: scale) { continue }
            result.insert(box, at: at)
            if index >= list.groupStart && index < list.rowStart { grouped = true }
        }
    }

    private func candidates(at point: CGPoint, display: CGRect, id: CGDirectDisplayID, scale: CGFloat) -> [CGRect] {
        follow(point)
        guard let target, let hit = windows.first(where: { $0.windowID == target }) else { return [display] }
        let window = hit.quartzBounds.intersection(desktop)
        var rects = [CGRect]()
        for box in boxes where box.rect.contains(point) {
            if box.container && cuts[id]?[box.id] == nil {
                cuts[id, default: [:]][box.id] = detectors[id]?.cuts(box.rect, covers: covers)
            }
            if cuts[id]?[box.id] == true { continue }
            let clipped = box.rect.intersection(window)
            if !rects.contains(clipped) { rects.append(clipped) }
        }
        var result = Self.mergeRects(rects, window: window, display: display, scale: scale)
        if let list = panels[id] {
            Self.mergePanels(list, into: &result, window: window, point: point, scale: scale)
        }
        return result
    }

    func queryRect(at point: CGPoint, clip: CGRect) -> CGRect? {
        guard clip.contains(point), let window = windows.first(where: { $0.quartzBounds.contains(point) }) else { return nil }
        guard let (id, detector) = detectors.first(where: { $0.value.frame.contains(point) }) else {
            return window.quartzBounds.intersection(clip)
        }
        return candidates(at: point, display: detector.frame, id: id, scale: detector.scale)
            .lazy.filter { window.quartzBounds.contains($0) }.map { $0.intersection(clip) }
            .first { $0.width * detector.scale >= 2 && $0.height * detector.scale >= 2 }
    }

    func highlight(at point: CGPoint, on screen: DisplaySnapshot) -> CGRect {
        let next = candidates(at: point, display: screen.quartzFrame, id: screen.displayID, scale: screen.scale)
        if chain.first != next.first && (!arrived || chain.first?.contains(point) != true) { resetChoice() }
        arrived = false
        chain = next
        level = selected.flatMap { chain.firstIndex(of: $0) } ?? 0
        return chain[level]
    }

    func resetChoice() {
        delta = 0
        selected = nil
    }

    private func rememberSelection() { selected = chain[level] }

    @discardableResult
    func scroll(_ amount: CGFloat, precise: Bool, momentum: Bool) -> Bool {
        guard !momentum, amount != 0, !chain.isEmpty else { return false }
        if precise {
            if delta * amount < 0 { delta = 0 }
            delta += amount
            if abs(delta) < 24 { return false }
        }
        delta = 0
        level = min(chain.count - 1, max(0, level + (amount > 0 ? 1 : -1)))
        rememberSelection()
        return true
    }
}
