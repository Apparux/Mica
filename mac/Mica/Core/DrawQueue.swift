import Dispatch
import MicaCore

enum DrawQueue {
    private static let key = DispatchSpecificKey<Void>()
    private static let queue: DispatchQueue = {
        let queue = DispatchQueue(label: "io.github.dark-hxx.Mica.draw")
        queue.setSpecific(key: key, value: ())
        return queue
    }()

    static func assertIsolated() {
        dispatchPrecondition(condition: .onQueue(queue))
    }

    static func sync<T>(_ work: () -> T) -> T {
        if DispatchQueue.getSpecific(key: key) != nil {
            assertIsolated()
            return work()
        }
        return queue.sync(execute: work)
    }

    static func releaseScratch() {
        assertIsolated()
        draw_release()
    }
}
