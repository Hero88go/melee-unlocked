# Experimental high refresh rendering on macOS

The 1.0.19.2 package uses the tested v1.0.19 host and game library from commit 6594748d, with the self-contained entry point merged into main. The newer main game source retains its own version and needs matching assets. It is independent of the Mac launcher updater. Use a separate game bundle when testing. Do not mix the host and library from different game versions.

## Design

The simulation thread feeds the existing bounded frame queue at the original 60 Hz. The main thread owns Cocoa, SDL window events, the OpenGL context and the presentation loop. The renderer samples the authored animation between simulation frames. It uploads geometry and shader constants in batches and binds aligned ranges for each draw.

The first run creates **port-settings-optimized.ini** beside the normal settings file. It seeds this profile from the earlier high-refresh profile if present, otherwise from the regular profile. Defaults are Match monitor, 2× internal resolution, VSync and supersampling off, FPS counter on. The normal game's saves, replays and launcher folders remain shared.

## Build and verify

Use the Mac full-host prerequisites in README.md, including the matching generated headers, SDL2 and Mac-compatible game library. Run `python3 port/mac/build_full.py --squad-strike --host-only` for the experimental host. Keep all game assets, generated binaries, local profiles, logs and replays outside Git.

For a controlled comparison, use the same local replay, the same display, a warm shader cache and a temporary copy of the same profile for each build. The example below targets a standalone test bundle. Set GAME to the absolute path of MeleeUnlocked.app and ISO and REPLAY to your own files. Use a fresh temporary home per run. Set CACHE to a dedicated, writable shader cache directory.

```sh
scratch=$(mktemp -d)
mkdir -p "$scratch"/{User,CardA,Replays}
HOME="$scratch" MELEE_NO_GC_ADAPTER=1 MELEE_GL_COSTS=1 \
  "$GAME/Contents/MacOS/MeleeUnlocked" --hidden --frames 960 --window 2560x1440 \
  --load-settings --threaded-renderer --volume 0 --iso "$ISO" --replay "$REPLAY" \
  --settings-path "$scratch/port-settings.ini" --user-dir "$scratch/User" \
  --card-dir "$scratch/CardA" --sys-dir "$GAME/Contents/Resources/Sys" \
  --replay-dir "$scratch/Replays" --log-file "$scratch/port.log" \
  --shader-cache "$CACHE" >"$scratch/render.log" 2>&1
python3 port/mac/benchmark_refresh.py "$scratch/render.log"
```

For pixel comparison, use a separate run capped at 60 with `--fps 60 --frame-mode authored --capture "$scratch/frame.ppm" --capture-sim-frame 310` and compare the two PPM files with the command below.

```sh
python3 port/mac/benchmark_refresh.py before.log after.log --frames before.ppm after.ppm
```

A single frame checks only that frame. A hidden window measures renderer throughput and pacing, not scanout or live controller latency. Check a local VS match on the display before release.

## Launching alongside an installed game

The Mac launcher normally checks Applications before its own folder. A copied launcher alone can therefore start the regular game. To create a local entry point with a fixed game path, use the optimized game bundle with its build manifest and the [1.0.93.1 Apple Silicon launcher ZIP](https://github.com/towenaarspace/melee-unlocked/releases/download/mac-launcher-v1.0.93.1/Melee-Unlocked-Launcher-macos-arm64-1.0.93.1.zip). Set LAUNCHER_ZIP to the downloaded archive. Packaging validates its SHA-256 and embeds it. The first launch extracts it to a versioned folder under ~/Library/Application Support/Melee Unlocked High FPS. No launcher installation in Applications is required.

```sh
bash port/mac/package-high-refresh.sh "$GAME" "$PWD/Melee Unlocked High FPS.app" "$LAUNCHER_ZIP"
"$PWD/Melee Unlocked High FPS.app/Contents/MacOS/HighRefresh" --check-routing
```

Quit both the game and the launcher before opening High FPS. The entry point passes the embedded game path through MELEE_MAC_APP. Launching another copy of the regular launcher while one is open would hand the request to the older process and lose the selected path. Check the game log for “High refresh: main thread rendering” to confirm selection.
