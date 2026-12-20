// SPDX-License-Identifier: GPL-2.0-or-later
import SwiftUI
import UniformTypeIdentifiers

struct SlippiAccountView: View {
    @State private var profile: SlippiProfile?
    @State private var remote: SlippiPublicProfile?
    @State private var engineReady = false
    @State private var refreshing = false
    @State private var refreshFailed = false
    @State private var choosing = false
    @State private var importing = false
    @State private var problem: String?
    @State private var checking = false
    @State private var reachable: Bool?

    var body: some View {
        List {
            Section {
                if let profile {
                    HStack {
                        VStack(alignment: .leading, spacing: 4) {
                            Text(remote?.displayName ?? profile.displayName ?? "Slippi player").bold()
                            Text(remote?.connectCode ?? profile.connectCode).font(.system(.subheadline, design: .monospaced))
                        }
                        Spacer()
                        MobileLabel()
                    }
                    if engineReady {
                        Label("Account loaded by MU", systemImage: "checkmark.circle")
                    } else if !refreshing {
                        Text("MU couldn’t load the saved account. Unlock your phone or reimport the file.")
                            .foregroundStyle(Color.coral)
                    }
                    if refreshing {
                        ProgressView("Refreshing Slippi profile…")
                    } else if refreshFailed {
                        Text("Showing your saved account. The Slippi profile lookup failed.")
                        Button("Retry profile lookup") { Task { await refresh(profile) } }
                    } else {
                        Label(remote == nil ? "Account file saved" : "Profile refreshed from Slippi",
                              systemImage: "checkmark.circle.fill").foregroundStyle(Color.foam)
                    }
                }
                if let remote {
                    switch remote.compatibility {
                    case -1:
                        Label("Update MU to support the latest Slippi version.", systemImage: "arrow.down.circle")
                            .foregroundStyle(Color.coral)
                    case 1:
                        Label("Slippi version compatible", systemImage: "checkmark.circle")
                    default:
                        Text("Slippi version unavailable.").foregroundStyle(Color.mist)
                    }
                }
                Link(destination: URL(string: "https://slippi.gg/online/enable")!) {
                    Label("Open Slippi website", systemImage: "safari")
                }
                Button {
                    choosing = true
                } label: {
                    Label(profile == nil ? "Import Slippi account" : "Replace account",
                          systemImage: "doc.badge.plus")
                }
                .disabled(importing || refreshing)
                if importing { ProgressView("Reading account…") }
                if profile != nil {
                    Button("Remove account from this iPhone", role: .destructive) {
                        do {
                            try SlippiProfile.remove()
                            engineReady = false
                            profile = nil
                            remote = nil
                            problem = nil
                        } catch { problem = error.localizedDescription }
                    }.disabled(importing || refreshing)
                }
            } header: {
                Text("Slippi account")
            } footer: {
                Text("Sign in on Slippi’s website, download user.json to Files, then import it here. Keep the file private. After importing, you can delete the downloaded copy from Files. The account is stored in this iPhone’s Keychain.")
            }
            Section {
                Button("Check Slippi connection") {
                    checking = true
                    reachable = nil
                    Task {
                        reachable = await Task.detached { mu_ios_slippi_reachable() != 0 }.value
                        checking = false
                    }
                }.disabled(checking)
                if checking { ProgressView("Contacting Slippi…") }
                if let reachable {
                    Label(reachable ? "Slippi service reachable" : "Couldn’t reach Slippi",
                          systemImage: reachable ? "checkmark.circle" : "wifi.exclamationmark")
                }
                Text("MU checks your public profile using your Slippi user ID. Match sign-in and online play are pending.")
                    .foregroundStyle(Color.mist)
            }
            if let problem { Text(problem).foregroundStyle(Color.coral) }
        }
        .scrollContentBackground(.hidden).background(MUBackdrop()).navigationTitle("Slippi")
        .task {
            do {
                #if DEBUG && targetEnvironment(simulator)
                if SlippiProfile.fixtureMode {
                    _ = try SlippiProfile.save(Data(#"{"uid":"fixture","connectCode":"SIM#1","playKey":"synthetic","displayName":"Fixture"}"#.utf8))
                }
                #endif
                profile = try SlippiProfile.saved()
                if let profile { await refresh(profile) }
            }
            catch { problem = error.localizedDescription }
        }
        .fileImporter(isPresented: $choosing, allowedContentTypes: [.json]) { result in
            switch result {
            case .success(let url):
                importing = true
                problem = nil
                Task {
                    defer { importing = false }
                    do {
                        let data = try await Task.detached(priority: .userInitiated) {
                            try SlippiProfile.readFile(url)
                        }.value
                        let account = try SlippiProfile.save(data)
                        profile = account
                        remote = nil
                        await refresh(account)
                    } catch let error as SlippiProfile.Failure {
                        problem = error.localizedDescription
                    } catch { problem = "Couldn’t read the file. Download it to Files and try again." }
                }
            case .failure(let error): problem = error.localizedDescription
            }
        }
    }

    private func refresh(_ account: SlippiProfile) async {
        refreshing = true
        refreshFailed = false
        engineReady = false
        defer { refreshing = false }
        do {
            let ready = await Task.detached {
                mu_ios_slippi_grant_matches(account.uid, account.connectCode) != 0
            }.value
            guard profile?.uid == account.uid, !Task.isCancelled else { return }
            engineReady = ready
            #if DEBUG && targetEnvironment(simulator)
            if SlippiProfile.fixtureMode { return }
            #endif
            let result = try await SlippiPublicProfile.refresh(account)
            guard profile?.uid == account.uid, !Task.isCancelled else { return }
            remote = result
        } catch {
            if profile?.uid == account.uid && !Task.isCancelled { refreshFailed = true }
        }
    }
}
