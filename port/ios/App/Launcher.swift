// SPDX-License-Identifier: GPL-2.0-or-later
import SwiftUI
import UniformTypeIdentifiers
import GameController

extension Color {
    static let ink = Color(red:13/255,green:20/255,blue:38/255)
    static let deep = Color(red:7/255,green:15/255,blue:31/255)
    static let panel = Color(red:20/255,green:36/255,blue:62/255)
    static let accentMU = Color(red:142/255,green:84/255,blue:239/255)
    static let silver = Color(red:232/255,green:238/255,blue:244/255)
    static let foam = Color(red:0.75,green:0.66,blue:1)
    static let mist = Color(red:166/255,green:178/255,blue:190/255)
    static let coral = Color(red: 1, green: 0.42, blue: 0.41)
}
struct MobileLabel: View {
    var body: some View {
        Label("MOBILE", systemImage: "iphone")
            .font(.system(size: 11, weight: .heavy, design: .rounded)).tracking(0.8)
            .foregroundColor(.foam).padding(.horizontal, 9).padding(.vertical, 6)
            .background(Color.foam.opacity(0.11), in: Capsule())
            .overlay(Capsule().stroke(Color.foam.opacity(0.32)))
    }
}
struct MainAction: ButtonStyle {
    func makeBody(configuration: Configuration) -> some View {
        configuration.label.font(.headline).frame(maxWidth: .infinity).padding(.vertical, 15)
            .foregroundColor(.white).background(LinearGradient(colors:[.accentMU,Color(red:0.37,green:0.19,blue:0.74)],startPoint:.top,endPoint:.bottom),in:RoundedRectangle(cornerRadius:9))
            .overlay(RoundedRectangle(cornerRadius:9).stroke(.white.opacity(0.2)))
            .opacity(configuration.isPressed ? 0.7 : 1)
    }
}
extension View {
    func card() -> some View {
        self.padding(18).frame(maxWidth: .infinity, alignment: .leading)
            .background(Color.panel, in: RoundedRectangle(cornerRadius: 22, style: .continuous))
    }
}
@main
struct MeleeUnlocked: App {
    @StateObject private var library = Library()
    @StateObject private var pads = Controllers()
    @StateObject private var lobby = Lobby()
    @Environment(\.scenePhase) var phase
    var body: some Scene {
        WindowGroup {
            NavigationStack {
                Launcher().toolbar(.hidden, for: .navigationBar)
            }
            .tint(.foam).preferredColorScheme(.dark)
            .environmentObject(library).environmentObject(pads).environmentObject(lobby)
            .onAppear { pads.setActive(phase == .active) }
            .onChange(of: phase) { pads.setActive($0 == .active) }
        }
    }
}
struct Launcher: View {
    @EnvironmentObject private var library: Library
    @EnvironmentObject private var pads: Controllers
    @State private var importing = false
    @State private var confirmRemoval = false
    @State private var testing = false
    @State private var playing = false
    @Environment(\.verticalSizeClass) private var height

    var body: some View {
        ScrollView {
            let compact = height == .compact
            VStack(spacing:16) {
                HStack(spacing:14) {
                    Image("MUBrand").resizable().scaledToFit().frame(width:compact ? 92 : 118)
                        .accessibilityLabel("Melee Unlocked")
                    Spacer()
                    MobileLabel()
                }.padding(.vertical,compact ? 0 : 6)
                LazyVGrid(columns:Array(repeating:GridItem(.flexible(),spacing:16,alignment:.top),count:compact ? 2 : 1),
                          alignment:.leading,spacing:16) {
                    VStack(alignment:.leading,spacing:10) {
                        heading("Play")
                        discCard
                    }
                    VStack(alignment:.leading,spacing:10) {
                        heading("Game")
                        VStack(spacing:0) {
                            NavigationLink { PortsView() } label: {
                                row("Controllers","gamecontroller.fill",detail:pads.title(pads.seats.ids[0] ?? Seats.touch))
                            }
                            Divider()
                            Button { testing=true } label: { row("Test controls","hand.tap.fill") }
                            if library.disc != nil {
                                Divider()
                                NavigationLink { Recordings(iso:library.location) } label: {
                                    row("Slippi replays","film.stack")
                                }
                            }
                        }.padding(.horizontal,14).background(Color.panel.opacity(0.66),in:RoundedRectangle(cornerRadius:11))
                        heading("Online")
                        VStack(spacing:0) {
                            NavigationLink { SlippiAccountView() } label: { row("Slippi account","person.crop.circle") }
                            Divider()
                            NavigationLink { LobbyView() } label: { row("YouGame lobby","person.2.fill") }
                        }.padding(.horizontal,14).background(Color.panel.opacity(0.66),in:RoundedRectangle(cornerRadius:11))
                    }
                }
                HStack {
                    Text("MU  "+(Bundle.main.object(forInfoDictionaryKey:"CFBundleShortVersionString") as? String ?? ""))
                    Spacer()
                    Text("iPhone beta")
                }.font(.footnote.monospacedDigit()).foregroundColor(.mist)
            }.padding(.horizontal,20).padding(.vertical,14).frame(maxWidth:960)
        }
        .background(MUBackdrop())
        .fileImporter(isPresented: $importing, allowedContentTypes: [.data]) { result in
            switch result {
            case .success(let file): library.select(file)
            case .failure(let error): library.error = error.localizedDescription
            }
        }
        .alert("Couldn’t open the ISO", isPresented: Binding(get: { library.error != nil },
                set: { if !$0 { library.error = nil } })) {
            Button("OK") { library.error = nil }
        } message: { Text(library.error ?? "") }
        .confirmationDialog("Remove the app’s copy? The original in Files stays where it is.",
                            isPresented: $confirmRemoval, titleVisibility: .visible) {
            Button("Remove ISO",role: .destructive) { library.remove() }
        }
        .fullScreenCover(isPresented: $playing) { GameScreen(iso:library.location) }
        #if DEBUG && targetEnvironment(simulator)
        .onAppear {
            if library.disc != nil && ProcessInfo.processInfo.arguments.contains("-mu-test-play") { playing = true }
        }
        #endif
        .fullScreenCover(isPresented: $testing) { TouchDeck() }
    }
    private func heading(_ title:String) -> some View {
        HStack(spacing:8) {
            Capsule().fill(Color.accentMU).frame(width:4,height:15)
            Text(title.uppercased()).tracking(1.8).font(.caption.bold()).foregroundStyle(Color.silver)
            Rectangle().fill(Color.mist.opacity(0.18)).frame(height:1)
        }.padding(.top,3)
    }
    private func row(_ title:String,_ icon:String,detail:String?=nil) -> some View {
        HStack(spacing:12) {
            Image(systemName:icon).frame(width:23).foregroundColor(.foam)
            Text(title).font(.body.weight(.semibold)).foregroundColor(.silver)
            Spacer()
            if let detail { Text(detail).font(.caption).lineLimit(1).foregroundColor(.mist) }
            Image(systemName:"chevron.right").font(.caption.bold()).foregroundColor(.mist)
        }.frame(maxWidth:.infinity,minHeight:51).contentShape(Rectangle()).accessibilityElement(children:.ignore).accessibilityLabel(title)
    }
    private var discCard: some View {
        VStack(alignment:.leading,spacing:12) {
            if let progress=library.progress {
                Text(progress == 0 ? "Checking disc…" : "Saving disc…").font(.headline)
                ProgressView(value:progress).tint(.foam)
                Button("Cancel") { library.cancel() }
            } else if let disc=library.disc {
                HStack(spacing:12) {
                    if let pixels=disc.banner {
                        DiscDisplay(rgba:pixels).frame(width:96,height:32).clipShape(RoundedRectangle(cornerRadius:4))
                            .accessibilityLabel("Disc banner")
                    }
                    VStack(alignment:.leading,spacing:3) {
                        Text("Melee").font(.headline)
                        Text("NTSC 1.02").font(.caption.monospacedDigit()).foregroundColor(.mist)
                    }
                    Spacer()
                    Menu {
                        Button { importing=true } label: { Label("Replace ISO",systemImage:"arrow.triangle.2.circlepath") }
                        Button(role:.destructive) { confirmRemoval=true } label: { Label("Remove ISO",systemImage:"trash") }
                    } label: { Image(systemName:"ellipsis.circle").font(.title2).frame(width:44,height:44) }
                    .accessibilityLabel("Manage disc")
                }
                Button { playing=true } label: { Label("Play local",systemImage:"play.fill") }
                    .buttonStyle(MainAction()).accessibilityIdentifier("play.local")
                NavigationLink { DirectPlay(iso:library.location) } label: {
                    Label("Private match",systemImage:"person.2.fill").font(.headline)
                        .frame(maxWidth:.infinity,minHeight:48).foregroundColor(.silver)
                        .background(Color.deep.opacity(0.55),in:RoundedRectangle(cornerRadius:9))
                        .overlay(RoundedRectangle(cornerRadius:9).stroke(Color.accentMU.opacity(0.8)))
                }.accessibilityIdentifier("direct.open")
            } else {
                Text("Choose your Melee disc").font(.title3.bold())
                Text("Select your NTSC 1.02 ISO in Files. MU saves a copy on this iPhone.").foregroundColor(.mist)
                Button { importing=true } label: { Label("Choose ISO",systemImage:"folder.fill") }.buttonStyle(MainAction())
            }
        }.card()
    }
}

struct MUBackdrop:View {
    var body:some View {
        ZStack {
            RadialGradient(colors:[.panel,.ink,.deep],center:UnitPoint(x:0.22,y:0.1),startRadius:0,endRadius:720)
            GeometryReader { geo in
                Path { p in
                    for i in 0..<4 {
                        let x=geo.size.width*0.74+CGFloat(i)*13
                        p.move(to:CGPoint(x:x,y:0))
                        p.addLine(to:CGPoint(x:x-320,y:geo.size.height))
                    }
                }.stroke(Color.accentMU.opacity(0.075),lineWidth:5)
            }
        }.ignoresSafeArea()
    }
}

struct PortsView: View {
    @EnvironmentObject private var pads: Controllers
    @State private var testing = false
    @State private var playing = false
    var body: some View {
        List {
            Section {
                ForEach(0..<4,id:\.self) { port in
                    Picker("P\(port+1)", selection: Binding(get: { pads.seats.ids[port] ?? "" },
                        set: { pads.move($0.isEmpty ? nil : $0, to: port) })) {
                        Text("Available").tag("")
                        ForEach(pads.ids,id:\.self) { id in Text(pads.title(id)).tag(id) }
                    }
                }
            } header: { Text("Local players") } footer: {
                Text("Assign a controller to a port. Choosing an occupied controller swaps the players.")
            }
            Section("Button mappings") {
                ForEach(pads.ids,id:\.self) { id in
                    NavigationLink { MappingView(id:id) } label: {
                        Label(pads.title(id),systemImage: id == Seats.touch ? "hand.tap.fill" : "gamecontroller.fill")
                    }
                }
                Button("Test controls and edit touch layout") { testing = true }
            }
            Section("Connect a controller") {
                Text("Pair a Switch Pro Controller, Joy-Con, DualShock 4 or another supported gamepad in Settings → Bluetooth.")
                Text("For Lossless, try PC/XInput mode with one pad in port 1 over USB-C. For Mayflash, try PC mode. Check the list above for detection.")
                Text("Adapters, including Nintendo’s official adapter, must appear as controllers in iOS. Direct adapter access is unavailable in this build.")
                Button("Refresh devices") { pads.refresh() }
            }
        }.scrollContentBackground(.hidden).background(MUBackdrop()).navigationTitle("Controllers").fullScreenCover(isPresented:$testing) { TouchDeck() }
    }
}

struct MappingView: View {
    let id: String
    @EnvironmentObject private var pads: Controllers
    @State private var capture: Action?
    @State private var prior = Sample()
    private var profile: Profile { pads.profile(id) }
    private func field<T>(_ path: WritableKeyPath<Profile,T>) -> Binding<T> {
        Binding(get: { profile[keyPath:path] }, set: {
            var p = profile; p[keyPath:path] = $0; pads.update(id,p)
        })
    }
    private func name(_ a: Action) -> String {
        if id == Seats.touch { return a.title }
        if let name = pads.inputName(a,on:id), !name.isEmpty { return name }
        switch a {
        case .l: return "Left trigger"
        case .r: return "Right trigger"
        case .z: return "Right shoulder"
        case .light: return "Left shoulder"
        case .start: return "Menu"
        default: return a.title
        }
    }
    var body: some View {
        List {
            if id != Seats.touch {
                Section("Detected by iOS") {
                    if let device = pads.devices[id] {
                        LabeledContent("Profile", value:device.productCategory)
                        if device.extendedGamepad == nil {
                            Text("Limited controller. Only movement, A, X and Menu are available.")
                        } else if let raw = pads.samples[id] {
                            LabeledContent("Left trigger", value:raw[.l].formatted(.percent))
                            LabeledContent("Right trigger", value:raw[.r].formatted(.percent))
                        }
                    } else { Text("Disconnected") }
                }
                Section("Quick bind") {
                    if let target = capture {
                        Button("Press a button for \(target.title) · Cancel") { capture = nil }
                    } else {
                        Menu("Choose an action, then press a button") {
                            ForEach(Action.buttons) { target in Button(target.title) { prior = pads.samples[id] ?? Sample(); capture = target } }
                        }
                    }
                }
            }
            Section {
                ForEach(Action.buttons) { source in
                    Picker(selection: Binding(get: { profile.targets[source.id] }, set: { target in
                        var p = profile; p.assign(source,to:target); pads.update(id,p)
                    })) {
                        ForEach(Action.allCases) { action in Text(action.title).tag(action) }
                    } label: {
                        Text(name(source)).foregroundColor((pads.samples[id]?[source] ?? 0) > 0 ? .foam : .white)
                    }
                }
            } header: { Text("Button → GameCube action") }
              footer: { Text("Choosing an action that’s already assigned swaps the two bindings.") }
            Section("Sticks and triggers") {
                Toggle("Swap sticks", isOn: field(\.swapSticks))
                Text("Dead zone  \(Int(profile.deadzone * 100))%")
                Slider(value: field(\.deadzone),in: 0...0.4,step: 0.01)
                Text("Trigger click  \(Int(profile.click * 100))%")
                Slider(value: field(\.click),in: 0.1...1,step: 0.01)
                Button("Reset mappings") { capture = nil; pads.update(id,Profile()) }
            }
        }.scrollContentBackground(.hidden).background(MUBackdrop()).navigationTitle(pads.title(id))
        .onChange(of: pads.samples[id]) { input in
            guard let input else { capture = nil; return }
            defer { prior = input }
            guard let target = capture,
                  let button = Action.buttons.first(where: { prior[$0] <= 0.6 && input[$0] > 0.6 }) else { return }
            var p = profile
            p.assign(button, to: target)
            pads.update(id, p)
            capture = nil
        }
    }
}
