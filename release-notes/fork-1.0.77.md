An unofficial build of Melee Unlocked from [GHCANX/melee-unlocked](https://github.com/GHCANX/melee-unlocked)'s `main`: upstream **1.0.76** with this fork's changes merged on top.

> **Not tested in the real game.** Every feature below passed its automated checks and the builds passed CI, but nobody has played this build or tried these features in the game yet. Keep a copy of your current install if you rely on it.

**The game itself still reports version 1.0.76**, so online play (Slippi, YouGame) keeps matching players on the official 1.0.76. Only this release's name is 1.0.77.

## New in this build
- **Export a replay as a video (MP4).** On the launcher's Replays page, right-click a replay and choose **Export video (MP4)**. The game renders the replay faster than real time, then joins picture and sound into one MP4 in `Videos/Melee Unlocked` (Linux: `~/Videos/Melee Unlocked`). Works in both the Windows launcher and the Linux Qt launcher. (#5)
- **Linux AppImage.** A single-file Linux download: `chmod +x`, then double-click. It installs itself into `~/.local/share/MeleeUnlocked` and starts the launcher from there. It never touches your settings, saves, replays or mods, and never downgrades a newer install. Also suits Steam Deck (as a non-Steam game) and immutable distributions. (#6)
- **PC settings (F1) in your language.** The in-game settings now follow the launcher's language: Spanish, Brazilian Portuguese, French, German, Russian, Japanese, Simplified Chinese or Korean. Tooltips and help lines are still English. (#7)
- **Stage Builder, carried onto 1.0.76.** The in-game stage editor (**VS Mode > Stage Builder**), the **Custom stage** tile, custom stages online and the launcher's **Opponent stages** switch, as in 1.0.75-linuxfork.2, now on upstream 1.0.76. (#9)

Not included: sending a replay to a friend (#8, not merged yet).

## Downloads
- **Linux:** `MeleeUnlocked-1.0.77-linux-x86_64.tar.gz` (unpack, then run `MeleeUnlocked-1.0.76/MeleeUnlocked`) or `MeleeUnlocked-1.0.77-x86_64.AppImage`. Qt and every library are bundled. For the GameCube adapter, see `51-melee-unlocked-gc-adapter.rules` in the folder, or run the AppImage with `--install-udev-rules`.
- **Windows:** `MeleeUnlocked-1.0.77-win64.zip`, a full install: unpack it into a new folder and run `MeleeUnlockedLauncher.exe`. It is upstream's official 1.0.76 Windows package with this fork's builds put in: the Source Port (`melee_source.exe`, `melee_game.dll`), its build for processors without AVX2 (included in the zip, not downloaded), the launcher, the F1 translations (`lang/`) and the Stage Builder (`StageBuilder/`). Everything else, including the older Static Recomp engine (`melee_port.exe`) and the DLSS, XeSS and shader files, is upstream's 1.0.76 as shipped. The fork's own programs are **not code-signed**, so Windows SmartScreen may warn the first time.

You need your own Melee NTSC 1.02 disc image. None is included.

## Good to know
- **Updates come from the official releases.** When upstream publishes a newer version, the launcher offers it, and installing it replaces this build and its features unless upstream has them.
- **Tested:** automated checks only. CI built the game library, host and launcher for Linux and Windows (AVX2 and SSE2), checked the Stage Builder is in each, ran the Linux launcher's core tests, fuzzed the Stage Builder's stage transfer, checked the Gecko function list against this compiler, and ran the AppImage's install check. Not play-tested.
- **Source:** tag `1.0.77` is `main` at 03301c9. CI built it from branch `claude/project-thread-mv9npn`, which adds only the release workflow files on top. Linux was built on Ubuntu 24.04 with GCC 14; the Lab view's fighter packs are upstream's `content-1` download, as in the official build.
- **License:** GPL-3.0-or-later. The overlay files in `StageBuilder/` are data under PolyForm Noncommercial 1.0.0 (`StageBuilder/LICENSE.md`).
