#!/bin/bash
# Local use with the user's own optimized game and installed launcher.
set -euo pipefail
game="${1:?Pass the optimized MeleeUnlocked.app path}"
app="${2:?Pass a new output .app path}"
test ! -e "$app" || { echo "Choose a new output path." >&2; exit 1; }
test -x "$game/Contents/MacOS/MeleeUnlocked"
grep -aq 'High refresh: main thread rendering' "$game/Contents/MacOS/MeleeUnlocked" || { echo 'Expected a high-refresh game build.' >&2; exit 1; }
c="$app/Contents"
mkdir -p "$c/MacOS" "$c/Resources"
export CLANG_MODULE_CACHE_PATH="$(mktemp -d)"
swiftc -target arm64-apple-macos15.0 "$(dirname "$0")/HighRefreshLauncher.swift" -o "$c/MacOS/HighRefresh"
plutil -create xml1 "$c/Info.plist"
plutil -insert CFBundleIdentifier -string local.meleeunlocked.highrefresh "$c/Info.plist"
plutil -insert CFBundleName -string "Melee Unlocked High FPS" "$c/Info.plist"
plutil -insert CFBundleExecutable -string HighRefresh "$c/Info.plist"
plutil -insert CFBundlePackageType -string APPL "$c/Info.plist"
plutil -insert CFBundleVersion -string 1 "$c/Info.plist"
plutil -insert LSMinimumSystemVersion -string 15.0 "$c/Info.plist"
nested="$c/Resources/MeleeUnlocked.app"
ditto "$game" "$nested"
plutil -replace CFBundleIdentifier -string local.meleeunlocked.highrefresh.game "$nested/Contents/Info.plist"
codesign --force --sign - "$nested/Contents/Frameworks/libSDL2-2.0.0.dylib"
mv "$nested/Contents/Resources/build-manifest.json" "$c/Resources/build-manifest.json"
codesign --force --sign - "$nested"
digest=$(shasum -a 256 "$nested/Contents/MacOS/MeleeUnlocked" | cut -d' ' -f1)
plutil -replace host_sha256 -string "$digest" "$c/Resources/build-manifest.json"
plutil -convert json "$c/Resources/build-manifest.json"
codesign --force --sign - "$app"
codesign --verify --deep --strict "$app"
