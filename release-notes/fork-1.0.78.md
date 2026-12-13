An unofficial build of Melee Unlocked from [GHCANX/melee-unlocked](https://github.com/GHCANX/melee-unlocked)'s `main`: upstream **1.0.76** with this fork's changes merged on top.

> **Not tested in the real game.** Every feature below passed its automated checks and the builds passed CI, but nobody has played this build or tried these features in the game yet. Keep a copy of your current install if you rely on it.

**The game itself still reports version 1.0.76**, so online play (Slippi, YouGame) keeps matching players on the official 1.0.76. Only this release's name is 1.0.78.

## New in this build
- **Export a replay as a video (MP4), fixed and full size.** On the launcher's Replays page, right-click a replay and choose **Export video (MP4)**. New since 1.0.77:
  - An export no longer comes out as a single black frame when the game window changes size while it starts. Every frame is kept, and sound stays in sync. (#10)
  - The export renders out of sight, at your main display's full resolution, and no longer shows a game window. **Cancel video export** in the same right-click menu stops one that is running. The export can no longer save its own video settings as yours. (#11)
  - From 1.0.77: it renders faster than real time and writes one MP4 to `Videos/Melee Unlocked` (Linux: `~/Videos/Melee Unlocked`). (#5)
- **PC settings (F1) fully translated.** Buttons, tooltips, hints, popups, option lists and status lines now follow the launcher's language too, not just the page names and row labels: Spanish, Brazilian Portuguese, French, German, Russian, Japanese, Simplified Chinese or Korean. (#12, after #7)
- **Linux AppImage.** A single-file Linux download: `chmod +x`, then double-click. It installs itself into `~/.local/share/MeleeUnlocked` and never touches your settings, saves, replays or mods. (#6)
- **Stage Builder on 1.0.76.** The in-game stage editor (**VS Mode > Stage Builder**), the **Custom stage** tile, custom stages online and the launcher's **Opponent stages** switch. (#9)

Not included: sending a replay to a friend (#8, not merged yet).

## Downloads
- **Linux:** `MeleeUnlocked-1.0.78-linux-x86_64.tar.gz` (unpack, then run `MeleeUnlocked-1.0.76/MeleeUnlocked`) or `MeleeUnlocked-1.0.78-x86_64.AppImage`. Qt and every library are bundled. For the GameCube adapter, see `51-melee-unlocked-gc-adapter.rules` in the folder, or run the AppImage with `--install-udev-rules`.
- **Windows:** `MeleeUnlocked-1.0.78-win64.zip`, a full install: unpack it into a new folder and run `MeleeUnlockedLauncher.exe`. It is upstream's official 1.0.76 Windows package with this fork's builds put in: the Source Port (`melee_source.exe`, `melee_game.dll`), its build for processors without AVX2 (included in the zip, not downloaded), the launcher, the F1 translations (`lang/`) and the Stage Builder (`StageBuilder/`). Everything else, including the older Static Recomp engine (`melee_port.exe`) and the DLSS, XeSS and shader files, is upstream's 1.0.76 as shipped. The fork's own programs are **not code-signed**, so Windows SmartScreen may warn the first time.

You need your own Melee NTSC 1.02 disc image. None is included.

## Good to know
- **Updates come from the official releases.** When upstream publishes a newer version, the launcher offers it, and installing it replaces this build and its features unless upstream has them.
- **Tested:** automated checks only. CI built the game library, host and launcher for Linux and Windows (AVX2 and SSE2), checked the Stage Builder is in each, ran the Linux launcher's core tests, fuzzed the Stage Builder's stage transfer, checked the Gecko function list against this compiler, and ran the AppImage's install check. Not play-tested.
- **Source:** tag `1.0.78` is `main` at 1e51e78, which CI built as it is. Linux was built on Ubuntu 24.04 with GCC 14; the Lab view's fighter packs are upstream's `content-1` download, as in the official build.
- **License:** GPL-3.0-or-later. The overlay files in `StageBuilder/` are data under PolyForm Noncommercial 1.0.0 (`StageBuilder/LICENSE.md`).
