#!/bin/bash
# Builds the official Melee Unlocked launcher for Apple Silicon (port/mac/launcher) and packages it as a
# self-contained, ad hoc signed "Melee Unlocked Launcher.app" in build-mac-launcher/, zipped beside it.
# Needs Homebrew's qt, sdl2, curl, openssl@3, libusb, cmake and ninja. The game itself is not included: the
# launcher starts /Applications/MeleeUnlocked.app (or $MELEE_MAC_APP) through Rosetta.
set -euo pipefail
cd "$(dirname "$0")/../../.."
brew_prefix() { brew --prefix "$1"; }
QT="$(brew_prefix qt)"
build=build-mac-launcher
cmake -S port/mac/launcher -B "$build" -G Ninja -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_PREFIX_PATH="$QT;$(brew_prefix openssl@3);$(brew_prefix curl);$(brew_prefix sdl2)"
cmake --build "$build" --target melee_launcher
version="$(head -1 VERSION)"
revision="$(head -1 port/mac/launcher/MAC_REVISION 2>/dev/null || echo 0)"
# The Mac launcher's version (its updater reads CFBundleVersion): VERSION, plus .MAC_REVISION for Mac-only fixes.
[ "${revision:-0}" != 0 ] && version="$version.$revision"
app="$build/Melee Unlocked Launcher.app"
rm -rf "$app" "$build/Melee-Unlocked-Launcher-macos-arm64-$version.zip"
cp -R "$build/launcher/Melee Unlocked.app" "$app"
plutil -replace CFBundleName -string "Melee Unlocked Launcher" "$app/Contents/Info.plist"
plutil -replace LSMinimumSystemVersion -string "15.0" "$app/Contents/Info.plist"
plutil -replace NSHighResolutionCapable -bool true "$app/Contents/Info.plist"
plutil -replace CFBundleVersion -string "$version" "$app/Contents/Info.plist"
mkdir -p "$app/Contents/Resources"
cp LICENSE NOTICE "$app/Contents/Resources/" 2>/dev/null || true
# Qt's frameworks and plugins, then every Homebrew dylib they and the launcher load, into Contents/Frameworks.
"$QT/bin/macdeployqt" "$app" -always-overwrite
# Plugins for Qt modules the launcher never uses, whose frameworks macdeployqt does not bundle.
rm -f "$app/Contents/PlugIns/imageformats/libqpdf.dylib" "$app/Contents/PlugIns/platforminputcontexts/libqtvirtualkeyboardplugin.dylib"
rmdir "$app/Contents/PlugIns/platforminputcontexts" 2>/dev/null || true
codesign --force --deep --sign - "$app"
codesign --verify --deep --strict "$app"
if otool -L "$app/Contents/MacOS/Melee Unlocked" | grep -q /opt/homebrew; then
  echo "error: the launcher still links Homebrew libraries:" >&2
  otool -L "$app/Contents/MacOS/Melee Unlocked" | grep /opt/homebrew >&2
  exit 1
fi
ditto -c -k --keepParent --norsrc "$app" "$build/Melee-Unlocked-Launcher-macos-arm64-$version.zip"
echo "Packaged $app"
