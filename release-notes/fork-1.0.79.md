An unofficial build of Melee Unlocked from [GHCANX/melee-unlocked](https://github.com/GHCANX/melee-unlocked)'s `main`: upstream **1.0.76** with this fork's changes merged on top.

> **Not tested in the real game.** Every feature below passed its automated checks and the builds passed CI, but nobody has played this build or tried these features in the game yet. Keep a copy of your current install if you rely on it.

**The game itself still reports version 1.0.76**, so online play (Slippi, YouGame) keeps matching players on the official 1.0.76. Only this release's name is 1.0.79.

## New in this build
- **Windows as one program.** `MeleeUnlocked-1.0.79-win64.exe` holds everything the zip has. Run it: the first time it unpacks into `%LOCALAPPDATA%\MeleeUnlocked\Game`, adds a **Melee Unlocked** shortcut to the Start menu and starts the launcher; later runs start the launcher straight away. Your settings, saves, replays and mods there are never overwritten. (#14)
- **Uninstall from Windows.** The exe's install is listed in **Settings > Apps** as *Melee Unlocked (GHCANX fork)*. Uninstalling removes the game and asks whether to keep your saves, replays and settings. (#14)
- **Fork updates for the exe's install.** A launcher the exe installed checks this repository's releases and offers the next one that has an exe: it downloads it, checks it against GitHub's SHA-256, closes, and the new exe updates the folder and starts the launcher again. Such an install is no longer offered upstream's zips, which would replace the fork's programs. A zip install keeps the usual updater. (#14)
- **Settings that stayed set.** 1.0.78's exe installed into the folder that holds the game's shared `launcher.ini`, which every game start rewrites, so the launcher forgot its choices: it went back to Static Recomp and the **Beta: new lobby system** switch turned itself off. This exe installs into `Game\` and moves a 1.0.78 install there, your files included. (#14)

From 1.0.78: full-size MP4 export of replays (#10, #11, #5), PC settings (F1) fully translated (#12, #7), the Linux AppImage (#6) and the Stage Builder on 1.0.76 (#9).

## Downloads
- **Windows, one file:** `MeleeUnlocked-1.0.79-win64.exe`, as above. Not code-signed: SmartScreen may say "Windows protected your PC" (choose **More info**, then **Run anyway**).
- **Windows zip:** `MeleeUnlocked-1.0.79-win64.zip`, the same files: unpack it into a new folder and run `MeleeUnlockedLauncher.exe`. It is upstream's official 1.0.76 Windows package with this fork's builds put in: the Source Port (`melee_source.exe`, `melee_game.dll`), its build for processors without AVX2 (included, not downloaded), the launcher, the F1 translations (`lang/`) and the Stage Builder (`StageBuilder/`). Everything else, including the older Static Recomp engine (`melee_port.exe`) and the DLSS, XeSS and shader files, is upstream's 1.0.76 as shipped. Not code-signed.
- **Linux:** `MeleeUnlocked-1.0.79-linux-x86_64.tar.gz` (unpack, then run `MeleeUnlocked-1.0.76/MeleeUnlocked`) or `MeleeUnlocked-1.0.79-x86_64.AppImage`. Qt and every library are bundled. For the GameCube adapter, see `51-melee-unlocked-gc-adapter.rules` in the folder, or run the AppImage with `--install-udev-rules`.

You need your own Melee NTSC 1.02 disc image. None is included.

## Good to know
- **Updates:** the Windows exe's install updates from this fork's releases (above). The zip, the tar.gz and the AppImage's folder update from the official releases: when upstream publishes a newer version, the launcher offers it, and installing it replaces this build and its features unless upstream has them.
- **Tested:** automated checks only. CI built the game library, host and launcher for Linux and Windows (AVX2 and SSE2), checked the Stage Builder is in each, ran the Linux launcher's core tests, fuzzed the Stage Builder's stage transfer, checked the Gecko function list against this compiler, and ran the AppImage's install check. On a Windows runner, the exe's install, update, move, uninstall and in-use checks passed, it unpacked every file of the zip byte for byte and started the launcher. The launcher's own fork update (offer, download, restart) has not been run on Windows yet. Not play-tested.
- **Source:** tag `1.0.79` is `main` at 067ded5, which CI built as it is. Linux was built on Ubuntu 24.04 with GCC 14; the Lab view's fighter packs are upstream's `content-1` download, as in the official build.
- **License:** GPL-3.0-or-later. The overlay files in `StageBuilder/` are data under PolyForm Noncommercial 1.0.0 (`StageBuilder/LICENSE.md`).
