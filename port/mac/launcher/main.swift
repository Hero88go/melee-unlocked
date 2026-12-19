// The Mac-style launcher (owner 12-17: "a Windows style and a Mac style"): a standard Mac window over the shared
// launcher core. The Windows style is the Qt launcher beside it (MeleeUnlockedQt, the Brawl Online look); launcher.ini's
// macstyle=0 starts that one instead, and each style's Look menu switches to the other.
// SPDX-License-Identifier: GPL-2.0-or-later
import AppKit
import SwiftUI

let arguments = CommandLine.arguments
// --update and --play run without a window, as on Linux and Windows.
if let code = Optional(mu_run_cli(CommandLine.argc, CommandLine.unsafeArgv)), code >= 0 { exit(code) }

func iniSaysWindowsStyle() -> Bool {
  let home = ProcessInfo.processInfo.environment["HOME"] ?? NSHomeDirectory()
  let ini = (try? String(contentsOfFile: home + "/Library/Application Support/Melee Unlocked/launcher.ini", encoding: .utf8)) ?? ""
  return ini.split(whereSeparator: \.isNewline).contains { $0 == "macstyle=0" }
}
// A detached capture must never start the interactive Qt launcher, even if
// that was the last saved style. An explicit native style also wins.
let captureFlags = ["--screenshot-pages", "--tag-frames"]
let capturing = arguments.contains(where: captureFlags.contains)
if capturing {
  guard let flag = arguments.firstIndex(where: captureFlags.contains),
        flag + 1 < arguments.count, !arguments[flag + 1].isEmpty,
        !arguments[flag + 1].hasPrefix("--") else { exit(2) }
}
if !capturing && !arguments.contains("--mac-style") && !arguments.contains("--brawl-native") &&
    iniSaysWindowsStyle() { startWindowsStyle() }

mu_init(CommandLine.argc, CommandLine.unsafeArgv)

// The Brawl Online style in SwiftUI: launcher.ini macstyle=2, or --brawl-native.
MainActor.assumeIsolated {
  StyleChoice.shared.brawl = arguments.contains("--brawl-native") || (!arguments.contains("--mac-style") && (StyleChoice.iniValue() == "2" || (StyleChoice.iniValue() == "0" && !hasWindowsStyle)))
}

// Tests only: --screenshot-pages <dir> draws every page into PNG files in windows that are never shown, then quits.
if let at = arguments.firstIndex(of: "--screenshot-pages"), at + 1 < arguments.count {
  let dir = URL(fileURLWithPath: arguments[at + 1])
  MainActor.assumeIsolated { Screenshots.run(into: dir) }
  exit(0)
}

// Tests only: --tag-frames <dir> draws each tag look at a few moments into PNG files (no window), then quits.
if let at = arguments.firstIndex(of: "--tag-frames"), at + 1 < arguments.count {
  let dir = URL(fileURLWithPath: arguments[at + 1])
  MainActor.assumeIsolated {
    for style in [86, 5, 207, 123, 100, 400, 68, 7, 14, 15, 300] {
      for t in [0.0, 0.35, 0.7, 1.05] {
        guard let img = TagView(word: "DEV", style: style).picture(at: 100 + t) else { continue }
        let rep = NSBitmapImageRep(cgImage: img)
        try? rep.representation(using: .png, properties: [:])?.write(to: dir.appendingPathComponent("tag-\(style)-\(Int(t * 100)).png"))
      }
    }
  }
  mu_shutdown()
  exit(0)
}

MeleeUnlockedApp.main()
