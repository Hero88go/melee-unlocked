// The Brawl Online style in SwiftUI (owner 12-18: "the swift look in both styles ... but to look native mac"): the
// Windows style's layout (pages and Bailey on the left, the lobby in the middle, the players rail on the right, the
// status line along the bottom) in its own colours, made of the same standard Mac parts as the Mac style. The Mac
// style's own window (ContentView) is not changed by any of this. launcher.ini macstyle=2, or --brawl-native, picks it.
// SPDX-License-Identifier: GPL-2.0-or-later
import AppKit
import SwiftUI

/// Which SwiftUI window: the Mac style (false) or the Brawl Online style (true).
@MainActor
final class StyleChoice: ObservableObject {
  static let shared = StyleChoice()
  @Published var brawl = false
  static func iniValue() -> String {
    let home = ProcessInfo.processInfo.environment["HOME"] ?? NSHomeDirectory()
    let ini = (try? String(contentsOfFile: home + "/Library/Application Support/Melee Unlocked/launcher.ini", encoding: .utf8)) ?? ""
    return ini.split(whereSeparator: \.isNewline).first { $0.hasPrefix("macstyle=") }.map { String($0.dropFirst(9)) } ?? ""
  }
  func set(brawl: Bool) {
    Core.act("ini", ["key": "macstyle", "s": brawl ? "2" : ""])
    self.brawl = brawl
  }
}

/// The Brawl Online palette (launcher_skin_palette.h through mu_get("skin")).
struct BrawlColors {
  let page, pageTop, shell, raised, accent, text2: Color
  init(_ j: J) {
    func c(_ k: String) -> Color { let v = j[k].i(); return Color(.sRGB, red: Double((v >> 16) & 255) / 255, green: Double((v >> 8) & 255) / 255, blue: Double(v & 255) / 255) }
    page = c("page"); pageTop = c("page_top"); shell = c("shell"); raised = c("raised"); accent = c("accent"); text2 = c("text2")
  }
}

struct BrawlRoot: View {
  @EnvironmentObject var store: Store
  var body: some View {
    let colors = BrawlColors(Core.get("skin"))
    let lobby = store.page == .play || store.page == .spectate
    VStack(spacing: 0) {
      HStack(spacing: 0) {
        BrawlSidebar(colors: colors).frame(width: 216)
        Divider()
        VStack(spacing: 0) {
          if lobby { BrawlPageHeader() }
          center
        }
        .frame(maxWidth: .infinity, maxHeight: .infinity)
        .background(LinearGradient(colors: [colors.pageTop, colors.page], startPoint: .top, endPoint: .center))
        if lobby && !store.app["options"]["lobby_beta"].b {
          Divider()
          PlayersPane().frame(width: 272).background(colors.shell)
        }
      }
      StatusBar()
    }
    .background(colors.shell)
    .tint(colors.accent)
    .preferredColorScheme(.dark)
    .overlay(alignment: .top) { ToastView() }
    .onDrop(of: [.fileURL], isTargeted: nil) { items in
      guard items.count == 1 else { return false }
      _ = items[0].loadObject(ofClass: URL.self) { url, _ in
        if let url, url.isFileURL { DispatchQueue.main.async { MainActor.assumeIsolated { dropFile(url.path, store: Store.shared) } } }
      }
      return true
    }
  }
  @ViewBuilder var center: some View {
    switch store.page {
    case .play:
      // The Beta lobby is the Mac style's own (rooms and chat); the first lobby is laid out as on Windows, with the
      // players in the rail beside it.
      if store.app["options"]["lobby_beta"].b { BetaPlayPage() } else { BrawlClassicPlay() }
    default: PageView(page: store.page)
    }
  }
}

/// Play and Spectate's header: the page's name large, the players in-game, Play Melee on the right.
struct BrawlPageHeader: View {
  @EnvironmentObject var store: Store
  var body: some View {
    let l = store.lobby
    HStack(alignment: .firstTextBaseline, spacing: 12) {
      Text(store.page.title).font(.system(size: 34, weight: .bold)).italic()
      if store.page == .play && l["known"].b {
        Label(onlineCount(l["online"].i()), systemImage: "circle.fill")
          .labelStyle(.titleAndIcon).foregroundStyle(.secondary).imageScale(.small).lineLimit(1).minimumScaleFactor(0.8)
      }
      if store.page == .spectate && !l["live"].a.isEmpty {
        Label(String(format: L("%d live"), l["live"].a.count), systemImage: "dot.radiowaves.left.and.right").foregroundStyle(.secondary)
      }
      if l["preview"].b { Text(L("Preview")).font(.caption).padding(.horizontal, 6).background(.orange.opacity(0.25), in: Capsule()) }
      Spacer()
      if store.page == .play {
        Button { playMelee(store) } label: { Label(store.app["playing"].b ? L("Running") : L("Play Melee"), systemImage: "play.fill").frame(minWidth: 150) }
          .buttonStyle(.borderedProminent).controlSize(.large).disabled(store.app["playing"].b)
      }
    }
    .padding(.horizontal, 24).padding(.top, 18).padding(.bottom, 4)
  }
}

/// Play with no disc yet opens the disc picker first (as the Windows style does).
@MainActor func playMelee(_ store: Store, pick: () -> String? = {
  pickFile(L("Choose your Melee NTSC 1.02 disc image"), ["iso", "gcm", "rvz", "wia"])
}) {
  guard !store.app["playing"].b else { return }
  if !store.app["iso_ok"].b {
    guard let path = pick() else { return }
    Core.act("choose_disc", ["s": path])
    guard store.app["iso_ok"].b else { return }
  }
  Core.act("play")
}

/// The first lobby in the Windows order: queues and your rank on top, the public rooms under them.
struct BrawlClassicPlay: View {
  @EnvironmentObject var store: Store
  @State private var joinText = ""
  var body: some View {
    VStack(alignment: .leading, spacing: 16) {
      HStack(alignment: .top, spacing: 16) { QueuesBox(); RankBox() }
      GroupBox {
        VStack(alignment: .leading, spacing: 8) {
          Text(L("Public rooms")).font(.title3.weight(.semibold))
          HStack {
            TextField(L("Room name, code or invite link"), text: $joinText).textFieldStyle(.roundedBorder).frame(minWidth: 150)
              .onSubmit { join() }
            Button(L("Join")) { join() }.disabled(joinText.isEmpty)
            CopyRoomButton()
            CreateRoomButton().buttonStyle(.borderedProminent)
          }
          RoomsTable()
        }
        .padding(6)
      }
      .frame(maxHeight: .infinity)
    }
    .padding(.horizontal, 24).padding(.vertical, 12)
  }
  func join() { Core.act("join_text", ["s": joinText]); joinText = "" }
}

/// The Windows sidebar: the pages, the Beta and Opponent stages buttons, Bailey, your card, the tools.
struct BrawlSidebar: View {
  @EnvironmentObject var store: Store
  let colors: BrawlColors
  var body: some View {
    let o = store.app["options"], yg = store.app["yougame"]
    VStack(alignment: .leading, spacing: 10) {
      Text("Melee Unlocked").font(.title2.weight(.bold)).padding(.horizontal, 10).padding(.top, 14)
      List(selection: Binding(get: { store.page }, set: { if let p = $0 { store.page = p; store.refresh() } })) {
        ForEach([Page.play, .spectate, .game, .replays, .mods, .build]) { p in
          Label(p.title, systemImage: p.symbol).tag(p).badge(p == .spectate ? store.lobby["live"].a.count : 0)
        }
      }
      .listStyle(.sidebar)
      .scrollContentBackground(.hidden)
      .scrollDisabled(true)
      .frame(height: 6 * 32 + 16)
      VStack(spacing: 8) {
        Button { Core.act("option", ["s": "lobby_beta", "b": !o["lobby_beta"].b]) } label: {
          Text(o["lobby_beta"].b ? L("Leave the Beta") : L("Try the Beta lobby")).frame(maxWidth: .infinity)
        }.buttonStyle(.borderedProminent)
        Toggle(L("Opponent stages"), isOn: Binding(get: { o["sb_downloads"].b }, set: { Core.act("option", ["s": "sb_downloads", "b": $0]) }))
          .toggleStyle(.switch).controlSize(.small)
      }
      .padding(.horizontal, 12)
      GeometryReader { g in RailPicture(height: min(170, g.size.height)).frame(maxWidth: .infinity, maxHeight: .infinity, alignment: .bottom) }
        .frame(minHeight: 0, maxHeight: .infinity)
      // Your card: your YouGame page when signed in, else Sign in.
      Button { Core.act(yg["signed_in"].b ? "yg_page" : "yg_connect") } label: {
        HStack(spacing: 8) {
          if yg["signed_in"].b { Avatar(main: store.lobby["me"]["main"].i(-1), name: yg["name"].s, size: 30) }
          else { Image(systemName: "person.2.fill").font(.title3).foregroundStyle(.secondary).frame(width: 30) }
          VStack(alignment: .leading, spacing: 1) {
            Text(yg["signed_in"].b ? (yg["name"].s.isEmpty ? yg["code"].s : yg["name"].s) : L("Sign in"))
              .font(.headline).lineLimit(1).minimumScaleFactor(0.78).allowsTightening(true)
              .help(yg["name"].s)
            Text(yg["signed_in"].b ? yg["code"].s : (yg["message"].s.isEmpty ? L("with a YouGame code") : yg["message"].s))
              .font(.caption).foregroundStyle(.secondary).lineLimit(2).minimumScaleFactor(0.85)
          }
          .frame(maxWidth: .infinity, alignment: .leading)
          if yg["signed_in"].b { TierBadge(tier: store.lobby["me_tier"].i(-1), size: 24) }
        }
        .padding(10).frame(maxWidth: .infinity).background(colors.raised, in: RoundedRectangle(cornerRadius: 9))
      }
      .buttonStyle(.plain).padding(.horizontal, 12)
      HStack {
        SettingsLink { Image(systemName: "gearshape").frame(maxWidth: .infinity) }.buttonStyle(.borderless).foregroundStyle(.secondary).help(L("Settings"))
        tool("paintpalette", L("Launcher color")) { LauncherColor.shared.show(store.app["skin_color"].i()) }
        tool("ladybug", L("Report a problem")) { store.page = .report }
        tool("bubble.left.and.bubble.right", L("Community Discord")) { Core.open("https://discord.gg/nw9h5uj4K9") }
      }
      .padding(.horizontal, 12).padding(.bottom, 10)
    }
  }
  func tool(_ symbol: String, _ help: String, _ run: @escaping () -> Void) -> some View {
    Button(action: run) { Image(systemName: symbol).frame(maxWidth: .infinity) }.buttonStyle(.borderless).foregroundStyle(.secondary).help(help)
  }
}
