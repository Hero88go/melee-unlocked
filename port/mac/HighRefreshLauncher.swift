import CryptoKit
// High FPS entry point. The stock launcher otherwise
// prefers /Applications/MeleeUnlocked.app, even when started beside this game.
import AppKit
import Darwin

let fm = FileManager.default
let game = Bundle.main.bundleURL.appendingPathComponent("Contents/Resources/MeleeUnlocked.app")
let checking = CommandLine.arguments.contains("--check-routing")

func fail(_ message: String) -> Never {
    if checking {
        FileHandle.standardError.write(Data((message + "\n").utf8))
    } else {
        let app = NSApplication.shared
        app.setActivationPolicy(.accessory)
        app.activate(ignoringOtherApps: true)
        let alert = NSAlert()
        alert.messageText = "Melee Unlocked High FPS"
        alert.informativeText = message
        alert.runModal()
    }
    exit(1)
}

guard fm.isExecutableFile(atPath: game.appendingPathComponent("Contents/MacOS/MeleeUnlocked").path),
      fm.fileExists(atPath: game.appendingPathComponent("Contents/Resources/melee_game.so").path)
else { fail("The high-refresh game is missing. Rebuild this app with the optimized game bundle.") }

let launcherID = "space.towenaar.melee-unlocked-launcher"
// Keep the launcher's own updater away from the signed resources of High FPS.
// Cache the verified release in a private, versioned folder, independent of /Applications.
func prepareLauncher() throws -> String {
    let archive = Bundle.main.bundleURL.appendingPathComponent("Contents/Resources/Launcher.zip")
    let support = try fm.url(for: .applicationSupportDirectory, in: .userDomainMask,
                             appropriateFor: nil, create: true)
    let root = support.appendingPathComponent("Melee Unlocked High FPS/Launcher-Mods-\(SHA256.hash(data: try Data(contentsOf: archive, options: .mappedIfSafe)).prefix(8).map { String(format: "%02x", $0) }.joined())")
    try fm.createDirectory(at: root, withIntermediateDirectories: true,
                           attributes: [.posixPermissions: 0o700])
    let name = "Melee Unlocked Launcher.app"
    let target = root.appendingPathComponent(name)
    func executable(_ url: URL) -> String? {
        guard let bundle = Bundle(url: url), bundle.bundleIdentifier == launcherID,
              let file = bundle.executablePath, fm.isExecutableFile(atPath: file),
              fm.isExecutableFile(atPath: url.appendingPathComponent("Contents/MacOS/xdelta3").path),
              fm.fileExists(atPath: url.appendingPathComponent("Contents/Frameworks/libSDL2-2.0.0.dylib").path)
        else { return nil }
        return file
    }
    if let file = executable(target) { return file }
    let stage = root.appendingPathComponent(UUID().uuidString)
    try fm.createDirectory(at: stage, withIntermediateDirectories: false)
    defer { try? fm.removeItem(at: stage) }
    let unzip = Process()
    unzip.executableURL = URL(fileURLWithPath: "/usr/bin/ditto")
    unzip.arguments = ["-x", "-k", archive.path, stage.path]
    try unzip.run()
    unzip.waitUntilExit()
    let unpacked = stage.appendingPathComponent(name)
    guard unzip.terminationStatus == 0, executable(unpacked) != nil else {
        fail("The included launcher could not be unpacked. Download a fresh copy of High FPS.")
    }
    if fm.fileExists(atPath: target.path) {
        if let file = executable(target) { return file }
        try fm.moveItem(at: target, to: root.appendingPathComponent("Previous-" + UUID().uuidString + ".app"))
    }
    try fm.moveItem(at: unpacked, to: target)
    guard let file = executable(target) else { fail("The included launcher is incomplete.") }
    return file
}

// The launcher hands a second start to an existing process, losing the override.
if !checking && !NSRunningApplication.runningApplications(withBundleIdentifier: launcherID).isEmpty {
    fail("Quit the game and use ⌘Q to quit Melee Unlocked Launcher. Then reopen High FPS so it can select the optimized game.")
}
let exe: String
do { exe = try prepareLauncher() }
catch { fail("Could not prepare the included launcher. " + error.localizedDescription) }
setenv("MELEE_HIGH_REFRESH", "1", 1)
guard setenv("MELEE_MAC_APP", game.path, 1) == 0 else { fail("Could not select the high-refresh game.") }
if checking {
    let test = Process()
    test.executableURL = URL(fileURLWithPath: exe)
    let compat = fm.fileExists(atPath: URL(fileURLWithPath: exe).deletingLastPathComponent().deletingLastPathComponent().appendingPathComponent("Frameworks/libSDL3.dylib").path)
    test.arguments = ["--check-mac-package", compat ? "compat" : "native"]
    do { try test.run(); test.waitUntilExit() }
    catch { fail(error.localizedDescription) }
    guard test.terminationStatus == 0 else { fail("Launcher startup check failed.") }
    print(String(cString: getenv("MELEE_MAC_APP")))
    exit(0)
}
exe.withCString { path in
    var args: [UnsafeMutablePointer<CChar>?] = [UnsafeMutablePointer(mutating: path), nil]
    _ = execv(path, &args)
}
fail("Could not start Melee Unlocked Launcher. " + String(cString: strerror(errno)))
