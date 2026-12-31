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

    static func sync<T>(_ work: () throws -> T) rethrows -> T {
        if DispatchQueue.getSpecific(key: key) != nil {
            assertIsolated()
            return try work()
        }
        return try queue.sync(execute: work)
    }

    static func releaseScratch() {
        assertIsolated()
        draw_release()
    }
}
