// Local entry point for the experimental game. The stock launcher otherwise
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
let candidates = ["/Applications/Melee Unlocked Launcher.app", "/Applications/Melee Unlocked Optimized.app"]
guard let launcher = candidates.compactMap({ Bundle(path: $0) }).first(where: { $0.bundleIdentifier == launcherID }),
      let exe = launcher.executablePath, fm.isExecutableFile(atPath: exe)
else { fail("Install Melee Unlocked Launcher in Applications first.") }

// The launcher hands a second start to an existing process, losing the override.
if !checking && !NSRunningApplication.runningApplications(withBundleIdentifier: launcherID).isEmpty {
    fail("Quit the game and use ⌘Q to quit Melee Unlocked Launcher. Then reopen High FPS so it can select the optimized game.")
}
guard setenv("MELEE_MAC_APP", game.path, 1) == 0 else { fail("Could not select the high-refresh game.") }
if checking {
    print(String(cString: getenv("MELEE_MAC_APP")))
    exit(0)
}
exe.withCString { path in
    var args: [UnsafeMutablePointer<CChar>?] = [UnsafeMutablePointer(mutating: path), nil]
    _ = execv(path, &args)
}
fail("Could not start Melee Unlocked Launcher. " + String(cString: strerror(errno)))
