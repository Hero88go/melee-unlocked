// SPDX-License-Identifier: GPL-2.0-or-later
import Foundation
import Security

struct SlippiProfile: Decodable {
    let uid: String
    let playKey: String
    let connectCode: String
    let displayName: String?

    enum Failure: LocalizedError {
        case invalid, unavailable
        var errorDescription: String? {
            switch self {
            case .invalid: return "Choose the user.json file downloaded from Slippi."
            case .unavailable: return "Could not access the saved account on this iPhone."
            }
        }
    }
    static let maximumSize = 64 * 1024

    static func decode(_ data: Data) throws -> SlippiProfile {
        guard data.count <= maximumSize,
              let value = try? JSONDecoder().decode(Self.self, from: data),
              value.uid.utf8.count <= 128,
              value.uid.utf8.allSatisfy({ (48...57).contains($0) || (65...90).contains($0) ||
                  (97...122).contains($0) || $0 == 45 || $0 == 95 }),
              [value.uid, value.playKey, value.connectCode].allSatisfy({ !$0.trimmingCharacters(in: .whitespacesAndNewlines).isEmpty })
        else { throw Failure.invalid }
        return value
    }

    static func readFile(_ url: URL) throws -> Data {
        let scoped = url.startAccessingSecurityScopedResource()
        defer { if scoped { url.stopAccessingSecurityScopedResource() } }
        var coordinationError: NSError?
        var result: Result<Data, Error>?
        NSFileCoordinator().coordinate(readingItemAt: url, options: .withoutChanges,
                                       error: &coordinationError) { local in
            result = Result {
                let input = try FileHandle(forReadingFrom: local)
                defer { try? input.close() }
                let data = try input.read(upToCount: maximumSize + 1) ?? Data()
                _ = try decode(data)
                return data
            }
        }
        if let coordinationError { throw coordinationError }
        guard let result else { throw Failure.unavailable }
        return try result.get()
    }

    #if DEBUG && targetEnvironment(simulator)
    static let fixtureMode = ProcessInfo.processInfo.environment["MU_TEST_ACCOUNT"] == "synthetic"
    #else
    static let fixtureMode = false
    #endif

    private static let item: [String: Any] = [
        kSecClass as String: kSecClassGenericPassword,
        kSecAttrService as String: fixtureMode ? "org.meleeunlocked.mobile.test.slippi" : "org.meleeunlocked.mobile.slippi",
        kSecAttrAccount as String: "player"
    ]

    static func saved() throws -> SlippiProfile? {
        guard let data = try savedData() else { return nil }
        return try decode(data)
    }

    fileprivate static func savedData() throws -> Data? {
        var query = item
        query[kSecReturnData as String] = true
        var result: CFTypeRef?
        let status = SecItemCopyMatching(query as CFDictionary, &result)
        if status == errSecItemNotFound { return nil }
        guard status == errSecSuccess, let data = result as? Data else { throw Failure.unavailable }
        return data
    }

    static func save(_ data: Data) throws -> SlippiProfile {
        let profile = try decode(data)
        let fields: [String: Any] = [
            kSecValueData as String: data,
            kSecAttrAccessible as String: kSecAttrAccessibleWhenUnlockedThisDeviceOnly
        ]
        var status = SecItemUpdate(item as CFDictionary, fields as CFDictionary)
        if status == errSecItemNotFound {
            status = SecItemAdd(item.merging(fields) { $1 } as CFDictionary, nil)
        }
        guard status == errSecSuccess else { throw Failure.unavailable }
        return profile
    }

    static func remove() throws {
        let status = SecItemDelete(item as CFDictionary)
        guard status == errSecSuccess || status == errSecItemNotFound else { throw Failure.unavailable }
    }
}

// Native searches re-read the grant so removal and replacement take effect
// without restarting the process. A locked Keychain is treated as signed out.
@_cdecl("mu_ios_read_slippi_profile")
func readSlippiGrant(_ output: UnsafeMutablePointer<UInt8>?, _ capacity: Int32) -> Int32 {
    guard let output, let data = try? SlippiProfile.savedData(),
          data.count <= capacity, (try? SlippiProfile.decode(data)) != nil else { return 0 }
    data.copyBytes(to: output, count: data.count)
    return Int32(data.count)
}

// Matches the Mac launcher's public profile lookup. Authentication belongs to matchmaking.
struct SlippiPublicProfile: Decodable {
    let latestVersion: String?
    var compatibility: Int32 {
        guard let latestVersion, !latestVersion.utf8.contains(0) else { return 0 }
        return mu_ios_slippi_version(latestVersion)
    }
    let displayName: String?
    let connectCode: String

    private static let session: URLSession = {
        let config = URLSessionConfiguration.ephemeral
        config.httpShouldSetCookies = false
        config.urlCredentialStorage = nil
        config.timeoutIntervalForResource = 12
        return URLSession(configuration: config, delegate: NoRedirects(), delegateQueue: nil)
    }()

    static func refresh(_ account: SlippiProfile,
                        fetch: (URL) async throws -> (Data, Int) = fetchProfile) async throws -> Self {
        let base = URL(string: "https://users-rest-dot-slippi.uc.r.appspot.com/user/")!
        let (body, status) = try await fetch(base.appendingPathComponent(account.uid))
        guard status == 200, body.count <= 256 * 1024,
              let result = try? JSONDecoder().decode(Self.self, from: body),
              !result.connectCode.isEmpty else { throw SlippiProfile.Failure.unavailable }
        return result
    }

    private static func fetchProfile(_ url: URL) async throws -> (Data, Int) {
        let (data, response) = try await session.data(from: url)
        return (data, (response as? HTTPURLResponse)?.statusCode ?? 0)
    }
}
