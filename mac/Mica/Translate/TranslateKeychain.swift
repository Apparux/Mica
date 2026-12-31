import Foundation
import Security

enum TranslateKeychain {
    private static let service = "io.github.dark-hxx.Mica.translate"
    static let usesIsolatedMemory = CommandLine.arguments.contains("--defaults-suite")
    private static let lock = NSLock()
    private static var testValues: [Int: Data] = [:]

    static func save(_ secret: String, serviceID: Int) -> Bool {
        guard !secret.isEmpty else { return delete(serviceID: serviceID) }
        let data = Data(secret.utf8)
        if usesIsolatedMemory {
            lock.lock()
            testValues[serviceID] = data
            lock.unlock()
            return true
        }
        let query: [String: Any] = [
            kSecClass as String: kSecClassGenericPassword,
            kSecAttrService as String: service,
            kSecAttrAccount as String: "service-\(serviceID)"
        ]
        let status = SecItemUpdate(query as CFDictionary, [kSecValueData as String: data] as CFDictionary)
        if status == errSecSuccess { return true }
        guard status == errSecItemNotFound else { return false }
        var item = query
        item[kSecValueData as String] = data
        item[kSecAttrAccessible as String] = kSecAttrAccessibleAfterFirstUnlockThisDeviceOnly
        return SecItemAdd(item as CFDictionary, nil) == errSecSuccess
    }

    static func load(serviceID: Int) -> String? {
        if usesIsolatedMemory {
            lock.lock()
            defer { lock.unlock() }
            guard let data = testValues[serviceID] else { return nil }
            return String(data: data, encoding: .utf8)
        }
        let query: [String: Any] = [
            kSecClass as String: kSecClassGenericPassword,
            kSecAttrService as String: service,
            kSecAttrAccount as String: "service-\(serviceID)",
            kSecReturnData as String: true,
            kSecMatchLimit as String: kSecMatchLimitOne
        ]
        var result: CFTypeRef?
        guard SecItemCopyMatching(query as CFDictionary, &result) == errSecSuccess,
              let data = result as? Data else { return nil }
        return String(data: data, encoding: .utf8)
    }

    static func delete(serviceID: Int) -> Bool {
        if usesIsolatedMemory {
            lock.lock()
            testValues.removeValue(forKey: serviceID)
            lock.unlock()
            return true
        }
        let query: [String: Any] = [
            kSecClass as String: kSecClassGenericPassword,
            kSecAttrService as String: service,
            kSecAttrAccount as String: "service-\(serviceID)"
        ]
        let status = SecItemDelete(query as CFDictionary)
        return status == errSecSuccess || status == errSecItemNotFound
    }
}
