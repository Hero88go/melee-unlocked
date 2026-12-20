// SPDX-License-Identifier: GPL-2.0-or-later
import Foundation
import Combine

struct Disc: Equatable {
    let files: UInt32
    let tracks: UInt32
    let banner: Data?
    struct Failure: LocalizedError {
        let errorDescription: String?
        init(_ text: String) { errorDescription = text }
    }

    static func check(_ url: URL, mount: Bool) throws -> Disc {
        let info = mu_ios_disc(url.path, mount ? 1 : 0)
        switch Int(info.error) {
        case MUDiscOK:
            var bytes = [UInt8](repeating:0,count:96*32*4)
            let success = mount && mu_ios_banner(&bytes,96*32*4) != 0
            return Disc(files:info.files,tracks:info.tracks,banner:success ? Data(bytes) : nil)
        case MUDiscRegion: throw Failure("Choose a North American Melee disc image (GALE01).")
        case MUDiscRevision: throw Failure("This revision is incompatible. Choose Melee NTSC 1.02.")
        case MUDiscNKit: throw Failure("Choose the original full ISO. NKit images cannot be read.")
        case MUDiscSize: throw Failure("Choose a full 1,459,978,240-byte GameCube ISO.")
        case MUDiscTable: throw Failure("The disc file table or audio folder is incomplete. Check your ISO.")
        default: throw Failure("Couldn’t read the file. Make sure it’s available in Files.")
        }
    }

    static func install(from source: URL, to destination: URL,
                        progress: @Sendable (Double) -> Void) throws -> Disc {
        let scoped = source.startAccessingSecurityScopedResource()
        defer { if scoped { source.stopAccessingSecurityScopedResource() } }
        var coordinationError: NSError?
        var result: Result<Disc, Error>?
        NSFileCoordinator().coordinate(readingItemAt: source, options: .withoutChanges,
                                        error: &coordinationError) { local in
            result = Result {
                _ = try check(local, mount: false)
                let fm = FileManager.default
                let folder = destination.deletingLastPathComponent()
                try fm.createDirectory(at: folder, withIntermediateDirectories: true)
                let tmp = folder.appendingPathComponent("import.partial")
                try? fm.removeItem(at: tmp)
                defer { try? fm.removeItem(at: tmp) }
                guard fm.createFile(atPath: tmp.path, contents: nil) else {
                    throw Failure("Make space on your device for the ISO and try again.")
                }
                let input = try FileHandle(forReadingFrom: local)
                defer { try? input.close() }
                let output = try FileHandle(forWritingTo: tmp)
                defer { try? output.close() }
                var copied = 0
                while copied < 1459978240 {
                    try Task.checkCancellation()
                    guard let data = try input.read(upToCount: min(4 << 20, 1459978240 - copied)),
                          !data.isEmpty else { throw Failure("The copy was interrupted. Try again.") }
                    try output.write(contentsOf: data)
                    copied += data.count
                    progress(Double(copied) / 1459978240)
                }
                try output.synchronize()
                try output.close()
                var values = URLResourceValues()
                values.isExcludedFromBackup = true
                var file = tmp
                try file.setResourceValues(values)
                _ = try check(tmp, mount: false)
                try Task.checkCancellation()
                // Both live in Application Support on the same volume. A failed replacement
                // leaves the last working image and its open descriptor untouched.
                guard rename(tmp.path, destination.path) == 0 else {
                    throw Failure("Couldn’t save this ISO. Your previous selection is unchanged.")
                }
                return try check(destination, mount: true)
            }
        }
        if let coordinationError { throw coordinationError }
        guard let result else { throw Failure("Files did not provide a readable copy.") }
        return try result.get()
    }
}

@MainActor
final class Library: ObservableObject {
    @Published var disc: Disc?
    @Published var error: String?
    @Published var progress: Double?
    private var job: Task<Disc, Error>?
    let location = FileManager.default.urls(for: .applicationSupportDirectory,
                                                    in: .userDomainMask)[0].appendingPathComponent("GALE01.iso")
    init() {
        let tmp = location.deletingLastPathComponent().appendingPathComponent("import.partial")
        try? FileManager.default.removeItem(at: tmp)
        guard FileManager.default.fileExists(atPath: location.path) else { return }
        do { disc = try Disc.check(location, mount: true) }
        catch { self.error = error.localizedDescription }
    }

    func select(_ url: URL) {
        guard job == nil else { return }
        progress = 0
        error = nil
        let destination = location
        let report: @Sendable (Double) -> Void = { [weak self] fraction in
            Task { @MainActor in if self?.job != nil { self?.progress = fraction } }
        }
        let work = Task.detached(priority: .userInitiated) {
            try Disc.install(from: url, to: destination, progress: report)
        }
        job = work
        Task {
            defer { job = nil; progress = nil }
            do { disc = try await work.value }
            catch is CancellationError { }
            catch { self.error = error.localizedDescription }
        }
    }
    func cancel() { job?.cancel() }
    func remove() {
        guard job == nil else { return }
        do {
            try FileManager.default.removeItem(at: location)
            mu_ios_unmount()
            disc = nil
        } catch { self.error = error.localizedDescription }
    }
}
