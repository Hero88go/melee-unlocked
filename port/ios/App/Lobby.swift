// SPDX-License-Identifier: GPL-2.0-or-later
import SwiftUI
import Security

private enum SavedSession {
    static let item: [String:Any] = [
        kSecClass as String:kSecClassGenericPassword,
        kSecAttrService as String:"org.meleeunlocked.mobile.yougame",
        kSecAttrAccount as String:"player"
    ]
    static func read() throws -> String? {
        var query = item
        query[kSecReturnData as String] = true
        var data: CFTypeRef?
        let status = SecItemCopyMatching(query as CFDictionary,&data)
        if status == errSecItemNotFound { return nil }
        guard status == errSecSuccess, let bytes = data as? Data else { throw GameServiceError.storage }
        return String(data:bytes,encoding:.utf8)
    }
    static func write(_ token:String?) throws {
        guard let token, !token.isEmpty else {
            let status = SecItemDelete(item as CFDictionary)
            guard status == errSecSuccess || status == errSecItemNotFound else { throw GameServiceError.storage }
            return
        }
        let fields: [String:Any] = [kSecValueData as String:Data(token.utf8),
            kSecAttrAccessible as String:kSecAttrAccessibleWhenUnlockedThisDeviceOnly]
        var status = SecItemUpdate(item as CFDictionary,fields as CFDictionary)
        if status == errSecItemNotFound {
            status = SecItemAdd(item.merging(fields) { $1 } as CFDictionary,nil)
        }
        guard status == errSecSuccess else { throw GameServiceError.storage }
    }
}

@MainActor
final class Lobby: ObservableObject {
    @Published private(set) var me: YouGameAPI.Identity?
    @Published private(set) var standing: YouGameAPI.Standing?
    @Published private(set) var players = [YouGameAPI.Player]()
    @Published private(set) var mobile = Set<String>()
    @Published private(set) var prompt: YouGameAPI.Prompt?
    @Published private(set) var busy = false
    @Published private(set) var problem: String?
    @Published private(set) var saved = false
    private let api = YouGameAPI()
    private var session: Task<Void,Never>?
    private var username: String?
    private var access: String?
    private var validUntil = Date.distantPast
    private var visible = false

    func open() {
        visible = true
        guard !busy else { return }
        do {
            saved = try SavedSession.read() != nil
            if saved || access != nil { start(authorize:false) }
        } catch { problem = GameServiceError.storage.localizedDescription }
    }
    func close() {
        visible = false
        stop()
        if let access, let me, let username {
            Task { _ = try? await api.world(token:access,me:me,username:username,online:false) }
        }
    }
    func stop() {
        session?.cancel()
        session = nil
        prompt = nil
        busy = false
        players = []
        standing = nil
        mobile = []
    }
    func signOut() {
        close()
        visible = true
        me = nil
        username = nil
        access = nil
        validUntil = .distantPast
        do { try SavedSession.write(nil); saved = false; problem = nil }
        catch { problem = GameServiceError.storage.localizedDescription }
    }
    func start(authorize:Bool) {
        stop()
        busy = true
        problem = nil
        session = Task {
            do {
                if authorize {
                    let request = try await api.begin()
                    try Task.checkCancellation()
                    prompt = request
                    let tokens = try await api.approve(request)
                    try Task.checkCancellation()
                    prompt = nil
                    try accept(tokens, fresh:true)
                }
                while visible && !Task.isCancelled {
                    if access == nil || Date() >= validUntil {
                        guard let refresh = try SavedSession.read() else { throw GameServiceError.signedOut }
                        let next = try await api.renew(refresh)
                        try Task.checkCancellation()
                        try accept(next,fresh:false)
                    }
                    guard let token = access else { throw GameServiceError.signedOut }
                    let account = try await api.identity(token)
                    try Task.checkCancellation()
                    me = account
                    busy = false
                    async let rank = api.singlesRank(token)
                    let (user,rows) = try await api.roster(token)
                    try Task.checkCancellation()
                    username = account.username ?? user
                    players = rows
                    do {
                        let ids = try await api.world(token:token,me:account,username:username ?? "",online:true)
                        try Task.checkCancellation()
                        mobile = ids
                        problem = nil
                    } catch GameServiceError.signedOut { throw GameServiceError.signedOut }
                    catch {
                        try Task.checkCancellation()
                        mobile = []
                        problem = "Platform tags are unavailable. Retrying shortly."
                    }
                    do {
                        let next = try await rank
                        try Task.checkCancellation()
                        standing = next
                    } catch GameServiceError.signedOut { throw GameServiceError.signedOut }
                    catch {
                        try Task.checkCancellation()
                        standing = nil
                    }
                    try await Task.sleep(nanoseconds:45_000_000_000)
                }
            } catch {
                guard !Task.isCancelled else { return }
                prompt = nil
                busy = false
                mobile = []
                players = []
                if case GameServiceError.signedOut = error { signOut() }
                problem = (error as? GameServiceError ?? .unavailable).localizedDescription
            }
        }
    }
    func privateRoom(opponent:String) async throws -> (YouGameAPI.RoomTicket,String) {
        if access == nil || Date() >= validUntil {
            guard let refresh = try SavedSession.read() else { throw GameServiceError.signedOut }
            let tokens = try await api.renew(refresh)
            try Task.checkCancellation()
            try accept(tokens,fresh:false)
        }
        guard let token = access else { throw GameServiceError.signedOut }
        let identity = try await api.identity(token)
        try Task.checkCancellation()
        let room = try await api.directTicket(token:token,me:identity,opponent:opponent,version:"1.0.98")
        return (room,identity.code)
    }
    private func accept(_ tokens: YouGameAPI.Tokens, fresh: Bool) throws {
        guard !tokens.access_token.isEmpty else { throw GameServiceError.invalid }
        if fresh || tokens.refresh_token != nil {
            try SavedSession.write(tokens.refresh_token)
            saved = tokens.refresh_token?.isEmpty == false
        }
        access = tokens.access_token
        validUntil = Date().addingTimeInterval(max(5,Double(tokens.expires_in ?? 3600)-60))
    }
}

struct LobbyView: View {
    @EnvironmentObject private var lobby: Lobby
    @Environment(\.scenePhase) private var phase
    var body: some View {
        List {
            Section {
                if let player = lobby.me {
                    HStack {
                        VStack(alignment:.leading, spacing:5) {
                            Text(player.display).bold()
                            Text(player.code).font(.system(.subheadline,design:.monospaced)).foregroundColor(.mist)
                        }
                        Spacer()
                        MobileLabel()
                    }
                    if let rank = lobby.standing {
                        LabeledContent("Ranked singles", value: rank.summary)
                        LabeledContent("Matches", value: String(rank.matches))
                    }
                } else if let prompt = lobby.prompt {
                    Text("Check this code when you approve MU on YouGame, then return here.")
                    Text(prompt.code).font(.system(.title,design:.monospaced).bold()).textSelection(.enabled)
                    Link("Open YouGame on this iPhone",destination:prompt.url)
                } else if lobby.busy {
                    ProgressView("Connecting…")
                } else if lobby.saved {
                    Button("Reconnect to YouGame") { lobby.start(authorize:false) }
                } else {
                    Button("Sign in to YouGame") { lobby.start(authorize:true) }
                }
                if lobby.busy { Button("Cancel") { lobby.stop() } }
                if let problem = lobby.problem {
                    Text(problem).foregroundColor(.coral)
                    if lobby.me != nil { Button("Retry") { lobby.start(authorize:false) } }
                }
                if lobby.me != nil || lobby.saved {
                    Button("Sign out on this iPhone",role:.destructive) { lobby.signOut() }
                }
            } footer: {
                Text("While this lobby is open, MU shares your MOBILE status with other updated MU clients. Ranked singles and the player list refresh automatically. Online matchmaking is still in development.")
            }
            if lobby.me != nil {
                Section("Players") {
                    ForEach(lobby.players) { player in
                        HStack {
                            VStack(alignment:.leading,spacing:4) {
                                Text(player.display).bold()
                                Text(player.status == "in_match" ? "In match" : "Online")
                                    .font(.caption).foregroundColor(.mist)
                            }
                            Spacer()
                            if lobby.mobile.contains(player.id) { MobileLabel() }
                        }
                    }
                }
            }
        }
        .scrollContentBackground(.hidden).background(MUBackdrop()).navigationTitle("YouGame")
        .onAppear { lobby.open() }
        .onDisappear { lobby.close() }
        .onChange(of:phase) { value in
            if value == .background && lobby.prompt == nil { lobby.close() }
            if value == .active && !lobby.busy { lobby.open() }
        }
    }
}
