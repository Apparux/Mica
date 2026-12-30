import Darwin

enum MemoryReclaim {
    private typealias Reclaim = @convention(c) (UInt32, UInt32, UnsafeMutablePointer<UInt64>,
                                                 UnsafeMutablePointer<UInt64>) -> Int32
    private static let reclaim = unsafeBitCast(dlsym(UnsafeMutableRawPointer(bitPattern: -2),
                                                      "mach_vm_deferred_reclamation_buffer_flush"),
                                               to: Reclaim?.self)

    static func flushDeferred() {
        _ = malloc_zone_pressure_relief(nil, 0)
        guard #available(macOS 26, *), let reclaim else { return }
        var reclaimed: UInt64 = 0
        var deadline: UInt64 = 0
        _ = reclaim(mach_task_self_, .max, &reclaimed, &deadline)
    }
}
