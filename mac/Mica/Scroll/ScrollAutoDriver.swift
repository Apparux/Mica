import AppKit
import ApplicationServices
import MicaCore

struct ScrollAutoDriver {
    enum Start { case started, permissionRequired, targetUnavailable }
    struct Input {
        let windows: [WindowCandidate]
        let cursor: CGPoint?
        let flags: CGEventFlags
        let buttons: Int

        static func current(_ windows: [WindowCandidate]) -> Self {
            Self(windows: windows, cursor: CGEvent(source: nil)?.location,
                 flags: CGEventSource.flagsState(.combinedSessionState),
                 buttons: [CGMouseButton.left, .right, .center].reduce(0) { mask, button in
                     let down = CGEventSource.buttonState(.combinedSessionState, button: button)
                     return down ? mask | (1 << button.rawValue) : mask
                 })
        }
    }

    let region: CGRect
    var hand: CGPoint?
    private(set) var run = ScrollAuto()
    private(set) var wantMouse = false
    private(set) var warning: String?
    private var target: WindowCandidate?

    init(region: CGRect) { self.region = region }

    private func find(in windows: [WindowCandidate]) -> WindowCandidate? {
        func hit(_ point: CGPoint) -> WindowCandidate? {
            guard region.contains(point), let window = windows.first(where: { $0.quartzBounds.contains(point) }),
                  window.ownerPID != getpid() else { return nil }
            return window
        }
        if let hand, let window = hit(hand) { return window }
        let eighths: [CGFloat] = [4, 3, 5, 2, 6, 1, 7]
        for y in eighths {
            for x in eighths {
                let point = CGPoint(x: region.minX + x * region.width / 8, y: region.minY + y * region.height / 8)
                if let window = hit(point) { return window }
            }
        }
        return nil
    }

    mutating func start(authorized: Bool, sideways: Bool, windows: @autoclosure () -> [WindowCandidate]) -> Start {
        guard authorized else {
            warning = "MAC_LONG_AX"
            return .permissionRequired
        }
        guard let next = find(in: windows()) else {
            warning = "MAC_LONG_TARGET"
            return .targetUnavailable
        }
        if target?.windowID != next.windowID || target?.quartzBounds != next.quartzBounds {
            run = ScrollAuto()
        }
        target = next
        wantMouse = false
        warning = nil
        scroll_auto_start(&run, 1, sideways)
        return .started
    }

    mutating func pause() {
        scroll_auto_stop(&run, SCROLL_STOP_ASKED)
        wantMouse = false
    }

    mutating func manual(at point: CGPoint) {
        if region.contains(point) { hand = point }
        if run.pos != scroll_state.pos {
            warning = nil
            run.stop = SCROLL_STOP_NONE
        }
    }

    static func wheel(_ turn: ScrollTurn) -> CGEvent? {
        let delta = max(1, abs(turn.delta) * 80 / 120) * (turn.delta > 0 ? -1 : 1)
        return CGEvent(scrollWheelEvent2Source: nil, units: .pixel, wheelCount: 2,
                       wheel1: turn.across ? 0 : delta, wheel2: turn.across ? delta : 0, wheel3: 0)
    }

    mutating func step(now: UInt32, changed: Bool, input: () -> Input, send: (CGEvent) -> Void) {
        let turn = scroll_auto_step(&run, now, changed)
        wantMouse = false
        guard turn.delta != 0, let target else { return }
        let current = input()
        let visibleRegion = region.intersection(target.quartzBounds)
        guard let index = current.windows.firstIndex(where: { $0.windowID == target.windowID }),
              current.windows[index].ownerPID == target.ownerPID,
              current.windows[index].quartzBounds == target.quartzBounds,
              !visibleRegion.isEmpty,
              !current.windows[..<index].contains(where: {
                  $0.ownerPID != getpid() && $0.quartzBounds.intersects(visibleRegion)
              }) else {
            pause()
            warning = "MAC_LONG_TARGET"
            return
        }
        guard current.flags.intersection([.maskControl, .maskAlternate, .maskCommand, .maskShift]).isEmpty,
              current.buttons == 0, let point = current.cursor, region.contains(point),
              current.windows.first(where: { $0.quartzBounds.contains(point) })?.windowID == target.windowID,
              let event = Self.wheel(turn) else {
            wantMouse = true
            return
        }
        send(event)
        scroll_auto_sent(&run, now, turn)
    }

    var status: String? {
        if let warning { return warning }
        if run.on { return wantMouse ? "LONG_AUTO_MOUSE" : "LONG_AUTO_ON" }
        switch run.stop {
        case SCROLL_STOP_END: return "LONG_AT_END"
        case SCROLL_STOP_FULL: return "LONG_FULL"
        case SCROLL_STOP_STILL: return "LONG_AUTO_STILL"
        case SCROLL_STOP_LOST: return "LONG_AUTO_LOST"
        case SCROLL_STOP_ASKED, SCROLL_STOP_BACK: return "LONG_PAUSED"
        default: return nil
        }
    }
}
