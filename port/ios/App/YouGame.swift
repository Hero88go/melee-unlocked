// SPDX-License-Identifier: GPL-2.0-or-later
// Matches launcher_yougame.cpp's device grant and launcher_yglobby.cpp's player-mains world.
import Foundation
import Security
import Combine

final class NoRedirects: NSObject, URLSessionTaskDelegate {
    func urlSession(_ session: URLSession, task: URLSessionTask,
                    willPerformHTTPRedirection response: HTTPURLResponse,
                    newRequest request: URLRequest, completionHandler: @escaping (URLRequest?) -> Void) {
        completionHandler(nil)
    }
}
enum GameServiceError: LocalizedError {
    case invalid, denied, expired, unavailable, storage, signedOut
    var errorDescription: String? {
        switch self {
        case .invalid: return "YouGame returned an unexpected response."
        case .denied: return "YouGame sign-in wasn’t approved."
        case .expired: return "The code has expired. Start sign-in again."
        case .unavailable: return "Couldn’t reach YouGame. Check the connection and try again."
        case .storage: return "Couldn’t update this device’s Keychain."
        case .signedOut: return "The session ended. Sign in again."
        }
    }
}

struct YouGameAPI {
    typealias Response = (Data,Int)
    typealias Transport = (URLRequest) async throws -> Response
    private static let session: URLSession = {
        let config = URLSessionConfiguration.ephemeral
        config.httpShouldSetCookies = false
        config.urlCredentialStorage = nil
        config.timeoutIntervalForRequest = 15
        config.timeoutIntervalForResource = 25
        return URLSession(configuration: config, delegate: NoRedirects(), delegateQueue: nil)
    }()
    var send: Transport = { request in
        let (data,response) = try await session.data(for:request)
        return (data,(response as? HTTPURLResponse)?.statusCode ?? 0)
    }
    var wait: (Int) async throws -> Void = { try await Task.sleep(nanoseconds:UInt64($0)*1_000_000_000) }
    struct Identity: Decodable {
        let code: String
        let name, username, account: String?
        var display: String { name?.isEmpty == false ? name! : username ?? code }
    }
    struct Standing: Decodable {
        let placed: Bool
        let matches: Int32
        let rating: Double
        let label: String?
        var summary: String {
            let title = label?.isEmpty == false ? label! : (placed ? "Ranked" : "Placement matches")
            return placed ? "\(title) · \(Int(rating.rounded()))" : title
        }
    }
    private struct RankResponse: Decodable { let rank: Standing }
    struct Player: Decodable, Identifiable {
        let username: String?
        let name, friend, status: String?
        var id: String { username?.lowercased() ?? "" }
        var display: String { name?.isEmpty == false ? name! : username ?? "" }
    }
    struct Prompt {
        let url: URL, code: String, client: String, device: String, until: Date, interval: Int
    }
    struct Tokens: Decodable {
        let access_token: String
        let refresh_token: String?
        let expires_in: Int?
    }
    private struct Client: Decodable { let client_id: String }
    private struct Grant: Decodable {
        let device_code, user_code: String
        let interval, expires_in: Int?
        let verification_uri_complete, verification_uri: URL?
    }
    private struct Failure: Decodable { let error: String }
    private struct Roster: Decodable { let players: [Player] }
    private struct Ticket: Decodable { let url: URL, ticket: String }

    private func request(_ path: String, token: String? = nil,
                         form: [String:String]? = nil, json: Data? = nil) async throws -> Response {
        var r = URLRequest(url:URL(string:"https://yougame.co" + path)!)
        r.setValue("application/json",forHTTPHeaderField:"Accept")
        if let token { r.setValue("Bearer " + token,forHTTPHeaderField:"Authorization") }
        if let form {
            r.httpMethod = "POST"
            let allowed = CharacterSet(charactersIn:"abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-._~")
            r.httpBody = Data(form.map { key,value in
                key + "=" + (value.addingPercentEncoding(withAllowedCharacters:allowed) ?? "")
            }.sorted().joined(separator:"&").utf8)
            r.setValue("application/x-www-form-urlencoded",forHTTPHeaderField:"Content-Type")
        }
        if let json {
            r.httpMethod = "POST"
            r.httpBody = json
            r.setValue("application/json",forHTTPHeaderField:"Content-Type")
        }
        try Task.checkCancellation()
        let response = try await send(r)
        try Task.checkCancellation()
        if response.1 == 401 { throw GameServiceError.signedOut }
        return response
    }
    private func decode<T:Decodable>(_ response: Response) throws -> T {
        guard response.1 == 200, let value = try? JSONDecoder().decode(T.self,from:response.0)
            else { throw GameServiceError.invalid }
        return value
    }
    private func client() async throws -> String {
        let client: Client = try decode(await request("/oauth/game-client?game=melee-unlocked"))
        guard !client.client_id.isEmpty else { throw GameServiceError.invalid }
        return client.client_id
    }
    func begin() async throws -> Prompt {
        let id = try await client()
        let g:Grant = try decode(await request("/oauth/device_authorization",
            form:["client_id":id,"scope":"player","device_label":"MU for iPhone"]))
        guard let url = g.verification_uri_complete ?? g.verification_uri,
              url.scheme == "https", ["yougame.co","www.yougame.co"].contains(url.host?.lowercased() ?? ""),
              url.user == nil, url.password == nil, url.port == nil || url.port == 443,
              !g.user_code.isEmpty, !g.device_code.isEmpty else { throw GameServiceError.invalid }
        return Prompt(url:url,code:g.user_code,client:id,device:g.device_code,
                      until:Date().addingTimeInterval(Double(g.expires_in ?? 600)),
                      interval:min(600,max(2,g.interval ?? 5)))
    }
    func approve(_ prompt: Prompt) async throws -> Tokens {
        var interval = prompt.interval
        while Date() < prompt.until {
            try await wait(interval)
            guard Date() < prompt.until else { break }
            let response: Response
            do {
                response = try await request("/oauth/token",form:[
                    "grant_type":"urn:ietf:params:oauth:grant-type:device_code",
                    "client_id":prompt.client,"device_code":prompt.device])
            } catch let error as URLError where [.networkConnectionLost, .notConnectedToInternet, .timedOut].contains(error.code) {
                try Task.checkCancellation()
                continue
            }
            if response.1 == 429 || (500..<600).contains(response.1) {
                interval = min(60, interval + 5)
                continue
            }
            if response.1 == 200 { return try decode(response) }
            let failure = try? JSONDecoder().decode(Failure.self,from:response.0)
            switch failure?.error {
            case "authorization_pending": continue
            case "slow_down": interval += 5
            case "access_denied": throw GameServiceError.denied
            case "expired_token": throw GameServiceError.expired
            default: throw GameServiceError.unavailable
            }
        }
        throw GameServiceError.expired
    }
    func renew(_ refresh: String) async throws -> Tokens {
        let id = try await client()
        let response = try await request("/oauth/token",form:["grant_type":"refresh_token",
            "refresh_token":refresh,"client_id":id])
        if response.1 == 400, (try? JSONDecoder().decode(Failure.self,from:response.0).error) == "invalid_grant" {
            throw GameServiceError.signedOut
        }
        return try decode(response)
    }
    func identity(_ token: String) async throws -> Identity {
        guard !token.isEmpty else { throw GameServiceError.invalid }
        let me: Identity = try decode(await request("/api/multiplayer/code",token:token))
        guard !me.code.isEmpty else { throw GameServiceError.invalid }
        return me
    }
    // Same self-only standings request as the Mac launcher's mpRank bridge.
    func singlesRank(_ token: String) async throws -> Standing {
        let response: RankResponse = try decode(await request(
            "/api/multiplayer/rank?slug=melee-unlocked&mode=singles&self=1",token:token))
        let value = response.rank
        guard value.matches >= 0, value.rating.isFinite, abs(value.rating) <= 1_000_000
            else { throw GameServiceError.invalid }
        return value
    }
    func roster(_ token: String) async throws -> (String?,[Player]) {
        let r: Roster = try decode(await request("/api/games/melee-unlocked/social?part=players",token:token))
        var seen = Set<String>()
        return (r.players.first { $0.friend == "you" }?.username, r.players.filter { $0.friend != "you" && !$0.id.isEmpty && seen.insert($0.id).inserted })
    }
    struct RoomTicket: Decodable {
        let url: URL
        let ticket, room: String
        func endpoint() throws -> URL {
            guard ["https","wss"].contains(url.scheme?.lowercased() ?? ""),
                  let host = url.host, !host.isEmpty, url.user == nil, url.password == nil,
                  !ticket.isEmpty, !room.isEmpty, room.utf8.count <= 128,
                  room.utf8.allSatisfy({ (48...57).contains($0) || (65...90).contains($0) ||
                      (97...122).contains($0) || $0 == 45 || $0 == 95 }) else { throw GameServiceError.invalid }
            var target = URLComponents()
            target.scheme = "wss"
            target.host = host
            target.port = url.port
            target.path = "/room/" + room
            target.queryItems = [URLQueryItem(name:"ticket", value:ticket)]
            guard let result = target.url else { throw GameServiceError.invalid }
            return result
        }
        func open() throws -> URLSessionWebSocketTask {
            let socket = YouGameAPI.session.webSocketTask(with:try endpoint())
            socket.maximumMessageSize = 1024*1024
            socket.resume()
            return socket
        }
    }
    func directTicket(token: String, me: Identity, opponent: String, version: String) async throws -> RoomTicket {
        let code = opponent.trimmingCharacters(in:.whitespacesAndNewlines)
        guard !token.isEmpty, !code.isEmpty, code.utf8.count <= 64,
              code.caseInsensitiveCompare(me.code) != .orderedSame,
              let account = me.account, !account.isEmpty, !version.isEmpty else { throw GameServiceError.invalid }
        let body: [String:Any] = [
            "slug":"melee-unlocked", "player_id":account, "name":me.display, "anonymous":false,
            "mode":"singles", "players":2, "queue":"casual", "direct":code, "links":false,
            "build":["version":version,"platform":"ios"]
        ]
        let ticket: RoomTicket = try decode(await request("/api/multiplayer/ticket",token:token,
            json:JSONSerialization.data(withJSONObject:body)))
        _ = try ticket.endpoint()
        return ticket
    }
    func world(token: String, me: Identity, username: String, online: Bool) async throws -> Set<String> {
        guard !username.isEmpty, let account = me.account, !account.isEmpty else { throw GameServiceError.invalid }
        let version = Bundle.main.object(forInfoDictionaryKey:"CFBundleShortVersionString") as? String ?? ""
        let body: [String:Any] = [
            "slug":"melee-unlocked","player_id":account,"name":me.display,"anonymous":false,
            "players":2,"mode":"world","queue":"casual","world":"player-mains","links":false,
            "build":["version":version,"platform":"ios"]
        ]
        let ticket: Ticket = try decode(await request("/api/multiplayer/ticket",token:token,
            json:JSONSerialization.data(withJSONObject:body)))
        guard ["https", "wss"].contains(ticket.url.scheme ?? ""), let host = ticket.url.host,
              ticket.url.user == nil, ticket.url.password == nil, !ticket.ticket.isEmpty else {
            throw GameServiceError.invalid
        }
        var target = URLComponents()
        target.scheme = "wss"
        target.host = host
        target.port = ticket.url.port
        target.path = "/world/player-mains"
        target.queryItems = [URLQueryItem(name:"ticket",value:ticket.ticket)]
        guard let url = target.url else { throw GameServiceError.invalid }
        let socket = Self.session.webSocketTask(with:url)
        socket.maximumMessageSize = 1024*1024
        socket.resume()
        let timeout = Task {
            try await Task.sleep(nanoseconds:12_000_000_000)
            socket.cancel(with:.goingAway, reason:nil)
        }
        defer { timeout.cancel(); socket.cancel(with:.normalClosure, reason:nil) }
        return try await withTaskCancellationHandler(operation:{
            var mobile = Set<String>(), wrote = false
            for _ in 0..<40 {
                let bytes: Data
                switch try await socket.receive() {
                case .data(let data): bytes = data
                case .string(let text): bytes = Data(text.utf8)
                @unknown default: continue
                }
                guard let message = try JSONSerialization.jsonObject(with:bytes) as? [String:Any],
                      let type = message["t"] as? String else { continue }
                if type == "ack", wrote { return mobile }
                guard type == "welcome", !wrote else { continue }
                let now = Int64(Date().timeIntervalSince1970)
                let state = message["state"] as? [String:Any] ?? [:]
                mobile = Self.devices(in:state,now:now)
                let key = "mobile:" + username.lowercased()
                let update: [String:Any] = ["t":"set","d":[key:online ? now : 0],"id":5]
                let data = try JSONSerialization.data(withJSONObject:update)
                try Task.checkCancellation()
                try await socket.send(.string(String(decoding:data,as:UTF8.self)))
                wrote = true
            }
            throw GameServiceError.unavailable
        },onCancel:{ socket.cancel(with:.goingAway,reason:nil) })
    }
    static func devices(in state:[String:Any],now:Int64) -> Set<String> {
        Set(state.compactMap { key,value in
            guard key.hasPrefix("mobile:"), let time = value as? NSNumber,
                  mu_ios_recent(time.int64Value,now) != 0 else { return nil }
            return key.dropFirst(7).lowercased()
        })
    }
}

// Exchange routes only with the other seat in the authenticated Direct room.
struct DirectRoute {
    let seat: Int
    let endpoint: String
    static func pair(socket: URLSessionWebSocketTask, room:String, mine:String, opponent:String,
                     lan:String, external:String) async throws -> DirectRoute {
        let timeout = Task {
            try await Task.sleep(nanoseconds:90_000_000_000)
            socket.cancel()
        }
        defer { timeout.cancel() }
        return try await withTaskCancellationHandler(operation: {
            var me = "", peer = ""
            let compat = "mu-iphone-direct-v1"
            while true {
                try Task.checkCancellation()
                let bytes:Data
                switch try await socket.receive() {
                case .string(let string): bytes = Data(string.utf8)
                case .data(let data): bytes = data
                @unknown default: throw GameServiceError.invalid
                }
                guard let event = try JSONSerialization.jsonObject(with:bytes) as? [String:Any],
                      let kind = event["t"] as? String else { throw GameServiceError.invalid }
                if kind == "leave" || kind == "error" { throw GameServiceError.unavailable }
                if kind == "welcome" || kind == "join" {
                    if kind == "welcome" { me = event["me"] as? String ?? "" }
                    guard !me.isEmpty, let list = event["participants"] as? [[String:Any]],
                          list.count <= 2 else { throw GameServiceError.invalid }
                    let ids = list.compactMap { $0["connectionId"] as? String ?? $0["id"] as? String }
                    guard ids.contains(me) else { throw GameServiceError.invalid }
                    guard let other = ids.first(where:{$0 != me}) else { continue }
                    guard !other.isEmpty, peer.isEmpty || peer == other else { throw GameServiceError.invalid }
                    peer = other
                    let candidate:[String:Any] = ["kind":"mu-cand","v":2,"compat":compat,"match":room,
                        "links":false,"code":mine,"lan":lan,"ext":external,"token":UUID().uuidString]
                    let msg:[String:Any] = ["t":"msg","to":peer,"d":candidate]
                    try await socket.send(.string(String(decoding:try JSONSerialization.data(withJSONObject:msg),as:UTF8.self)))
                } else if kind == "msg", !peer.isEmpty, event["from"] as? String == peer,
                          let d = event["d"] as? [String:Any], d["kind"] as? String == "mu-cand" {
                    guard d["v"] as? Int == 2, d["compat"] as? String == compat,
                          d["match"] as? String == room,
                          (d["code"] as? String)?.uppercased() == opponent.uppercased(),
                          let address = d["ext"] as? String, !address.isEmpty,
                          let local = d["lan"] as? String else { throw GameServiceError.invalid }
                    let sameRouter = address.split(separator:":").first == external.split(separator:":").first
                    return DirectRoute(seat:me.utf8.lexicographicallyPrecedes(peer.utf8) ? 0 : 1,
                                       endpoint:sameRouter && !local.isEmpty ? local : address)
                }
            }
        },onCancel:{ socket.cancel() })
    }
}
