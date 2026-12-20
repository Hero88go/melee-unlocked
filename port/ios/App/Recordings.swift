// SPDX-License-Identifier: GPL-2.0-or-later
import SwiftUI

struct Recordings: View {
    let iso: URL
    @State private var games = [URL]()
    @State private var playing: URL?
    @State private var removing: URL?
    @State private var failure: String?
    private var folder: URL { iso.deletingLastPathComponent().appendingPathComponent("Replays") }
    private var shown: Binding<Bool> {
        Binding(get:{playing != nil},set:{if !$0 { playing = nil }})
    }
    func refresh() {
        let fm = FileManager.default
        guard fm.fileExists(atPath:folder.path) else { games = []; return }
        do {
            games = try fm.contentsOfDirectory(at:folder,includingPropertiesForKeys:nil)
                .filter { $0.pathExtension == "slp" }
                .sorted { $0.lastPathComponent > $1.lastPathComponent }
        } catch { failure = error.localizedDescription }
    }
    var body: some View {
        List {
            Section {
                if games.isEmpty {
                    Label("No games recorded yet",systemImage:"film.stack")
                }
                ForEach(games,id:\.self) { url in
                    HStack(spacing:14) {
                        Button {
                            playing = url
                        } label: {
                            Image(systemName:"play.circle.fill").font(.title)
                                .frame(width:40,height:44)
                        }.accessibilityLabel("Watch replay")
                        VStack(alignment:.leading,spacing:4) {
                            if let date = try? url.resourceValues(forKeys:[.creationDateKey]).creationDate {
                                Text(date.formatted(date:.abbreviated,time:.standard)).font(.headline)
                            } else { Text(url.lastPathComponent) }
                            Text(url.lastPathComponent.contains("_partial") ? "Partial match" : "Local versus")
                                .foregroundColor(.mist).font(.subheadline)
                        }
                        Spacer()
                        ShareLink(item:url) {
                            Image(systemName:"square.and.arrow.up").frame(width:44,height:44)
                        }.accessibilityLabel("Export Slippi replay")
                    }
                    .buttonStyle(.borderless)
                    .swipeActions {
                        Button(role:.destructive) { removing = url } label: {
                            Label("Delete",systemImage:"trash")
                        }
                    }
                }
            } footer: {
                Text("MU saves local versus matches on this iPhone. Tap play to watch, or share a .slp file. A partial match ends at the last recorded frame.")
            }
        }
        .scrollContentBackground(.hidden).background(MUBackdrop()).navigationTitle("Slippi replays")
        .onAppear { refresh() }
        .fullScreenCover(isPresented:shown) {
            if let playing { GameScreen(iso:iso,replay:playing) }
        }
        .confirmationDialog("Delete this recording?",isPresented:Binding(
            get:{ removing != nil },set:{ if !$0 { removing = nil } }),titleVisibility:.visible,
            presenting:removing) { file in
                Button("Delete replay",role:.destructive) {
                    do { try FileManager.default.removeItem(at:file); refresh() }
                    catch { failure=error.localizedDescription }
                }
            }
        .alert("Couldn’t access replays",isPresented:Binding(get:{failure != nil},set:{_ in failure=nil})) {
            Button("OK") {}
        } message: { Text(failure ?? "") }
    }
}
