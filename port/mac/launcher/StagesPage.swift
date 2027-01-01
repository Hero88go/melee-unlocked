// People's custom stages in the Mac style: look, rate, download, play, and upload your own. The data and every rule are
// the shared core's (port/app/launcher_stages.h, through bridge.cpp); this only shows them.
// SPDX-License-Identifier: GPL-2.0-or-later
import AppKit
import SwiftUI

@MainActor
enum StagePictures {
  private static var kept: [String: NSImage] = [:]
  /// The stage's picture once it is here. The core asks for it on the first call and has checked it before handing it out.
  static func of(_ id: String) -> NSImage? {
    if let i = kept[id] { return i }
    let text = Core.get("stage_pic", ["id": id])["jpeg"].s
    guard !text.isEmpty, let d = Data(base64Encoded: text), let i = NSImage(data: d) else { return nil }
    if kept.count > 200 { kept.removeAll() }
    kept[id] = i
    return i
  }
}

struct StagePicture: View {
  let card: J
  var body: some View {
    ZStack {
      Rectangle().fill(.quaternary)
      if card["pic"].b, let i = StagePictures.of(card["id"].s) { Image(nsImage: i).resizable().interpolation(.high).scaledToFill() }
      else { Image(systemName: "mountain.2").font(.title).foregroundStyle(.secondary) }
    }
    .aspectRatio(16.0 / 9.0, contentMode: .fit)
    .clipped()
    .accessibilityHidden(true)
  }
}

struct StageStars: View {
  let value: Double
  var size: CGFloat = 12
  var body: some View {
    HStack(spacing: 2) {
      ForEach(0..<5, id: \.self) { i in
        Image(systemName: value >= Double(i) + 0.5 ? "star.fill" : "star").font(.system(size: size))
          .foregroundStyle(value >= Double(i) + 0.5 ? Color.yellow : Color.secondary)
      }
    }
    .accessibilityElement(children: .ignore)
    .accessibilityLabel(String(format: "%.1f / 5", value))
  }
}

/// Get, how far it is, or Play it.
struct StageGetButton: View {
  @EnvironmentObject var store: Store
  let card: J
  var wide = true
  var body: some View {
    let id = card["id"].s, moving = card["progress"].i(-1)
    if moving >= 0 {
      ProgressView(value: Double(moving), total: 100) { Text(L("Getting it...")).font(.caption) }
    } else if card["installed"].b {
      Button { StagesPage.play(store) } label: { Label(L("Play it"), systemImage: "checkmark").frame(maxWidth: wide ? .infinity : nil) }
    } else {
      Button { Core.act("stage_get", ["s": id]) } label: { Text(L("Get")).frame(maxWidth: wide ? .infinity : nil) }.buttonStyle(.borderedProminent)
    }
  }
}

struct StageCard: View {
  @EnvironmentObject var store: Store
  let card: J
  var body: some View {
    VStack(alignment: .leading, spacing: 6) {
      Button { Core.act("stage_open", ["s": card["id"].s]) } label: {
        VStack(alignment: .leading, spacing: 4) {
          StagePicture(card: card).clipShape(RoundedRectangle(cornerRadius: 7))
          Text(card["name"].s).font(.headline).lineLimit(1).help(card["name"].s)
          Text(L("by {}", replacing: card["by"].s)).font(.caption).foregroundStyle(.secondary).lineLimit(1)
          HStack(spacing: 6) {
            StageStars(value: card["stars"].d)
            if card["votes"].i() > 0 { Text(String(format: "%.1f (%d)", card["stars"].d, card["votes"].i())).font(.caption).foregroundStyle(.secondary) }
            Spacer(minLength: 0)
            if card["reports"].i() > 0 { Text(L("{} reports", replacing: card["reports"].i())).font(.caption).foregroundStyle(.red) }
            else { Label(String(card["gets"].i()), systemImage: "arrow.down.circle").font(.caption).foregroundStyle(.secondary) }
          }
        }
        .contentShape(Rectangle())
      }
      .buttonStyle(.plain)
      .accessibilityLabel(card["name"].s)
      StageGetButton(card: card)
    }
    .padding(8)
    .background(.background.secondary, in: RoundedRectangle(cornerRadius: 10))
  }
}

struct StagesPage: View {
  @EnvironmentObject var store: Store
  @State private var tab = 0
  @State private var search = ""
  @State private var uploading = false

  static func play(_ store: Store) {
    store.say("In the game: VS Mode, then Custom stage on the stage select.")
    if !store.app["playing"].b { playMelee(store) }
  }
  private func load() { Core.act("stages_show", ["n": tab, "s": search]) }

  var body: some View {
    let v = store.stages
    VStack(alignment: .leading, spacing: 12) {
      if v["open"].b { StageDetail(v: v) } else { list(v) }
    }
    .padding(14)
    .frame(maxWidth: .infinity, maxHeight: .infinity, alignment: .topLeading)
    .navigationTitle(L("Stages"))
    .onAppear { if !store.stages["asked"].b { load() } else { tab = store.stages["tab"].i() } }
    .onChange(of: tab) { load() }
    .onChange(of: store.app["yougame"]["signed_in"].b) { load() }
    .task(id: search) {
      guard search != store.stages["query"].s else { return }
      try? await Task.sleep(for: .milliseconds(400))
      if !Task.isCancelled { load() }
    }
    .sheet(isPresented: $uploading) { StageUpload(shown: $uploading).environmentObject(store) }
  }

  @ViewBuilder private func list(_ v: J) -> some View {
    HStack {
      Picker("", selection: $tab) {
        Text(L("Popular")).tag(0); Text(L("New")).tag(1); Text(L("Top rated")).tag(2); Text(L("Mine")).tag(3)
        if v["moderator"].b { Text(L("Reported")).tag(4) }
      }
      .pickerStyle(.segmented).labelsHidden().frame(maxWidth: 420)
      Spacer()
      TextField(L("Name or creator"), text: $search).textFieldStyle(.roundedBorder).frame(maxWidth: 200)
      Button { upload(v) } label: { Label(L("Upload a stage"), systemImage: "square.and.arrow.up") }
    }
    let cards = v["cards"].a
    if !v["problem"].s.isEmpty {
      empty(L(v["problem"].s), "wifi.exclamationmark") { Button(L("Try again")) { load() } }
    } else if cards.isEmpty {
      if v["loading"].b { ProgressView(L("Loading stages...")).frame(maxWidth: .infinity, maxHeight: .infinity) }
      else if tab == 3 && !v["signed_in"].b { empty(L("Connect YouGame to see your stages."), "person.crop.circle") { Button(L("Connect YouGame")) { Core.act("yg_connect") } } }
      else if tab == 3 && v["needs_approval"].b { empty(L(v["approving"].b ? "Press Approve in your browser." : "YouGame asks you to approve Stages once."), "checkmark.shield") { if !v["approving"].b { Button(L("Approve")) { Core.act("stages_approve") } } } }
      else { empty(L(tab == 3 ? "You haven't uploaded a stage yet." : search.isEmpty ? "No stages here yet. Upload the first one." : "No stage with that name or creator."), "mountain.2") { EmptyView() } }
    } else {
      ScrollView {
        LazyVGrid(columns: [GridItem(.adaptive(minimum: 210, maximum: 300), spacing: 12)], spacing: 12) {
          ForEach(cards.indices, id: \.self) { i in
            StageCard(card: cards[i]).onAppear { if i >= cards.count - 3 && cards.count < v["total"].i() { Core.act("stages_more") } }
          }
        }
        .padding(.bottom, 10)
      }
    }
  }
  private func empty(_ text: String, _ symbol: String, @ViewBuilder _ action: () -> some View) -> some View {
    ContentUnavailableView { Label(text, systemImage: symbol) } actions: { action() }.frame(maxWidth: .infinity, maxHeight: .infinity)
  }
  private func upload(_ v: J) {
    if !v["signed_in"].b { store.say("Connect YouGame to upload a stage."); Core.act("yg_connect") }
    else if v["needs_approval"].b { Core.act("stages_approve") }
    else { Core.act("stages_exported"); uploading = true }
  }
}

struct StageDetail: View {
  @EnvironmentObject var store: Store
  let v: J
  @State private var sure = false
  var body: some View {
    let d = v["detail"], c = d["card"], id = c["id"].s
    HStack {
      Button { Core.act("stage_close") } label: { Label(L("Back"), systemImage: "chevron.left") }
      Text(c["name"].s).font(.title.bold()).lineLimit(1)
    }
    if !v["open_problem"].s.isEmpty { Text(L(v["open_problem"].s)).foregroundStyle(.secondary) }
    else {
      ScrollView {
        VStack(alignment: .leading, spacing: 14) {
          HStack(alignment: .top, spacing: 16) {
            StagePicture(card: c).clipShape(RoundedRectangle(cornerRadius: 10)).frame(maxWidth: 520)
            VStack(alignment: .leading, spacing: 8) {
              Text(L("by {}", replacing: c["by"].s)).font(.headline)
              HStack { StageStars(value: c["stars"].d, size: 15); Text(c["votes"].i() > 0 ? String(format: "%.1f (%d)", c["stars"].d, c["votes"].i()) : L("No ratings yet")).foregroundStyle(.secondary) }
              Text(c["gets"].i() == 1 ? L("1 download") : L("{} downloads", replacing: c["gets"].i())).foregroundStyle(.secondary)
              Text(L("Base: {}", replacing: L(c["host_name"].s))).font(.caption).foregroundStyle(.secondary)
              StageGetButton(card: c, wide: true).controlSize(.large)
              if c["installed"].b { Button(L("Remove")) { Core.act("stage_uninstall", ["s": id]) } }
              if d["can_remove"].b { Button(L("Delete"), role: .destructive) { sure = true } }
              else if !v["open_loading"].b { Button(L("Report")) { if v["signed_in"].b { sure = true } else { store.say("Connect YouGame to report a stage.") } } }
            }
            .frame(width: 210, alignment: .leading)
          }
          GroupBox(L("Rate it")) {
            HStack(spacing: 10) {
              let may = v["signed_in"].b && c["installed"].b && !d["mine"].b && !v["open_loading"].b
              ForEach(1...5, id: \.self) { n in
                Button { Core.act("stage_rate", ["s": id, "n": n]) } label: { Image(systemName: d["my_rating"].i() >= n ? "star.fill" : "star").font(.title2).foregroundStyle(d["my_rating"].i() >= n ? Color.yellow : Color.secondary) }
                  .buttonStyle(.plain).disabled(!may).accessibilityLabel("\(n)")
              }
              Text(hint(d, c)).font(.callout).foregroundStyle(.secondary)
              Spacer()
            }.padding(6)
          }
          GroupBox(L("About")) {
            VStack(alignment: .leading, spacing: 8) {
              Text(d["about"].s.isEmpty ? (v["open_loading"].b ? "" : L("Its maker wrote nothing about it.")) : d["about"].s).textSelection(.enabled)
              Text(L("Online: if your opponent doesn't have this stage, their game gets it by itself before the match.")).font(.caption).foregroundStyle(.secondary)
            }.frame(maxWidth: .infinity, alignment: .leading).padding(6)
          }
        }
      }
      .confirmationDialog(d["can_remove"].b ? L("This deletes it for everyone.") : L("Report"), isPresented: $sure) {
        if d["can_remove"].b { Button(L("Delete"), role: .destructive) { Core.act("stage_remove", ["s": id]) } }
        else { Button(L("Report")) { Core.act("stage_report", ["s": id]) } }
        Button(L("Cancel"), role: .cancel) {}
      }
    }
  }
  private func hint(_ d: J, _ c: J) -> String {
    if d["mine"].b { return L("This is your stage.") }
    if !v["signed_in"].b { return L("Connect YouGame to rate stages.") }
    if v["approving"].b { return L("Press Approve in your browser.") }
    if !c["installed"].b { return L("Get it and play it, then rate it.") }
    return d["my_rating"].i() > 0 ? L("Your rating: {}", replacing: d["my_rating"].i()) : L("Click a star.")
  }
}

struct StageUpload: View {
  @EnvironmentObject var store: Store
  @Binding var shown: Bool
  @State private var pick: Int? = nil
  @State private var name = ""
  @State private var about = ""
  var body: some View {
    let v = store.stages, up = v["upload"], mine = v["exported"].a, step = up["step"].s
    let problem = pick.map { mine.indices.contains($0) ? mine[$0]["problem"].s : "" } ?? ""
    let ready = pick != nil && problem.isEmpty && !up["blocked"].b && (step == "ready" || step == "failed") && name.trimmingCharacters(in: .whitespaces).count >= 2
    VStack(alignment: .leading, spacing: 12) {
      Text(L("Upload a stage")).font(.title2.bold())
      if mine.isEmpty {
        Text(L("You haven't built a stage yet. In the game, open the Stage Builder and build one. It shows up here by itself."))
          .fixedSize(horizontal: false, vertical: true)
      } else {
        HStack(alignment: .top, spacing: 14) {
          VStack(alignment: .leading, spacing: 6) {
            Text(L("Pick one of your stages:")).font(.callout).foregroundStyle(.secondary)
            List(mine.indices, id: \.self, selection: $pick) { i in Text(mine[i]["unnamed"].b ? L(mine[i]["name"].s) : mine[i]["name"].s) }.frame(width: 230, height: 130)
          }
          VStack(alignment: .leading, spacing: 6) {
            ZStack {
              RoundedRectangle(cornerRadius: 8).fill(.quaternary)
              if let d = Data(base64Encoded: up["jpeg"].s), !d.isEmpty, let i = NSImage(data: d) { Image(nsImage: i).resizable().scaledToFill() }
              else if step == "picture" { ProgressView(L("Taking its picture...")) }
              else { Text(L("No picture")).foregroundStyle(.secondary) }
            }.frame(width: 260, height: 146).clipShape(RoundedRectangle(cornerRadius: 8))
            Text(L("The picture is taken in the game by itself.")).font(.caption).foregroundStyle(.secondary)
          }
        }
        TextField(L("Name"), text: $name).textFieldStyle(.roundedBorder).onChange(of: name) { if name.count > 32 { name = String(name.prefix(32)) } }
        TextField(L("About it (optional)"), text: $about, axis: .vertical).lineLimit(2...3).textFieldStyle(.roundedBorder)
          .onChange(of: about) { if about.count > 200 { about = String(about.prefix(200)) } }
        Text(line(up, problem, step)).font(.callout).foregroundStyle(problem.isEmpty && up["note"].s.isEmpty ? Color.secondary : Color.orange)
        Text(L("Everyone will see it under your YouGame name. You can delete it any time.")).font(.caption).foregroundStyle(.secondary)
      }
      HStack {
        Spacer()
        Button(L(mine.isEmpty ? "Close" : "Cancel"), role: .cancel) { close() }.keyboardShortcut(.cancelAction)
        if !mine.isEmpty {
          Button(L("Upload")) { Core.act("stage_send", ["n": pick ?? 0, "name": name, "about": about]) }
            .keyboardShortcut(.defaultAction).disabled(!ready)
        }
      }
    }
    .padding(18).frame(width: 560)
    .onAppear { if pick == nil && !store.stages["exported"].a.isEmpty { pick = 0 } }
    .onChange(of: pick) {
      guard let n = pick, mine.indices.contains(n) else { return }
      name = mine[n]["unnamed"].b ? "" : String(mine[n]["name"].s.prefix(32))
      Core.act("stage_prepare", ["n": n])
    }
    .onChange(of: step) { if step == "done" { close() } }
  }
  private func close() { Core.act("stage_upload_close"); shown = false }
  private func line(_ up: J, _ problem: String, _ step: String) -> String {
    if !problem.isEmpty { return L(problem) }
    if step == "picture" { return L("The game is trying your stage out. This can take half a minute.") }
    if step == "sending" { return L("Uploading... {}%", replacing: up["percent"].i()) }
    if !up["note"].s.isEmpty { return L(up["note"].s) }
    return up["checked"].b ? L("\u{2713} Checked: the game loads it.") : ""
  }
}
