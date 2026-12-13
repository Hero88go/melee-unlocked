#!/usr/bin/env bash
# Package a Windows release zip as one program: MeleeUnlocked-<release>-win64.exe.
#
#   tools/package_windows_exe.sh <MeleeUnlocked-...-win64.zip> <release, e.g. 1.0.78> [out dir, default release/]
#
# The exe is an NSIS program (port/windows/onefile/MeleeUnlocked.nsi) that holds the zip's whole release folder,
# unpacks it into %LOCALAPPDATA%\MeleeUnlocked\Game the first time (and when it carries something newer) and starts the
# launcher from there. Needs makensis 3 (apt install nsis). The game version is read from the zip's top folder
# (MeleeUnlocked-<game version>/), which is what the programs inside report.
set -euo pipefail

zip=$(realpath "$1"); release=$2; out=$(realpath -m "${3:-release}")
root=$(cd "$(dirname "$0")/.." && pwd)
command -v makensis >/dev/null || { echo "makensis not found (apt install nsis)" >&2; exit 1; }
[[ $release =~ ^[0-9]+\.[0-9]+\.[0-9]+$ ]] || { echo "release must look like 1.0.78, not $release" >&2; exit 1; }

work=$(mktemp -d); trap 'rm -rf "$work"' EXIT
unzip -q "$zip" -d "$work/unpacked"
launcher=$(find "$work/unpacked" -maxdepth 2 -name MeleeUnlockedLauncher.exe | head -1)
[ -n "$launcher" ] || { echo "$zip has no MeleeUnlockedLauncher.exe" >&2; exit 1; }
folder=$(dirname "$launcher")
game=$(basename "$folder"); game=${game#MeleeUnlocked-}
[[ $game =~ ^[0-9]+\.[0-9]+\.[0-9]+$ ]] || { echo "cannot read the game version from $(basename "$folder")" >&2; exit 1; }

# File /r leaves empty folders out (Replays\, Mods\ ...): create them by name.
(cd "$folder" && find . -mindepth 1 -type d -empty | sed 's|^\./||; s|/|\\|g' | sort |
  while read -r d; do printf 'CreateDirectory "$Data\\%s"\n' "$d"; done) > "$work/empty-dirs.nsh"

# The uninstaller removes the release's own files by name (the player's stay), then the folders left empty.
(cd "$folder" && { find . -type f | sed 's|^\./||; s|/|\\|g' | sort | while read -r f; do printf 'Delete "$INSTDIR\\%s"\n' "$f"; done
  find . -mindepth 1 -type d | sed 's|^\./||; s|/|\\|g' | awk '{ print gsub(/\\/, "&") "\t" $0 }' | sort -rn | cut -f2- |
    while read -r d; do printf 'RMDir "$INSTDIR\\%s"\n' "$d"; done; }) > "$work/payload-files.nsh"
kb=$(du -sk "$folder" | cut -f1)

mkdir -p "$out"
exe="$out/MeleeUnlocked-$release-win64.exe"
makensis -V2 -NOCD \
  "-DPAYLOAD=$folder" "-DFORK_VERSION=$release" "-DGAME_VERSION=$game" "-DOUTFILE=$exe" \
  "-DICON=$root/port/app/launcher.ico" "-DEMPTY_DIRS=$work/empty-dirs.nsh" "-DPAYLOAD_FILES=$work/payload-files.nsh" "-DPAYLOAD_KB=$kb" \
  "$root/port/windows/onefile/MeleeUnlocked.nsi"
echo "$exe ($(du -m "$exe" | cut -f1) MB): release $release, game $game, $(find "$folder" -type f | wc -l) files"
