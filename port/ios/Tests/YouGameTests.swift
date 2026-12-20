// SPDX-License-Identifier: GPL-2.0-or-later
import Foundation

func testYouGame() async throws {
    var api = YouGameAPI()
    var delays: [Int] = []
    var replies = [
        (200,#"{"client_id":"test"}"#),
        (200,#"{"device_code":"example+a&b","user_code":"test","verification_uri":"https://yougame.co/device","expires_in":60,"interval":2}"#),
        (400,#"{"error":"authorization_pending"}"#),
        (400,#"{"error":"slow_down"}"#),
        (200,#"{"access_token":"fixture"}"#),
        (200,#"{"code":"ONE#1","username":"example","name":"Player One"}"#),
        (200,#"{"players":[{"username":"Myself","friend":"you"},{"username":"Other"},{"username":"OTHER"},{"username":null}]}"#)
    ]
    api.wait = { delays.append($0) }
    api.send = { req in
        assert(req.url?.host == "yougame.co" && req.url?.scheme == "https")
        if req.url?.path == "/oauth/token" {
            let data = String(decoding:req.httpBody!,as:UTF8.self)
            assert(data.contains("device_code=example%2Ba%26b"))
        }
        if req.url?.path.hasPrefix("/api/") == true {
            assert(req.value(forHTTPHeaderField:"Authorization") == "Bearer fixture")
        }
        let (code,body) = replies.removeFirst()
        return (Data(body.utf8),code)
    }
    let prompt = try await api.begin()
    let tokens = try await api.approve(prompt)
    assert(delays == [2,2,7])
    let me = try await api.identity(tokens.access_token)
    assert(me.code == "ONE#1" && me.display == "Player One")
    let (own,players) = try await api.roster(tokens.access_token)
    assert(own == "Myself" && players.map(\.id) == ["other"] && replies.isEmpty)
    replies = [(200,#"{"rank":{"placed":true,"matches":12,"label":"Gold","rating":1234.7}}"#),
               (200,#"{"rank":{"placed":false,"matches":3,"rating":1300}}"#),
               (200,#"{"rank":{"placed":true,"matches":-1,"rating":1200}}"#)]
    let placed = try await api.singlesRank(tokens.access_token)
    assert(placed.summary == "Gold · 1235" && placed.matches == 12)
    let unplaced = try await api.singlesRank(tokens.access_token)
    assert(unplaced.summary == "Placement matches")
    do {
        _ = try await api.singlesRank(tokens.access_token)
        fatalError("invalid standing accepted")
    } catch GameServiceError.invalid { }
    print("PASS  YouGame ranked singles, placements and invalid standings")
    let mobile = YouGameAPI.devices(in:["mobile:Test":990,"mobile:old":880,"mobile:future":1200,
                                         "search:other":999,"mobile:test2":"ignore"],now:1000)
    assert(mobile == ["test"])
    replies = [(200,#"{"client_id":"test"}"#),(200,#"{"device_code":"x","user_code":"test","verification_uri":"https://example.org"}"#)]
    do {
        _ = try await api.begin()
        fatalError("unexpected verification host")
    } catch GameServiceError.invalid { }
    replies = [(400,#"{"error":"access_denied"}"#)]
    do {
        _ = try await api.approve(prompt)
        fatalError("approval error ignored")
    } catch GameServiceError.denied { }
    print("PASS  YouGame device approval, retry intervals, roster, MOBILE expiry and rejected sign-in")
}
