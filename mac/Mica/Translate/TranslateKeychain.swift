import Foundation
import Security

enum TranslateKeychain {
    private static let service = "io.github.dark-hxx.Mica.translate"
    private static let testSuite: String? = {
        guard let index = CommandLine.arguments.firstIndex(of: "--defaults-suite"),
              CommandLine.arguments.indices.contains(index + 1) else { return nil }
        return CommandLine.arguments[index + 1]
    }()
    private static let lock = NSLock()
    private static var testValues: [Int: Data] = [:]
    static var usesIsolatedMemory: Bool { testSuite != nil }

    static func save(_ secret: String, serviceID: Int) -> Bool {
        guard !secret.isEmpty else { return delete(serviceID: serviceID) }
        let data = Data(secret.utf8)
        if testSuite != nil {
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
        if testSuite != nil {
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
        if testSuite != nil {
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
