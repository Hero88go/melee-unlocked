// SPDX-License-Identifier: GPL-2.0-or-later
import SwiftUI

struct DirectPlay: View {
    let iso: URL
    @EnvironmentObject private var lobby: Lobby
    @State private var service = "Slippi"
    @State private var opponent = ""
    @State private var search:Task<Void,Never>?
    @State private var room:URLSessionWebSocketTask?
    @State private var status = ""
    private struct Launch:Identifiable {
        let id=UUID()
        let settings:String
    }
    @State private var launch:Launch?
    @Environment(\.scenePhase) private var phase

    private var code:String { opponent.trimmingCharacters(in:.whitespacesAndNewlines).uppercased() }
    private var valid:Bool {
        if service=="Slippi" { return code.range(of:"^[A-Z0-9]{1,6}#[0-9]{1,3}$",options:.regularExpression) != nil }
        return !code.isEmpty && code.utf8.count<=64 && !code.contains(where:{$0.isWhitespace || $0.isNewline})
    }
    private func closeRoom() { room?.cancel(with:.normalClosure,reason:nil); room=nil }
    private func cancel() {
        search?.cancel()
        search=nil
        closeRoom()
        status=""
    }
    private func start() {
        guard valid, search==nil else { return }
        #if DEBUG && targetEnvironment(simulator)
        if ProcessInfo.processInfo.environment["MU_TEST_PRIVATE"]=="loopback", code=="SIM#2" {
            launch=Launch(settings:#"{"service":"Simulator","port":48231,"code":"SIM#2"}"#)
            return
        }
        #endif
        let target=code
        status="Checking account…"
        search=Task { @MainActor in
            defer { if !Task.isCancelled { search=nil } }
            do {
                var version=""
                if service=="Slippi" {
                    guard let account=try SlippiProfile.saved() else {
                        status="Import your user.json in Slippi account first."
                        return
                    }
                    guard account.connectCode.uppercased() != target else {
                        status="Enter your opponent’s code."
                        return
                    }
                    let profile=try await SlippiPublicProfile.refresh(account)
                    try Task.checkCancellation()
                    guard profile.compatibility==1, let checked=profile.latestVersion else {
                        status="Couldn’t verify a compatible Slippi version."
                        return
                    }
                    version=checked
                }
                let port=UInt16.random(in:30000...49999)
                status="Checking network…"
                let raw=await Task.detached {
                    mu_ios_routes(port).map { String(cString:$0) }
                }.value
                try Task.checkCancellation()
                guard let raw, let routes=try? JSONDecoder().decode([String:String].self,from:Data(raw.utf8)),
                      let external=routes["ext"], !external.isEmpty, let lan=routes["lan"] else {
                    status="Couldn’t reach a UDP server. Try another network."
                    return
                }
                var settings:[String:Any]=["port":Int(port),"code":target,"service":service,
                    "lan":lan,"ext":external,"second":routes["second"] ?? "","version":version]
                if service=="YouGame" {
                    status="Waiting for your opponent…"
                    let (ticket,mine)=try await lobby.privateRoom(opponent:target)
                    try Task.checkCancellation()
                    let socket=try ticket.open()
                    room=socket
                    let route=try await DirectRoute.pair(socket:socket,room:ticket.room,mine:mine,
                        opponent:target,lan:lan,external:external)
                    try Task.checkCancellation()
                    settings["seat"]=route.seat
                    settings["peer"]=route.endpoint
                }
                launch=Launch(settings:String(decoding:try JSONSerialization.data(withJSONObject:settings),as:UTF8.self))
                status=""
            } catch {
                guard !Task.isCancelled else { return }
                closeRoom()
                status=(error as? LocalizedError)?.errorDescription ?? "Pairing failed. Check the account and opponent code."
            }
        }
    }
    var body: some View {
        Form {
            Section {
                Picker("Service",selection:$service) {
                    Text("Slippi").tag("Slippi")
                    Text("YouGame").tag("YouGame")
                }.pickerStyle(.segmented)
                TextField("Opponent code",text:$opponent)
                    .textInputAutocapitalization(.characters).autocorrectionDisabled()
                    .accessibilityIdentifier("direct.code")
            }.listRowBackground(Color.panel).disabled(search != nil)
            Section {
                Label("Choose your fighter in game",systemImage:"gamecontroller.fill")
                    .font(.headline).foregroundColor(.silver)
                Text("Use touch or port 1. Pick with A, then press Start. Player 1 chooses the stage.")
                    .foregroundColor(.mist).accessibilityIdentifier("direct.stage")
                LabeledContent("Rules",value:"4 stocks · 8 minutes")
            } footer: {
                Text("Both players must use this version of MU for iPhone. Sign in through the launcher, enter each other’s codes and search together. Direct play shares network addresses with your opponent.")
            }.listRowBackground(Color.panel)
            Section {
                if search != nil {
                    ProgressView()
                    Button("Cancel search",role:.cancel) { cancel() }
                } else {
                    Button("Find opponent") { start() }.disabled(!valid)
                }
                if !status.isEmpty { Text(status).font(.callout).accessibilityIdentifier("direct.status") }
            }.listRowBackground(Color.panel)
        }
        .scrollContentBackground(.hidden).background(MUBackdrop())
        .scrollDismissesKeyboard(.immediately)
        .navigationTitle("Private match")
        .onChange(of:service) { _ in status=""; opponent="" }
        .onChange(of:phase) { value in if value == .background && launch==nil { cancel() } }
        .onDisappear { if launch==nil { cancel() } }
        .fullScreenCover(item:$launch,onDismiss:{ closeRoom() }) { item in
            GameScreen(iso:iso,direct:item.settings,completed:{ outcome in
                status = [1:"You won",0:"Opponent won",2:"Draw",-2:"Match ended early"][Int(outcome)] ?? ""
            })
        }
    }
}
