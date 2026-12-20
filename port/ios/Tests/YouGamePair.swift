// SPDX-License-Identifier: GPL-2.0-or-later
import Foundation
@main
struct YouGamePair {
    static func main() async throws {
        let port = Int(CommandLine.arguments[1])!
        let client = URLSession(configuration: .ephemeral,delegate:NoRedirects(),delegateQueue:nil)
        func local(_ url: URL, socket: Bool = false) -> URL {
            var parts = URLComponents(url:url,resolvingAgainstBaseURL:false)!
            parts.host = "127.0.0.1"
            parts.port = port
            parts.scheme = socket ? "ws" : "http"
            return parts.url!
        }
        var api = YouGameAPI()
        api.send = { original in
            precondition(original.url?.host == "yougame.co")
            var request = original
            request.url = local(original.url!)
            let (data,response) = try await client.data(for:request)
            return (data,(response as! HTTPURLResponse).statusCode)
        }
        api.wait = { _ in try Task.checkCancellation() }
        var players = [(String,YouGameAPI.Identity)]()
        for _ in 0..<2 {
            let prompt = try await api.begin()
            let grant = try await api.approve(prompt)
            let refreshed = try await api.renew(grant.refresh_token!)
            let identity = try await api.identity(refreshed.access_token)
            let rank = try await api.singlesRank(refreshed.access_token)
            let (me,others) = try await api.roster(refreshed.access_token)
            precondition(me == identity.code && others.count == 2 && rank.matches == 12)
            players.append((refreshed.access_token,identity))
        }
        precondition(players[0].1.account != players[1].1.account)
        print("PASS  two desktop fixture accounts approved, refreshed, loaded standings and rosters")
        var rooms = [YouGameAPI.RoomTicket]()
        for i in 0..<2 {
            let room = try await api.directTicket(token:players[i].0,me:players[i].1,
                opponent:players[1-i].1.code,version:"1.0.98")
            rooms.append(room)
        }
        precondition(rooms[0].room == rooms[1].room && rooms[0].ticket != rooms[1].ticket)
        let sockets = try rooms.map { client.webSocketTask(with:local(try $0.endpoint(),socket:true)) }
        defer { for s in sockets { s.cancel(with:.normalClosure,reason:nil) } }
        let ports = [Int.random(in:30000..<40000), Int.random(in:40000..<50000)]
        let codes = players.map { $0.1.code }
        let room = rooms[0].room
        @Sendable func route(_ i:Int) async throws -> DirectRoute {
            let address = "127.0.0.1:\(ports[i])"
            sockets[i].resume()
            return try await DirectRoute.pair(socket:sockets[i],room:room,mine:codes[i],
                opponent:codes[1-i],lan:address,external:address)
        }
        async let first = route(0)
        async let second = route(1)
        let paired = try await [first,second]
        precondition(paired[0].seat != paired[1].seat)
        for i in 0..<2 {
            precondition(paired[i].endpoint == "127.0.0.1:\(ports[1-i])")
            print("ROUTE \(paired[i].seat) \(ports[i]) \(paired[i].endpoint)")
        }
        print("PASS  reciprocal Direct tickets, same room, authenticated WebSockets and bidirectional signaling")
    }
}
