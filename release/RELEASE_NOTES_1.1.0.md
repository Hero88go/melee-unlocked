# Melee Unlocked 1.1.0

## Melee Unlocked comes to Mac

**[Download for Mac](https://github.com/Hero88go/melee-unlocked/releases/download/v1.1.0/MeleeUnlocked-1.1.0-macos-universal.zip)** (macOS 15 or later). It runs on Apple silicon and Intel Macs with AVX2 and FMA. Unzip the download, move MeleeUnlocked.app to Applications and open it. Choose your own Melee NTSC 1.02 ISO with **Browse**, then select **Play**. The launcher remembers your selection.

- Offline play needs no account or YouGame app. To sign in from the Mac launcher without the app, choose **YouGame → Connect with a code** and approve in your browser. The YouGame extension is optional.
- Switch between the standard Mac, Brawl Online and Windows-style launchers. All three share your settings.
- Play with unlocked rendering and 60 Hz game logic. Shader caches are included for 2×, 3× and 4×.
- Manage mods and watch replays. Video export requires a separate FFmpeg installation.
- The launcher checks for updates at startup. Turn on **Update automatically** to install verified releases once the game closes. Leave it off to choose **Not now** or install each update yourself.

## Install

**Mac** • Download `MeleeUnlocked-1.1.0-macos-universal.zip`, unzip it, and move MeleeUnlocked.app into Applications. Open the launcher and select your own disc image. If replacing an earlier test build, close the game and launcher first.

**Windows** • Download `MeleeUnlocked-1.1.0-win64.zip`, close the game and launcher, and extract over your existing folder.

**Linux** • Download `MeleeUnlocked-1.1.0-linux-x86_64.tar.gz`, extract it, and run `./MeleeUnlocked`.

## Thanks
 **Thanks to towenaar.space ([@towenaarspace](https://github.com/towenaarspace))** for their Apple Silicon Mac work in [PR #170](https://github.com/Hero88go/melee-unlocked/pull/170). The Mac app's faster OpenGL drawing (each frame's draw data uploaded once), the 1.0.95 game's file and folder support on the Mac, and the Mac's video export, Finder, Trash and updater behaviour came from or were guided by their PR.
